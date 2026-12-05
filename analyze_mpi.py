#!/usr/bin/env python3
"""Analyse the MPI communication experiments.

  python3 analyze_mpi.py              both (whichever result files exist)
  python3 analyze_mpi.py pingpong     only results/pingpong.csv
  python3 analyze_mpi.py overlap      only results/overlap_raw.csv
  python3 analyze_mpi.py overlap results/sweep_c4096.csv results/sweep_c512.csv results/sweep_c128.csv
                                      overlap tables and plot for the FIRST file, plus a paired
                                      blocking-vs-overlap comparison for ALL the files given (one chunk
                                      size per file; the size is read from the name, e.g. sweep_c512.csv)

Ping-pong model:  one-way time  T(n) = alpha + n / beta
  alpha = latency (fixed cost per message), estimated from messages <= 64 B
  beta  = bandwidth, estimated from the slope of T(n) for messages >= 1 MiB
  n_half = alpha * beta : the message size where the fixed cost equals the transfer cost.
           Messages much smaller than n_half are latency-dominated, much larger are bandwidth-dominated.

Overlap: per (mode, processes) medians of the repeated runs, then
  saved time      = T_blocking - T_overlap
  hidden fraction = (wait_blocking - wait_overlap) / wait_blocking
  where wait = average time a worker spent blocked waiting for data (communication that was NOT hidden).
"""
import csv, os, re, statistics as st, sys
from math import comb
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

COUNTER_BYTES = 2562 * 8      # what each rank sends in MPI_Reduce (4*384 + 2*512 + 2 long longs) = 20,496 B
CHUNK_BYTES = 4096 * 1024     # default chunk in mpi_overlap
FILE_BYTES = 639 * 10**6      # airline_clean.csv (~639 MB)


def fmt_bytes(n):
    for unit, d in (("MiB", 2**20), ("KiB", 2**10)):
        if n >= d:
            return f"{n / d:g} {unit}"
    return f"{n} B"


