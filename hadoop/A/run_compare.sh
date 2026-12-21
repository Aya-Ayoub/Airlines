OUT=results/compare_raw.csv
echo "size,model,run,seconds" > $OUT
get() { echo "$1" | awk '$1=="TIME_TOTAL"{print $2}'; }
for f in 100MB 500MB full; do
  file=data/airline_$f.csv
  [ $f = full ] && file=data/airline_clean.csv
  ./build/seq $file data/carriers.txt data/origins.txt results/cmp_tmp.csv > /dev/null
  for r in 1 2 3; do
    o=$(./build/seq $file data/carriers.txt data/origins.txt results/cmp_tmp.csv)
    echo "$f,serial,$r,$(get "$o")" | tee -a $OUT
  done
  mpirun --oversubscribe -np 8 ./build/mpi_range $file data/carriers.txt data/origins.txt results/cmp_tmp.csv > /dev/null 2>&1
  for r in 1 2 3; do
    o=$(mpirun --oversubscribe -np 8 ./build/mpi_range $file data/carriers.txt data/origins.txt results/cmp_tmp.csv 2>/dev/null)
    echo "$f,mpi8,$r,$(get "$o")" | tee -a $OUT
  done
done
rm -f results/cmp_tmp.csv