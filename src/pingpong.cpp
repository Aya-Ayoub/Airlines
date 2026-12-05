// Ping-pong: round-trip time between rank 0 and rank 1 as a function of message size.
//
//   mpirun -np 2 ./build/pingpong [out.csv] [max_bytes]
//
// For every size 1 B, 2 B, 4 B ... max_bytes (default 32 MB):
//   rank 0 sends n bytes to rank 1, rank 1 sends the same n bytes back (MPI_Send / MPI_Recv).
//   We time `reps` round trips, repeat that TRIALS times and keep the MEDIAN trial.
// Output CSV columns:
//   bytes, reps, rtt_us (one round trip), oneway_us (= rtt/2), bandwidth_MBps (= bytes / oneway, 1 MB = 1e6 B)
// Extra ranks (if any) just wait at the barriers, so -np 2 is the normal use.
#include <mpi.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
using namespace std;

static const int TRIALS = 5;
static const int WARMUP = 5;

int main(int argc, char** argv) {
    MPI_Init(&argc, &argv);
    int rank, size;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);
    if (size < 2) {
        if (rank == 0) fprintf(stderr, "need at least 2 ranks: mpirun -np 2 %s\n", argv[0]);
        MPI_Finalize();
        return 1;
    }
    const char* out_path = argc > 1 ? argv[1] : nullptr;
    size_t max_bytes = argc > 2 ? (size_t)atoll(argv[2]) : (32u << 20);

    // touch every page once so the first measurement does not pay for page faults
    vector<char> buf(max_bytes + 1);
    memset(buf.data(), rank + 1, buf.size());

    FILE* out = nullptr;
    if (rank == 0) {
        if (out_path) out = fopen(out_path, "w");
        const char* hdr = "bytes,reps,rtt_us,oneway_us,bandwidth_MBps\n";
        if (out) fputs(hdr, out);
        fputs(hdr, stdout);
    }

    for (size_t n = 1; n <= max_bytes; n *= 2) {
        // many repetitions for tiny messages (they are fast and noisy), few for big ones
        long reps = (long)min<size_t>(20000, max<size_t>(10, (256u << 20) / max<size_t>(n, 1)));
        reps = min<long>(reps, 20000);

        auto one_trial = [&](long r) -> double {   // returns seconds for r round trips (valid on rank 0)
            MPI_Barrier(MPI_COMM_WORLD);
            double t0 = MPI_Wtime();
            for (long i = 0; i < r; i++) {
                if (rank == 0) {
                    MPI_Send(buf.data(), (int)n, MPI_CHAR, 1, 0, MPI_COMM_WORLD);
                    MPI_Recv(buf.data(), (int)n, MPI_CHAR, 1, 1, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
                } else if (rank == 1) {
                    MPI_Recv(buf.data(), (int)n, MPI_CHAR, 0, 0, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
                    MPI_Send(buf.data(), (int)n, MPI_CHAR, 0, 1, MPI_COMM_WORLD);
                }
            }
            return MPI_Wtime() - t0;
        };

        one_trial(WARMUP);                          // warm-up (connections, caches)
        vector<double> t;
        for (int k = 0; k < TRIALS; k++) t.push_back(one_trial(reps));

        if (rank == 0) {
            sort(t.begin(), t.end());
            double rtt = t[TRIALS / 2] / reps;      // median trial, seconds per round trip
            double oneway = rtt / 2;
            char line[160];
            snprintf(line, sizeof line, "%zu,%ld,%.3f,%.3f,%.2f\n", n, reps, rtt * 1e6, oneway * 1e6,
                     (double)n / oneway / 1e6);
            if (out) fputs(line, out);
            fputs(line, stdout);
            fflush(stdout);
        }
    }
    if (out) fclose(out);
    MPI_Finalize();
    return 0;
}