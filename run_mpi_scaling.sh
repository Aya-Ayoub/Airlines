DATA=data/airline_clean.csv
OUT=results/mpi_raw.csv
echo "mode,p,frac,run,total,read,compute,reduce" > $OUT
get() { echo "$1" | awk -v k="$2" '$1==k{print $2}'; }

./build/seq $DATA data/carriers.txt data/origins.txt results/mpi_tmp.csv > /dev/null   # warm-up
for r in 1 2 3; do
  o=$(./build/seq $DATA data/carriers.txt data/origins.txt results/mpi_tmp.csv)
  echo "seq,1,1.0,$r,$(get "$o" TIME_TOTAL),$(get "$o" TIME_LOAD),$(get "$o" TIME_COMPUTE),0" | tee -a $OUT
done

run() {  
  mpirun --oversubscribe -np $2 ./build/mpi_range $DATA data/carriers.txt data/origins.txt results/mpi_tmp.csv $3 > /dev/null 2>&1   # warm-up
  for r in 1 2 3; do
    o=$(mpirun --oversubscribe -np $2 ./build/mpi_range $DATA data/carriers.txt data/origins.txt results/mpi_tmp.csv $3 2>/dev/null)
    echo "$1,$2,$3,$r,$(get "$o" TIME_TOTAL),$(get "$o" TIME_READ),$(get "$o" TIME_COMPUTE),$(get "$o" TIME_REDUCE)" | tee -a $OUT
  done
}

for p in 1 2 4 8; do run strong $p 1.0; done
run weak 1 0.125
run weak 2 0.25
run weak 4 0.5
run weak 8 1.0
rm -f results/mpi_tmp.csv