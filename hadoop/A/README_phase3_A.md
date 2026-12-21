# Phase 3: MapReduce job and performance

1. Start Hadoop: cd hadoop/A && docker compose up -d
2. Compile: g++ -O2 -static -std=c++17 -o build/mapper hadoop/A/mapper.cpp  (same for reducer.cpp)
3. Local test: cat data/airline_100MB.csv | ./build/mapper | LC_ALL=C sort | ./build/reducer
4. Copy to the container and upload the data:
   docker cp build/mapper namenode:/tmp/mapper ; docker cp build/reducer namenode:/tmp/reducer
   docker exec namenode hdfs dfs -mkdir -p /airline
   cat data/airline_clean.csv | docker exec -i namenode hdfs dfs -put - /airline/airline_clean.csv
5. Time Hadoop on 3 sizes: ./hadoop/A/run_hadoop.sh   (results/hadoop_times.csv)
6. Time serial and MPI: ./hadoop/A/run_compare.sh ; OpenMP: ./hadoop/A/run_omp.sh
7. Combiner experiment: run the streaming job with and without "-combiner ./reducer" and compare the counters.
