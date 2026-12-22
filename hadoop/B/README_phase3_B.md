Phase 3 Report, Part B: HDFS and Fault Tolerance
Nada Waleed
HDFS inspection
The cluster ran in Docker (image apache/hadoop:3) with 1 NameNode, 3 DataNodes, 1 ResourceManager and 3 NodeManagers, all on one laptop. The uploaded file airline_clean.csv is 670,038,957 bytes. With a 128 MiB block size HDFS split it into 5 blocks: four of 134,217,728 bytes and one of 133,168,045 bytes. At replication 3 every DataNode held a copy of every block, using 675,298,248 bytes each. fsck reported HEALTHY with no missing or under-replicated blocks.
The configured capacity of 2.95 TB is not real storage: each container reports the same laptop disk.
Replication	Total DFS Used	datanode1	datanode2	datanode3
3	1.89 GB	644 MB	644 MB	644 MB
2	1.26 GB	644 MB	empty	644 MB
1	644 MB	258 MB	empty	386 MB
Storage grew in proportion to the replication factor. At replication 1, fsck still said HEALTHY because the target was met, but losing datanode1 or datanode3 would have lost data. Returning to 3 made HDFS copy the blocks again.
![ResourceManager application page.](image.png)
Failure experiment
The job was Hadoop Streaming with cat as mapper and cksum as reducer (2 reducers, 5 map tasks, speculative execution off). Worker 1 (datanode1 and nodemanager1) was killed at 18:38:39, at about 75% map progress. The ApplicationMaster was on another node.
We shortened the dead-node timeouts to about 50 s for HDFS (default about 10.5 minutes) and 30 s for YARN (default 10 minutes).
Measure	No failure	Worker killed
Run time	1 min 40 s	3 min 4 s
Map tasks launched	5	7
Map tasks killed	0	2
Output	reference	identical
About 42 s after the kill, map progress fell from 87% to 60%. Map output is stored on the worker’s local disk, not in HDFS, so output on the lost node had to be produced again on the surviving nodes. The reducers waited for it. The run took about 84% longer.
HDFS state	Under-replicated blocks	Average replication	Missing blocks
Before	0	3.0	0
During	5 (100%)	2.0	0
After restart	0	3.0	0
HDFS could not restore three copies during the failure because only two DataNodes remained. YARN listed nodemanager1 as LOST.
This is a partial failure: one part of the system stopped while the rest continued. The system detected it through missing heartbeats, which cannot distinguish a dead node from a very slow or disconnected one.
Add screenshot: ResourceManager application page.
Consistency and replication
HDFS files are written once and then only appended to, with a single writer at a time. This avoids conflicting updates between replicas. A block is written through a pipeline of DataNodes, and checksums detect corrupted data. Readers can rely on a file’s contents once it is closed; data still being written is not guaranteed to be visible unless the writer flushes it.
A replica that missed updates has an older generation stamp, so the NameNode can recognise it as stale and discard it. When a DataNode dies, reads use the other replicas, and the NameNode creates new copies if a suitable node is available.
The pipeline gives the same result after a failure because the input is unchanged, the map and reduce steps are deterministic, and only the output of a successful task attempt is committed. Our identical checksums support this for one run.
Stronger guarantees cost something. More replicas need more storage and write traffic. Forcing data to disk before acknowledging it adds latency. Our cluster has a single NameNode, which is a single point of failure; high availability needs a standby NameNode and shared journal nodes. Rack-aware placement needs more hardware and cross-rack traffic.
Limitations of MapReduce and lessons learned
Heavy disk and network use. Intermediate data is written to disk and shuffled. For a 670 MB input the job wrote about 2.16 GB to local disk and shuffled about 721 MB.
Overhead and recovery cost. Starting a job took about 10 s before any map progress. Losing one worker also lost finished map output, so completed work was repeated. The model also suits batch jobs better than iterative or interactive ones.
Lessons learned
• HEALTHY means the replication target is met, not that the data is safe from a failure.
• Surviving a node failure preserved correctness but nearly doubled run time.
• With 3 DataNodes and replication 3, there is no spare node to restore the third copy.
• Check counters rather than assuming a setting worked: our smaller split size had no effect, and the job still used 5 map tasks.