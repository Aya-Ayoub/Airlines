#!/usr/bin/env bash
# Run the MPI communication experiments.
#   ./run_mpi.sh build              compile the MPI programs into build/
#   ./run_mpi.sh pingpong           ping-pong, 2 ranks            -> results/pingpong.csv
#   ./run_mpi.sh overlap [DATA]     blocking vs overlap, P=2,4,8  -> results/overlap_raw.csv
#                                   (3 runs each, every run checked against the sequential result)
#   ./run_mpi.sh all [DATA]         build + pingpong + overlap
# Then:  python3 analyze_mpi.py     (tables + plots/pingpong.png, plots/overlap.png)
# DATA defaults to data/airline_clean.csv (the full 639 MB file).
# Extra mpirun flags can be added with:  MPIRUN_OPTS="--oversubscribe" ./run_mpi.sh ...
set -uo pipefail
cd "$(dirname "$0")"

CMD=${1:-all}
DATA=${2:-data/airline_clean.csv}
C=data/carriers.txt; O=data/origins.txt
RUNS=${RUNS:-3}
NPS=${NPS:-"2 4 8"}
CHUNK_KB=${CHUNK_KB:-4096}
OPTS=${MPIRUN_OPTS:---bind-to none}
[ "$(id -u)" = 0 ] && OPTS="$OPTS --allow-run-as-root"      # WSL users are often root; Open MPI refuses otherwise
HOSTARG=""; [ -f hostfile ] && HOSTARG="--hostfile hostfile"
mkdir -p build results plots

build() {
  g++ -O2 -o build/seq src/seq.cpp || exit 1
  for p in pingpong mpi_overlap mpi_range; do
    [ -f src/$p.cpp ] && { mpicxx -O2 -std=c++17 -o build/$p src/$p.cpp || exit 1; echo "built build/$p"; }
  done
}

pingpong() {
  [ -x build/pingpong ] || build
  mpirun $OPTS $HOSTARG -np 2 ./build/pingpong results/pingpong.csv ${PP_MAX:-33554432}
}

overlap() {
  [ -x build/mpi_overlap ] || build
  [ -f "$DATA" ] || { echo "missing $DATA"; exit 1; }
  ./build/seq "$DATA" $C $O results/ref_seq.csv > results/ref_seq.out
  REF_CHECK=$(grep "^CHECK" results/ref_seq.out)
  echo "sequential: $REF_CHECK"
  RAW=results/overlap_raw.csv
  echo "mode,np,run,total,root_read,root_send_wait,wait_avg,wait_max,compute_avg,ok" > $RAW
  BAD=0
  for np in $NPS; do
    for r in $(seq $RUNS); do
      for mode in blocking overlap; do          # interleaved so slow drift hits both modes equally
        mpirun $OPTS $HOSTARG -np $np ./build/mpi_overlap "$DATA" $C $O results/mpi_out.csv $mode $CHUNK_KB > results/mpi_run.out 2>results/mpi_run.err
        ok=1
        [ "$(grep "^CHECK" results/mpi_run.out)" = "$REF_CHECK" ] || ok=0
        cmp -s results/mpi_out.csv results/ref_seq.csv || ok=0
        [ $ok = 1 ] || { BAD=1; echo "!!! MISMATCH: $mode np=$np run=$r"; head -3 results/mpi_run.err; }
        g() { awk -v k="$1" "\$1==k{print \$2}" results/mpi_run.out; }
        echo "$mode,$np,$r,$(g TIME_TOTAL),$(g ROOT_READ),$(g ROOT_SEND_WAIT),$(g WORKER_WAIT_AVG),$(g WORKER_WAIT_MAX),$(g WORKER_COMPUTE_AVG),$ok" >> $RAW
        printf "%-9s np=%d run=%d  total=%s  worker_wait=%s  worker_compute=%s  %s\n" $mode $np $r "$(g TIME_TOTAL)" "$(g WORKER_WAIT_AVG)" "$(g WORKER_COMPUTE_AVG)" $([ $ok = 1 ] && echo OK || echo FAIL)
      done
    done
  done
  [ $BAD = 0 ] && echo "ALL RUNS MATCH THE SEQUENTIAL RESULT" || echo "SOME RUNS DID NOT MATCH - see !!! lines"
}

case "$CMD" in
  build)    build ;;
  pingpong) pingpong ;;
  overlap)  overlap ;;
  all)      build; pingpong; overlap ;;
  *) echo "usage: $0 build|pingpong|overlap|all [DATA]"; exit 1 ;;
esac