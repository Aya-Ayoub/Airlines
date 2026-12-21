#include <mpi.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
using namespace std;

static const int MAXC = 32, MAXA = 512, NC = MAXC * 12;
static vector<string> carriers, airports;
static int8_t  carrier_lut[65536];
static int16_t airport_lut[32768];

enum { OFF_CF = 0, OFF_CC = NC, OFF_CD = 2 * NC, OFF_CA = 3 * NC,
       OFF_AF = 4 * NC, OFF_AD = 4 * NC + MAXA, OFF_BAD = 4 * NC + 2 * MAXA,
       OFF_LINES = OFF_BAD + 1, TOTAL = OFF_LINES + 1 };

static inline int carrier_key(const char* p) { return ((unsigned char)p[0] << 8) | (unsigned char)p[1]; }
static inline int airport_key(const char* p) { return ((p[0] & 31) << 10) | ((p[1] & 31) << 5) | (p[2] & 31); }
struct Rec { int month, carrier, origin, cancelled, dep, arr; };

static inline bool parse_line(const char* p, Rec& r) {
    const char* f[12]; int n = 0; f[n++] = p;
    while (n < 12) {
        while (*p != ',' && *p != '\n') ++p;
        if (*p != ',') break;
        ++p; f[n++] = p;
    }
    if (n < 12) return false;
    r.month = atoi(f[1]);
    r.carrier = carrier_lut[carrier_key(f[4])];
    r.origin = airport_lut[airport_key(f[6])];
    r.cancelled = atoi(f[9]); r.dep = atoi(f[10]); r.arr = atoi(f[11]);
    return r.carrier >= 0 && r.origin >= 0 && r.month >= 1 && r.month <= 12;
}
static void load_list(const char* path, vector<string>& out) {
    ifstream f(path); string s;
    while (getline(f, s)) if (!s.empty()) out.push_back(s);
}

