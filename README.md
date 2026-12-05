# Airline Delay Analytics (SW401)

Sequential baseline, OpenMP (Phase 1) and MPI (Phase 2) versions of the same computation: per carrier and
month flight counts and delay sums, plus the 10 worst origin airports.

Folders: `src/` (all programs), `preprocessing/` (cleaning scripts), `data/` (README only; the big CSVs are not
in the repo), `plots/`, `results/`.

## Data
See `data/README.md` for the download. Build the clean file with `preprocessing/run_preprocess.sh`; it creates
`data/airline_clean.csv` (639 MB). For timing, keep the project on the Linux disk (for example `~/Airlines`),
not under `/mnt/c`, because reading through the Windows disk is much slower.

## MPI parts

### Install (Ubuntu / WSL)
    sudo apt install -y openmpi-bin libopenmpi-dev        # no sudo needed if you are root
    mpirun --version

### Files
| File | What it is |
|---|---|
| `src/pingpong.cpp` | ping-pong between 2 ranks, round-trip time against message size |
| `src/mpi_overlap.cpp` | rank 0 reads and sends chunks, workers compute; mode `blocking` or `overlap` (Isend/Irecv double buffering) |
| `run_mpi.sh` | builds and runs the experiments |
| `hostfile` | Open MPI hostfile (this laptop: `localhost slots=8`) |
| `analyze_mpi.py` | tables and plots from the results |

### Run
    ./run_mpi.sh build                  # compile into build/
    ./run_mpi.sh pingpong               # -> results/pingpong.csv
    ./run_mpi.sh overlap                # full file, 2/4/8 processes, 3 runs each -> results/overlap_raw.csv
    ./run_mpi.sh all                    # build + pingpong + overlap
    python3 analyze_mpi.py              # prints the tables, writes plots/pingpong.png and plots/overlap.png

`overlap` checks every run against the sequential result (CSV and CHECK line); the last line must read
`ALL RUNS MATCH THE SEQUENTIAL RESULT`. A smaller file can be given as the second argument, for example
`./run_mpi.sh overlap data/airline_100MB.csv`.

Run one program by hand:

    mpirun --hostfile hostfile --bind-to none -np 4 ./build/mpi_overlap \
        data/airline_clean.csv data/carriers.txt data/origins.txt results/out.csv overlap 4096

The last two arguments are the mode (`overlap` or `blocking`) and the chunk size in KB.

### Options and troubleshooting
* Settings can be changed with environment variables: `RUNS=5`, `NPS="2 4 8"`, `CHUNK_KB=1024`, `PP_MAX=<bytes>`.
* Running as root (the default in WSL): the script adds `--allow-run-as-root` automatically.
* "Not enough slots" or binding errors: `MPIRUN_OPTS="--oversubscribe --bind-to none" ./run_mpi.sh ...`
* Warnings about single-copy / CMA in WSL: `export OMPI_MCA_btl_vader_single_copy_mechanism=none`
  (Open MPI 4) or `export OMPI_MCA_btl_sm_single_copy_mechanism=none` (Open MPI 5).
* All processes run on one machine, so ping-pong measures shared-memory MPI, not a network.
* Close other programs and plug in the charger before timing runs.