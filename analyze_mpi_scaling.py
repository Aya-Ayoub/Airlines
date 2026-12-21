import csv, statistics as st
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

rows = list(csv.DictReader(open("results/mpi_raw.csv")))
def med(mode, p, key):
    return st.median(float(r[key]) for r in rows
                     if r["mode"] == mode and int(r["p"]) == p and r[key] != "")

P = [1, 2, 4, 8]
TS_T, TS_C = med("seq", 1, "total"), med("seq", 1, "compute")
OMP_E2E  = {1: 0.91, 2: 1.25, 4: 1.62, 8: 1.64}   
OMP_COMP = {1: 1.05, 2: 1.45, 4: 2.14, 8: 2.85}  

print(f"Sequential on this PC: total={TS_T:.3f}  compute={TS_C:.3f}\n")
print("STRONG SCALING (full file)")
print("p  total  read   compute reduce | S_total E_total f     | S_compute | OpenMP S_total")
S_t, S_c, E = [], [], []
for p in P:
    t, rd, cp, rc = (med("strong", p, k) for k in ("total", "read", "compute", "reduce"))
    s, sc = TS_T / t, TS_C / cp
    f = (1 / s - 1 / p) / (1 - 1 / p) if p > 1 else float("nan")
    S_t.append(s); S_c.append(sc); E.append(s / p)
    print(f"{p}  {t:.3f}  {rd:.3f}  {cp:.3f}  {rc:.3f}  | {s:.2f}    {s/p:.2f}    {f:.3f} | {sc:.2f}      | {OMP_E2E[p]}")

print("\nWEAK SCALING (file = p/8 of full)")
wt = [med("weak", p, "total") for p in P]
we = [wt[0] / t for t in wt]
for p, t, e in zip(P, wt, we):
    print(f"p={p}  total={t:.3f}  weak efficiency={e:.2f}")

fig, ax = plt.subplots(1, 2, figsize=(10, 4))
ax[0].plot(P, S_t, "o-", label="MPI end-to-end")
ax[0].plot(P, S_c, "s-", label="MPI compute")
ax[0].plot(P, [OMP_E2E[p] for p in P], "^--", label="OpenMP end-to-end")
ax[0].plot(P, [OMP_COMP[p] for p in P], "v--", label="OpenMP compute")
ax[0].plot(P, P, "k:", label="ideal")
ax[0].set_xlabel("processes / threads"); ax[0].set_ylabel("speedup"); ax[0].set_xticks(P)
ax[0].set_title("Strong scaling: speedup"); ax[0].legend(fontsize=8); ax[0].grid(alpha=.3)
ax[1].plot(P, E, "o-", label="MPI end-to-end")
ax[1].plot(P, [OMP_E2E[p] / p for p in P], "^--", label="OpenMP end-to-end")
ax[1].axhline(1, color="k", ls=":")
ax[1].set_xlabel("processes / threads"); ax[1].set_ylabel("efficiency"); ax[1].set_xticks(P)
ax[1].set_title("Strong scaling: efficiency"); ax[1].legend(fontsize=8); ax[1].grid(alpha=.3)
plt.tight_layout(); plt.savefig("plots/mpi_strong.png", dpi=150)

fig, ax = plt.subplots(1, 2, figsize=(10, 4))
ax[0].plot(P, wt, "o-", label="measured")
ax[0].axhline(wt[0], color="k", ls=":", label="ideal (flat)")
ax[0].set_ylim(bottom=0); ax[0].set_xticks(P)
ax[0].set_xlabel("processes (file = p/8 of full)"); ax[0].set_ylabel("time (s)")
ax[0].set_title("Weak scaling: time"); ax[0].legend(fontsize=8); ax[0].grid(alpha=.3)
ax[1].plot(P, we, "o-"); ax[1].axhline(1, color="k", ls=":")
ax[1].set_ylim(0, 1.1); ax[1].set_xticks(P)
ax[1].set_xlabel("processes"); ax[1].set_ylabel("weak efficiency = T1/Tp")
ax[1].set_title("Weak scaling: efficiency"); ax[1].grid(alpha=.3)
plt.tight_layout(); plt.savefig("plots/mpi_weak.png", dpi=150)
print("\nsaved plots/mpi_strong.png and plots/mpi_weak.png")