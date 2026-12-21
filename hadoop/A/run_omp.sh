OUT=results/omp_raw.csv
echo "size,model,run,seconds" > $OUT
for f in 100MB 500MB full; do
  file=data/airline_$f.csv
  [ $f = full ] && file=data/airline_clean.csv
  OMP_SCHEDULE=static ./build/omp_reduction $file data/carriers.txt data/origins.txt results/omp_tmp.csv 8 > /dev/null
  for r in 1 2 3; do
    o=$(OMP_SCHEDULE=static ./build/omp_reduction $file data/carriers.txt data/origins.txt results/omp_tmp.csv 8)
    echo "$f,omp8,$r,$(echo "$o" | awk '$1=="TIME_TOTAL"{print $2}')" | tee -a $OUT
  done
done
rm -f results/omp_tmp.csv