def pingpong():
    path = "results/pingpong.csv"
    if not os.path.exists(path):
        print("no", path); return
    rows = list(csv.DictReader(open(path)))
    n = [int(r["bytes"]) for r in rows]
    t = [float(r["oneway_us"]) for r in rows]            # microseconds
    bw = [float(r["bandwidth_MBps"]) for r in rows]

    alpha = st.median(x for b, x in zip(n, t) if b <= 64)           # us
    big = [(b, x) for b, x in zip(n, t) if b >= 2**20]
    if len(big) >= 2:                                               # least squares slope, us per byte
        mb = sum(b for b, _ in big) / len(big); mt = sum(x for _, x in big) / len(big)
        slope = sum((b - mb) * (x - mt) for b, x in big) / sum((b - mb) ** 2 for b, _ in big)
    else:
        slope = (t[-1] - t[-2]) / (n[-1] - n[-2])
    beta = 1.0 / slope                                              # bytes per us == MB/s (1e6 B/s)
    n_half = alpha * beta                                           # bytes
    peak = max(bw)

    print("== Ping-pong (one-way = round trip / 2) ==")
    print(f"latency alpha            : {alpha:.2f} us   (median of messages <= 64 B)")
    print(f"bandwidth beta           : {beta / 1000:.2f} GB/s  (slope for messages >= 1 MiB)")
    print(f"peak measured bandwidth  : {peak / 1000:.2f} GB/s at {fmt_bytes(n[bw.index(peak)])}")
    print(f"n_half = alpha * beta    : {fmt_bytes(int(n_half))}   (latency = transfer time at this size)")
    print()
    print(f"{'size':>10} {'one-way us':>12} {'MB/s':>10} {'latency share':>14}")
    for b, x, w in zip(n, t, bw):
        if b in (1, 64, 1024, 4096, 16384, 65536, 262144, 2**20, 2**22, 2**24, 2**25):
            print(f"{fmt_bytes(b):>10} {x:12.2f} {w:10.1f} {alpha / x:14.0%}")
    print()
    tc = alpha + COUNTER_BYTES / beta
    print(f"Our counters: {COUNTER_BYTES:,} B per rank (MPI_Reduce of all counters)")
    print(f"  model one-way time {tc:.1f} us, of which latency {alpha / tc:.0%}  ->",
          "latency-dominated" if COUNTER_BYTES < n_half else "bandwidth-dominated" if COUNTER_BYTES > 4 * n_half else "in the transition region")
    tk = alpha + CHUNK_BYTES / beta
    print(f"Chunk of {fmt_bytes(CHUNK_BYTES)}: model {tk / 1000:.2f} ms, latency share {alpha / tk:.2%} -> bandwidth-dominated")
    print(f"Whole file ({FILE_BYTES / 1e6:.0f} MB) at beta: {FILE_BYTES / beta / 1e6:.2f} s of pure transfer if sent from rank 0")
    print()

    fig, ax = plt.subplots(1, 2, figsize=(11, 4.2))
    ax[0].loglog(n, t, "o-", label="measured")
    model = [alpha + b / beta for b in n]
    ax[0].loglog(n, model, "--", label=f"model  {alpha:.2f} us + n / {beta / 1000:.1f} GB/s")
    ax[0].set_xlabel("message size (bytes)"); ax[0].set_ylabel("one-way time (us)")
    ax[0].set_title("Ping-pong: time vs message size"); ax[0].grid(alpha=.3, which="both"); ax[0].legend(fontsize=8)
    ax[1].semilogx(n, [x / 1000 for x in bw], "o-")
    ax[1].set_xlabel("message size (bytes)"); ax[1].set_ylabel("bandwidth (GB/s)")
    ax[1].set_title("Ping-pong: bandwidth vs message size"); ax[1].grid(alpha=.3, which="both")
    for a in ax:
        a.axvline(n_half, color="gray", ls=":", label=None)
        a.axvline(COUNTER_BYTES, color="red", ls=":")
        a.axvline(CHUNK_BYTES, color="green", ls=":")
    ax[0].text(n_half, ax[0].get_ylim()[0] * 1.3, " n_half", color="gray", fontsize=8)
    ax[0].text(COUNTER_BYTES, ax[0].get_ylim()[0] * 3, " counters", color="red", fontsize=8)
    ax[0].text(CHUNK_BYTES, ax[0].get_ylim()[0] * 1.3, " 4 MB chunk", color="green", fontsize=8)
    fig.tight_layout(); fig.savefig("plots/pingpong.png", dpi=150); plt.close(fig)
    print("wrote plots/pingpong.png\n")


def sign_p(wins, losses):
    """Two-sided exact sign test (ties dropped)."""
    n = wins + losses
    if n == 0:
        return 1.0
    k = max(wins, losses)
    return min(1.0, 2 * sum(comb(n, i) for i in range(k, n + 1)) / 2 ** n)


def paired(paths):
    """run_mpi.sh alternates blocking and overlap runs, so run k of one mode is paired with run k of the other."""
    print("== Paired comparison: blocking vs overlap (total time, seconds) ==")
    print("ovl wins = pairs in which overlap was faster; med(blk-ovl) > 0 means overlap saves time;")
    print("p = exact sign test (with several settings tested, treat only p < 0.01 as clear evidence)")
    print(f"{'chunk':>8} {'procs':>5} {'runs':>4} | {'blocking median (min-max)':>27} {'overlap median (min-max)':>27} | "
          f"{'wait blk':>8} {'wait ovl':>8} | {'ovl wins':>8} {'med(blk-ovl)':>12} {'p':>6}")
    fmt = lambda x: f"{st.median(x):.3f} ({min(x):.3f}-{max(x):.3f})"
    for path in paths:
        m = re.search(r"c(\d+)", os.path.basename(path))
        chunk = f"{m.group(1)} KB" if m else "-"
        rows = list(csv.DictReader(open(path)))
        for np in sorted({int(r["np"]) for r in rows}):
            def g(mode, col):
                return [float(r[col]) for r in sorted(rows, key=lambda r: int(r["run"]))
                        if r["mode"] == mode and int(r["np"]) == np]
            tb, to = g("blocking", "total"), g("overlap", "total")
            wb, wo = g("blocking", "wait_avg"), g("overlap", "wait_avg")
            d = [b - o for b, o in zip(tb, to)]
            wins = sum(1 for x in d if x > 0)
            losses = sum(1 for x in d if x < 0)
            print(f"{chunk:>8} {np:5d} {len(tb):4d} | {fmt(tb):>27} {fmt(to):>27} | "
                  f"{st.median(wb):8.3f} {st.median(wo):8.3f} | {wins:3d}/{len(d):<4d} {st.median(d):+12.3f} {sign_p(wins, losses):6.3f}")
    print()