int main(int argc, char** argv) {
    MPI_Init(&argc, &argv);
    int rank, size;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);
    if (argc < 5) {
        if (rank == 0) fprintf(stderr, "usage: %s data.csv carriers.txt origins.txt out.csv [fraction]\n", argv[0]);
        MPI_Finalize(); return 1;
    }
    double frac = (argc >= 6) ? atof(argv[5]) : 1.0;   // for weak scaling: use only this part of the file

    load_list(argv[2], carriers); load_list(argv[3], airports);
    memset(carrier_lut, -1, sizeof carrier_lut);
    memset(airport_lut, -1, sizeof airport_lut);
    for (size_t i = 0; i < carriers.size(); i++) carrier_lut[carrier_key(carriers[i].c_str())] = i;
    for (size_t i = 0; i < airports.size(); i++) airport_lut[airport_key(airports[i].c_str())] = i;

    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror("open"); MPI_Abort(MPI_COMM_WORLD, 1); }
    fseek(f, 0, SEEK_END);
    long long fsize = ftell(f);
    long long N = (frac >= 1.0) ? fsize : (long long)(fsize * frac);

    MPI_Barrier(MPI_COMM_WORLD);
    double tA = MPI_Wtime();

    long long start = N * rank / size, end = N * (rank + 1) / size;
    long long s = (start > 0) ? start - 1 : 0;           // one byte before, to see if a line starts exactly at start
    long long e = min(end + 4096, fsize);                // a bit after, to finish my last line
    size_t len = (size_t)(e - s);
    vector<char> buf(len + 1);
    fseek(f, s, SEEK_SET);
    if (fread(buf.data(), 1, len, f) != len) { fprintf(stderr, "read error\n"); MPI_Abort(MPI_COMM_WORLD, 1); }
    fclose(f);
    buf[len] = '\n';                                     // sentinel so parsing never runs off the end
    double tB = MPI_Wtime();                             // read finished

    vector<long long> cnt(TOTAL, 0), glob(TOTAL, 0);
    size_t i = 0;
    if (start > 0) { while (i < len && buf[i] != '\n') i++; i++; }   // skip half line (previous rank owns it)
    while (i < len && s + (long long)i < end) {
        Rec r;
        cnt[OFF_LINES]++;
        if (!parse_line(buf.data() + i, r)) cnt[OFF_BAD]++;
        else {
            int k = r.carrier * 12 + (r.month - 1);
            cnt[OFF_CF + k]++;
            if (r.cancelled) cnt[OFF_CC + k]++;
            else {
                cnt[OFF_CD + k] += r.dep; cnt[OFF_CA + k] += r.arr;
                cnt[OFF_AF + r.origin]++; cnt[OFF_AD + r.origin] += r.dep;
            }
        }
        while (i < len && buf[i] != '\n') i++;
        i++;
    }
    double tC = MPI_Wtime();                             // compute finished

    MPI_Reduce(cnt.data(), glob.data(), TOTAL, MPI_LONG_LONG, MPI_SUM, 0, MPI_COMM_WORLD);
    double tD = MPI_Wtime();

    double mine[3] = { tB - tA, tC - tB, (double)cnt[OFF_LINES] };
    if (rank != 0) {
        MPI_Send(mine, 3, MPI_DOUBLE, 0, 1, MPI_COMM_WORLD);
    } else {
        double maxread = mine[0], maxcomp = mine[1];
        printf("rank 0: read=%.3f compute=%.3f lines=%.0f\n", mine[0], mine[1], mine[2]);
        for (int r = 1; r < size; r++) {
            double t[3];
            MPI_Recv(t, 3, MPI_DOUBLE, r, 1, MPI_COMM_WORLD, MPI_STATUS_IGNORE);
            printf("rank %d: read=%.3f compute=%.3f lines=%.0f\n", r, t[0], t[1], t[2]);
            maxread = max(maxread, t[0]); maxcomp = max(maxcomp, t[1]);
        }
        FILE* out = fopen(argv[4], "w");
        fprintf(out, "carrier,month,flights,cancelled,sum_dep,sum_arr\n");
        long long tot_fl = 0, tot_flown = 0, tot_dep = 0, tot_arr = 0;
        for (size_t c = 0; c < carriers.size(); c++)
            for (int m = 0; m < 12; m++) {
                int k = c * 12 + m;
                fprintf(out, "%s,%d,%lld,%lld,%lld,%lld\n", carriers[c].c_str(), m + 1,
                        glob[OFF_CF + k], glob[OFF_CC + k], glob[OFF_CD + k], glob[OFF_CA + k]);
                tot_fl += glob[OFF_CF + k]; tot_flown += glob[OFF_CF + k] - glob[OFF_CC + k];
                tot_dep += glob[OFF_CD + k]; tot_arr += glob[OFF_CA + k];
            }
        fclose(out);
        vector<pair<double, int>> worst;
        for (size_t a = 0; a < airports.size(); a++)
            if (glob[OFF_AF + a] >= 5000) worst.push_back({(double)glob[OFF_AD + a] / glob[OFF_AF + a], (int)a});
        sort(worst.rbegin(), worst.rend());
        printf("\nTOP 10 WORST ORIGIN AIRPORTS\n");
        for (size_t j = 0; j < worst.size() && j < 10; j++)
            printf("%2zu. %s  %.2f min\n", j + 1, airports[worst[j].second].c_str(), worst[j].first);
        printf("\nCHECK lines=%lld used=%lld bad=%lld flown=%lld sum_dep=%lld sum_arr=%lld\n",
               glob[OFF_LINES], tot_fl, glob[OFF_BAD], tot_flown, tot_dep, tot_arr);
        printf("TIME_TOTAL %.3f\nTIME_READ %.3f\nTIME_COMPUTE %.3f\nTIME_REDUCE %.3f\n",
               tD - tA, maxread, maxcomp, tD - tC);
    }
    MPI_Finalize();
    return 0;
}