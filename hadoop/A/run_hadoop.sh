JAR='/opt/hadoop/share/hadoop/tools/lib/hadoop-streaming-*.jar'
OUT=results/hadoop_times.csv
echo "size,run,seconds" > $OUT
for f in 100MB 500MB full; do
  file=airline_$f.csv
  [ $f = full ] && file=airline_clean.csv
  for r in 1 2 3; do
    docker exec namenode hdfs dfs -rm -r -f /out/h$f > /dev/null 2>&1
    s=$(date +%s.%N)
    docker exec namenode bash -c "hadoop jar $JAR -D mapreduce.job.reduces=1 -files file:///tmp/mapper,file:///tmp/reducer -input /airline/$file -output /out/h$f -mapper ./mapper -reducer ./reducer" > results/hadoop_job_${f}_$r.log 2>&1
    e=$(date +%s.%N)
    echo "$f,$r,$(awk "BEGIN{print $e-$s}")" | tee -a $OUT
  done
done