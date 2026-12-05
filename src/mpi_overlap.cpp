// Communication/computation overlap experiment.
//
//   mpirun -np P ./build/mpi_overlap data.csv carriers.txt origins.txt out.csv [mode] [chunk_KB]
//     mode      = overlap (default) | blocking
//     chunk_KB  = size of one chunk sent to a worker (default 4096 = 4 MB)
//
// Rank 0 is the READER: it reads the file in chunks of complete lines and hands them to the
// workers (ranks 1..P-1) round-robin. Workers parse their chunks and count. At the end the
// counters are combined with MPI_Reduce and checked against the sequential CHECK line.
//
//   blocking : rank 0 uses MPI_Send, workers use MPI_Recv, then compute. Receiving and computing
//              never happen at the same time, and rank 0 cannot read the next chunk while a send
//              is still in progress.
//   overlap  : double buffering. Rank 0 uses MPI_Isend (a pool of send buffers) and reads the next
//              chunk while earlier chunks are in flight. Each worker keeps two MPI_Irecv posted,
//              so chunk i+1 arrives while chunk i is being computed.
//
// Printed timings (rank 0):
//   TIME_TOTAL           wall time of the whole run (read + send + compute + reduce)
//   ROOT_READ            time rank 0 spent reading the file
//   ROOT_SEND_WAIT       time rank 0 spent blocked in MPI_Send / MPI_Wait
//   WORKER_WAIT_AVG/MAX  time a worker spent blocked waiting for data (this is the communication that
//                        is NOT hidden)
//   WORKER_COMPUTE_AVG   time a worker spent parsing/counting
#include <mpi.h>
#include <functional>
#include "common.h"

static const int TAG = 7;
static const size_t SLACK = 4096;          // room for a carried-over partial line / final newline

// ---- reads the file as chunks that contain only complete lines ----
struct Reader {
    FILE* f; size_t chunk; vector<char> carry; bool eof = false;
    size_t next(char* buf, const function<void()>& poke) {   // returns bytes in buf, 0 = finished
        if (eof && carry.empty()) return 0;
        size_t have = carry.size();
        memcpy(buf, carry.data(), have);
        carry.clear();
        size_t got = 0;
        while (got < chunk && !eof) {
            size_t piece = min<size_t>(1u << 20, chunk - got);
            size_t r = fread(buf + have + got, 1, piece, f);
            got += r;
            if (r < piece) eof = true;
            poke();                                           // let MPI make progress while we read
        }
        size_t total = have + got;
        if (total == 0) return 0;
        if (eof) { if (buf[total - 1] != '\n') buf[total++] = '\n'; return total; }
        size_t last = total;
        while (last > 0 && buf[last - 1] != '\n') last--;
        carry.assign(buf + last, buf + total);
        return last;
    }
};

// ---- worker: parse every line of a chunk and update the counters ----
static long long g_bad = 0, g_lines = 0;
static void process(const char* p, size_t len, const function<void()>& poke) {
    const char* end = p + len;
    long long n = 0;
    while (p < end) {
        Rec r;
        if (!parse_line(p, r)) g_bad++;
        else {
            int k = r.carrier * 12 + (r.month - 1);
            c_flights[k]++;
            if (r.cancelled) c_cancel[k]++;
            else { c_dep[k] += r.dep; c_arr[k] += r.arr; a_flown[r.origin]++; a_dep[r.origin] += r.dep; }
        }
        g_lines++;
        const char* nl = (const char*)memchr(p, '\n', end - p);
        p = nl ? nl + 1 : end;
        if ((++n & 16383) == 0) poke();                       // give MPI a chance to progress the next receive
    }
}