def overlap(paths):
    for p in paths:
        if not os.path.exists(p):
            print("no", p); return
    path = paths[0]
    rows = list(csv.DictReader(open(path)))
    if any(r["ok"] != "1" for r in rows):
        print("WARNING: some runs did not match the sequential output - fix that before using these numbers!\n")
    cols = ("total", "root_read", "root_send_wait", "wait_avg", "wait_max", "compute_avg")
    data = {}
    for r in rows:
        data.setdefault((r["mode"], int(r["np"])), []).append({c: float(r[c]) for c in cols})
    med = lambda mode, np, c: st.median(x[c] for x in data[(mode, np)])
    nps = sorted({np for _, np in data})

    print("== Blocking vs overlap (medians of runs, seconds) ==")
    print(f"{'procs':>5} {'workers':>7} | {'T block':>8} {'T overlap':>9} {'saved':>7} {'speedup':>8} | "
          f"{'wait block':>10} {'wait ovl':>9} {'hidden':>7} | {'compute/worker':>14}")
    for np in nps:
        tb, to = med("blocking", np, "total"), med("overlap", np, "total")
        wb, wo = med("blocking", np, "wait_avg"), med("overlap", np, "wait_avg")
        hidden = (wb - wo) / wb if wb > 0 else float("nan")
        print(f"{np:5d} {np - 1:7d} | {tb:8.3f} {to:9.3f} {tb - to:7.3f} {tb / to:7.2f}x | "
              f"{wb:10.3f} {wo:9.3f} {hidden:7.0%} | {med('overlap', np, 'compute_avg'):14.3f}")
    print()
    print("Rank 0 (reader):")
    print(f"{'procs':>5} | {'read time':>9} {'send wait block':>15} {'send wait ovl':>13}")
    for np in nps:
        print(f"{np:5d} | {med('overlap', np, 'root_read'):9.3f} {med('blocking', np, 'root_send_wait'):15.3f} {med('overlap', np, 'root_send_wait'):13.3f}")
    print()

    fig, ax = plt.subplots(1, 2, figsize=(10, 4))
    w = 0.38
    xs = list(range(len(nps)))
    for i, (mode, lab) in enumerate((("blocking", "blocking"), ("overlap", "overlap (Isend/Irecv)"))):
        ax[0].bar([x + i * w for x in xs], [med(mode, np, "total") for np in nps], w, label=lab)
        ax[1].bar([x + i * w for x in xs], [med(mode, np, "wait_avg") for np in nps], w, label=lab)
    for a, ttl, yl in ((ax[0], "Total run time", "seconds"), (ax[1], "Time a worker waits for data", "seconds")):
        a.set_xticks([x + w / 2 for x in xs]); a.set_xticklabels([f"{np} procs" for np in nps])
        a.set_title(ttl); a.set_ylabel(yl); a.grid(alpha=.3, axis="y"); a.legend(fontsize=8)
    fig.tight_layout(); fig.savefig("plots/overlap.png", dpi=150); plt.close(fig)
    print("wrote plots/overlap.png (from " + path + ")\n")
    paired(paths)


if __name__ == "__main__":
    what = sys.argv[1] if len(sys.argv) > 1 else "all"
    files = sys.argv[2:] or ["results/overlap_raw.csv"]
    os.makedirs("plots", exist_ok=True)
    if what in ("all", "pingpong"): pingpong()
    if what in ("all", "overlap"): overlap(files)