int main(int argc, char** argv) {
    MPI_Init(&argc, &argv);
    int rank, P;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &P);
    if (argc < 5 || P < 2) {
        if (rank == 0) fprintf(stderr, "usage: mpirun -np P(>=2) %s data.csv carriers.txt origins.txt out.csv [overlap|blocking] [chunk_KB]\n", argv[0]);
        MPI_Finalize();
        return 1;
    }
    bool overlap = !(argc > 5 && !strcmp(argv[5], "blocking"));
    size_t chunk = (argc > 6 ? (size_t)atol(argv[6]) : 4096) * 1024;
    const int W = P - 1;                                       // number of workers
    const size_t cap = chunk + SLACK;

    load_list(argv[2], carriers);
    load_list(argv[3], airports);
    if ((int)carriers.size() > MAXC || (int)airports.size() > MAXA) { fprintf(stderr, "too many carriers/airports\n"); MPI_Abort(MPI_COMM_WORLD, 1); }
    memset(carrier_lut, -1, sizeof carrier_lut);
    memset(airport_lut, -1, sizeof airport_lut);
    for (size_t i = 0; i < carriers.size(); i++) carrier_lut[carrier_key(carriers[i].c_str())] = i;
    for (size_t i = 0; i < airports.size(); i++) airport_lut[airport_key(airports[i].c_str())] = i;

    double t_read = 0, t_send_wait = 0, t_wait = 0, t_comp = 0;

    MPI_Barrier(MPI_COMM_WORLD);
    double T0 = MPI_Wtime();

    if (rank == 0) {
        // ============================ reader / sender ============================
        FILE* f = fopen(argv[1], "rb");
        if (!f) { perror("open"); MPI_Abort(MPI_COMM_WORLD, 1); }
        Reader rd{f, chunk};
        int NB = overlap ? 2 * W : 1;                          // number of send buffers
        vector<vector<char>> bufs(NB, vector<char>(cap));
        vector<MPI_Request> req(NB, MPI_REQUEST_NULL);
        function<void()> poke = [] {};
        if (overlap) poke = [&] { int fl; MPI_Testall(NB, req.data(), &fl, MPI_STATUSES_IGNORE); };

        for (long k = 0;; k++) {
            int slot = k % NB, w = 1 + (int)(k % W);
            double t = MPI_Wtime();
            if (req[slot] != MPI_REQUEST_NULL) MPI_Wait(&req[slot], MPI_STATUS_IGNORE);   // buffer free again?
            t_send_wait += MPI_Wtime() - t;

            t = MPI_Wtime();
            size_t len = rd.next(bufs[slot].data(), poke);
            t_read += MPI_Wtime() - t;
            if (len == 0) break;

            t = MPI_Wtime();
            if (overlap) MPI_Isend(bufs[slot].data(), (int)len, MPI_CHAR, w, TAG, MPI_COMM_WORLD, &req[slot]);
            else         MPI_Send (bufs[slot].data(), (int)len, MPI_CHAR, w, TAG, MPI_COMM_WORLD);
            t_send_wait += MPI_Wtime() - t;                    // for Isend this is just the call overhead
        }
        double t = MPI_Wtime();
        MPI_Waitall(NB, req.data(), MPI_STATUSES_IGNORE);
        for (int w = 1; w <= W; w++) MPI_Send(bufs[0].data(), 0, MPI_CHAR, w, TAG, MPI_COMM_WORLD);   // zero length = "no more data"
        t_send_wait += MPI_Wtime() - t;
        fclose(f);
    } else if (!overlap) {
        // ============================ worker, blocking ============================
        vector<char> buf(cap);
        function<void()> nop = [] {};
        for (;;) {
            double t = MPI_Wtime();
            MPI_Status st;
            MPI_Recv(buf.data(), (int)cap, MPI_CHAR, 0, TAG, MPI_COMM_WORLD, &st);
            t_wait += MPI_Wtime() - t;
            int len; MPI_Get_count(&st, MPI_CHAR, &len);
            if (len == 0) break;
            t = MPI_Wtime();
            process(buf.data(), len, nop);
            t_comp += MPI_Wtime() - t;
        }
    } else {
        // ============================ worker, double buffering ============================
        vector<char> buf[2] = {vector<char>(cap), vector<char>(cap)};
        MPI_Request req[2];
        MPI_Status st[2];
        for (int b = 0; b < 2; b++) MPI_Irecv(buf[b].data(), (int)cap, MPI_CHAR, 0, TAG, MPI_COMM_WORLD, &req[b]);
        for (int i = 0;; i++) {
            int cur = i & 1, oth = cur ^ 1;
            double t = MPI_Wtime();
            if (req[cur] != MPI_REQUEST_NULL) MPI_Wait(&req[cur], &st[cur]);   // may already be done (Test)
            t_wait += MPI_Wtime() - t;
            int len; MPI_Get_count(&st[cur], MPI_CHAR, &len);
            if (len == 0) {                                     // end marker: drop the receive posted ahead
                if (req[oth] != MPI_REQUEST_NULL) { MPI_Cancel(&req[oth]); MPI_Wait(&req[oth], MPI_STATUS_IGNORE); }
                break;
            }
            function<void()> poke = [&] {
                if (req[oth] != MPI_REQUEST_NULL) { int fl; MPI_Test(&req[oth], &fl, &st[oth]); }
            };
            t = MPI_Wtime();
            process(buf[cur].data(), len, poke);                // chunk i+1 is arriving meanwhile
            t_comp += MPI_Wtime() - t;
            MPI_Irecv(buf[cur].data(), (int)cap, MPI_CHAR, 0, TAG, MPI_COMM_WORLD, &req[cur]);   // post for chunk i+2
        }
    }

    // ============================ combine ============================
    const int NC = 4 * MAXC * 12 + 2 * MAXA + 2;                // 2562 long longs = ~20 KB per rank
    vector<long long> mine(NC, 0), total(NC, 0);
    if (rank != 0) {
        size_t o = 0;
        for (long long* a : {c_flights, c_cancel, c_dep, c_arr}) for (int i = 0; i < MAXC * 12; i++) mine[o++] = a[i];
        for (long long* a : {a_flown, a_dep}) for (int i = 0; i < MAXA; i++) mine[o++] = a[i];
        mine[o++] = g_bad; mine[o++] = g_lines;
    }
    MPI_Reduce(mine.data(), total.data(), NC, MPI_LONG_LONG, MPI_SUM, 0, MPI_COMM_WORLD);
    double T1 = MPI_Wtime();

    double v[4] = {t_wait, t_comp, 0, 0}, sum[4] = {0, 0, 0, 0}, mx[4] = {0, 0, 0, 0};
    MPI_Reduce(v, sum, 4, MPI_DOUBLE, MPI_SUM, 0, MPI_COMM_WORLD);
    MPI_Reduce(v, mx, 4, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);

    if (rank == 0) {
        size_t o = 0;
        for (long long* a : {c_flights, c_cancel, c_dep, c_arr}) for (int i = 0; i < MAXC * 12; i++) a[i] = total[o++];
        for (long long* a : {a_flown, a_dep}) for (int i = 0; i < MAXA; i++) a[i] = total[o++];
        long long bad = total[o++], lines = total[o++];

        FILE* out = fopen(argv[4], "w");                        // same CSV as seq.cpp, so cmp works
        fprintf(out, "carrier,month,flights,cancelled,sum_dep,sum_arr\n");
        long long tf = 0, tfl = 0, td = 0, ta = 0;
        for (size_t c = 0; c < carriers.size(); c++)
            for (int m = 0; m < 12; m++) {
                int k = c * 12 + m;
                fprintf(out, "%s,%d,%lld,%lld,%lld,%lld\n", carriers[c].c_str(), m + 1, c_flights[k], c_cancel[k], c_dep[k], c_arr[k]);
                tf += c_flights[k]; tfl += c_flights[k] - c_cancel[k]; td += c_dep[k]; ta += c_arr[k];
            }
        fclose(out);
        printf("CHECK lines=%lld used=%lld bad=%lld flown=%lld sum_dep=%lld sum_arr=%lld\n", lines, tf, bad, tfl, td, ta);
        printf("MODE %s RANKS %d WORKERS %d CHUNK_KB %zu\n", overlap ? "overlap" : "blocking", P, W, chunk / 1024);
        printf("TIME_TOTAL %.3f\nROOT_READ %.3f\nROOT_SEND_WAIT %.3f\n", T1 - T0, t_read, t_send_wait);
        printf("WORKER_WAIT_AVG %.3f\nWORKER_WAIT_MAX %.3f\nWORKER_COMPUTE_AVG %.3f\n", sum[0] / W, mx[0], sum[1] / W);
    }
    MPI_Finalize();
    return 0;
}