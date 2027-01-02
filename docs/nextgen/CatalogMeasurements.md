# Catalog measurements

These are single runs of the C catalog and comparison engine in a shared Linux
x86-64 environment. The VM reported a Xeon Platinum 8573C, GCC 14.2.0,
OpenSSL 3.5.10 and Zstandard 1.5.7. C code was built with `-O2`. Timings
use the monotonic clock. CPU and cache state were uncontrolled and other
work ran concurrently.

The first build, CCC1, used 48-byte frame descriptors and searched directory
rows directly. The second build, CCC2, adds a 16-byte routing prefix for the
first basename of every 128-row frame. Current builds use CCC2 exclusively.
A tied prefix is resolved against the complete name. A separate test checks
1,040 files across five directories with identical 16-byte prefixes,
including directory ranges starting or ending inside shared frames.

## Scope of the measurements

| Workload | What the benchmark exercises | Important limits |
| --- | --- | --- |
| 270,000 real directory entries | Full file enumeration, metadata, opening and hashing regular files, two external sort runs, one large posting list, publication, verification and exact digest probes | Generated tiny files in one directory on the workspace volume. Files were just created and can be cached. |
| 17,000,000 generated entries | Real frame encoding, spilling, merging, durable publication calls, verification, reopening and exact digest probes | The data generator replaces directory enumeration. No large collection of source files was read. The catalog and scratch reside on tmpfs. |
| 170,000,000 input groups | Production `cc_compare` and pair statistics, one independent cursor and checked page cache per handle | Ten views of the same catalog represent complete overlap. They share the same underlying bytes. This is a benchmark-only fixture with synthetic labels and an empty plan. |

### A scan of 270,000 files

Each fourth file contains the same eight bytes. The other files contain their
own generated path. There were 202,501 distinct nonempty groups, including
one with 67,500 occurrences. The source contained 3,982,500 logical bytes.
The scan timer excludes creation and deletion of fixtures. Lookup is a pass
of 202,501 permuted successful digest queries after the independent check.

| Format | Catalog bytes | B/file | Scan through publication | Reopen and verify | Mean lookup |
| --- | ---: | ---: | ---: | ---: | ---: |
| CCC1 | 21,123,072 | 78.23 | 6.60 s | 0.61 s | 33.20 µs |
| CCC2 | 21,196,800 | 78.51 | 13.89 s | 0.61 s | 11.73 µs |

### A catalog of 17 million generated files

The generator emits siblings named like `DSC_000000001.ARW` with common
permissions, sequential timestamps and no extended attributes. It derives
distinct SHA-512 digests from the generated names. One logical size is set
to 16 GiB to exercise the wide-size encoding. That row does not imply
hashing 16 GiB. Repetitive names and metadata compress especially well.
The [architecture model](architecture/Measurements.md) uses a different
distribution of names, directories and metadata.

| Format | Catalog bytes | B/file | Build including verification | Open | Separate deep verification |
| --- | ---: | ---: | ---: | ---: | ---: |
| CCC1 | 1,563,459,584 | 91.97 | 118.44 s | 10.3 ms | 29.02 s |
| CCC2 | 1,565,618,176 | 92.10 | 81.21 s | 46.5 ms | 37.99 s |

The extra routing information cost 2,158,592 bytes on disk, approximately
0.127 bytes per file. One open CCC2 handle holds 2,125,008 bytes for
132,813 name prefixes and 2,428,576 bytes for 303,572 digest prefixes.
This is about 4.34 MiB of resident routing tables per source. Frame buffers,
the application, project data and operating system cache require more space.
On these synthetic inputs, verification allocates another 204 MB for row
and group cross-checks. The peak resident memory was not measured.

| Digest probe | Mean | p50 | p95 | p99 |
| --- | ---: | ---: | ---: | ---: |
| CCC1 hit | 21.13 µs | 6.11 µs | 10.25 µs | 153.74 µs |
| CCC1 miss | 18.00 µs | 5.81 µs | 9.69 µs | 104.50 µs |
| CCC2 hit | 19.92 µs | 5.62 µs | 10.06 µs | 82.74 µs |
| CCC2 miss | 17.35 µs | 5.42 µs | 10.05 µs | 77.55 µs |

The hit and miss passes each contain 100,000 deterministic probes. A miss
changes only the last byte of a known SHA-512 digest, retaining all eight
routing bytes and the original length. Each successful query checks the
entire digest, byte length and occurrence count. Probe latency includes
the clock call. Percentiles use nearest ranks. All reads follow a complete
verification and are warm.

### Ten handles with complete overlap

| Format | Open ten handles | Merge 170M input groups |
| --- | ---: | ---: |
| CCC1 | 154.7 ms | 35.58 s |
| CCC2 | 412.1 ms | 33.73 s |

All 45 pairs and the ten-way bucket reported exactly 17,000,000 shared
groups containing 17,468,869,167 logical unique bytes. The single-source
bucket is empty. The merge time excludes handle creation and querying.

The replica query test issues 1,000 requests per route with a miss every
fifth request. A single time sample covers **all ten handles**. For a
successful digest probe it finds the group, resolves its singleton occurrence,
materializes the row and checks its name and key. For the other route it
performs an exact path lookup and checks the same facts. Misses differ from
existing entries by the last byte of the digest or basename.

| Query across ten handles | Samples | p50 | p95 | p99 |
| --- | ---: | ---: | ---: | ---: |
| CCC1 digest hit | 800 | 0.493 ms | 2.667 ms | 4.043 ms |
| CCC1 digest miss | 200 | 0.047 ms | 0.115 ms | 0.882 ms |
| CCC1 path hit | 800 | 11.636 ms | 18.903 ms | 23.919 ms |
| CCC1 path miss | 200 | 11.362 ms | 17.433 ms | 21.608 ms |
| CCC2 digest hit | 800 | 0.505 ms | 2.495 ms | 4.453 ms |
| CCC2 digest miss | 200 | 0.046 ms | 0.421 ms | 1.521 ms |
| CCC2 path hit | 800 | 0.499 ms | 2.076 ms | 3.518 ms |
| CCC2 path miss | 200 | 0.417 ms | 2.356 ms | 4.253 ms |

The ten-handle path-hit p95 fell from 18.903 ms to 2.076 ms. The latter is
below the 5 ms warm target in this fixture. Opening a handle takes longer
because it now loads and checks the frame prefixes. The improvement is
specific to names distinguishable by a short prefix. Repeated long prefixes
can still require decoding several boundary frames. Variations in scan and
digest timings across these single runs cannot be attributed solely to the
descriptor change.

The measurements do not establish cold lookup times, performance on
removable drives or network mounts, memory peaks, a ten-disk ingest rate,
disjoint merges, or GUI latency. Performance targets are diagnostic and
do not override exact comparison and integrity checks.

## Repeat queries in the same process

A follow-up run used the CCC2 aggregate cache on Linux with the release compiler flags. The result still occupied 1,565,618,176 bytes for 17,000,000 generated entries. Build and verification during publication took 110.50 s. Opening took 31.7 ms and the separate integrity pass took 28.61 s. The warm lookup hit and miss p95 values were 7.21 and 7.41 µs respectively. Hit p99 was 62.60 µs. Other workloads were active and the change in timing does not by itself establish an improvement.

The full-overlap merge of 170 million groups took 42.18 s. A repeat on the same ten open handles serialized the same totals in 0.013 ms. The benchmark compares both output buffers byte for byte. This last number excludes project and catalog opening, interface work and any disk latency. It represents only the small set of aggregate statistics. The cache holds no individual name, posting list, donor permission or copy decision.

The desktop serializes aggregate reads and retains one set of totals in memory for up to 128 selected sources and 65,536 different path multiplicities. Only observed multiplicities consume histogram slots. Reuse requires the exact ordered source UUIDs and current publication tokens. Changing one catalog forces a new merge. A plan edit affecting the project revision can reuse totals and recompute coverage by looking up full keys for up to 8,192 plan entries. Larger changed plans use the full merge. The CLI starts without a cache on every invocation. None of these thresholds affect the answers or constrain the catalog size.

## Reproduction

Run in the repository root on Linux. Use a disposable workspace with
sufficient free memory and disk. The 17M fixture builds a roughly 1.56 GB
catalog and a separate temporary stream of roughly 1.36 GB, plus working
memory. The directory fixture needs 270,000 inodes and storage for the
files. The test removes its own fixtures on successful completion.

```sh
make cli
cc -std=c11 -O2 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -Iinclude \
    tests/catalog.c out/libccurate.a -lcrypto -lzstd -lm -o /tmp/catalog-test
TMPDIR="$PWD" /tmp/catalog-test 270000
cc -std=c11 -O2 -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -Iinclude \
    tests/next_catalog_scale.c out/libccurate.a -lcrypto -lzstd -lm -o /tmp/catalog-scale
/tmp/catalog-scale 17000000 10
```

The optional second argument runs the replicated comparison and lookup
workload. Omitting it limits the test to one catalog. The physical scan
test uses the regular scanner. The scale driver provides its own
`cc_enumerate` implementation, so its object must precede the static
library on the linker command line.

## Binding and approval regression run

A repeat Linux run on 31 December 2026 used `make bench SCALE=17000000 SOURCES=10` with GCC and `-O2`. The updated flags occupy existing bits in a 64-byte row. The physical catalog had 1,565,618,176 bytes for 17,000,000 synthetic unique rows, or 92.10 bytes per row. Build took 105.46 s, opening took 71.5 ms, and independent verification took 33.21 s. Peak process RSS for the complete benchmark was 234,708 KiB. File contents in tmpfs and kernel caches are outside process RSS.

| Warm lookup in one catalog | Samples | Median | p95 | p99 |
|---|---:|---:|---:|---:|
| Digest present | 100,000 | 5.35 µs | 8.14 µs | 72.51 µs |
| Digest absent | 100,000 | 5.33 µs | 8.56 µs | 76.58 µs |

The full-overlap merge consumed 170,000,000 input groups in 52.15 s through ten independent handles on this one file. It produced 17,000,000 unique contents. Other tests ran concurrently. These measurements do not predict cold SSD latency, disk scan time, a ten-drive deployment or the memory footprint of a 17-million-placement project.

## Paging through a single 17-million-entry folder

Run `CC_BENCH_DIRECTORY=1 make bench SCALE=17000000 SOURCES=0` for the one-catalog case. A separate Linux run on 31 December 2026 used GCC with `-O2`, tmpfs, one synthetic root directory and an empty plan. Every row has a distinct digest. All but the first file have the same size, while timestamps increase monotonically. Sorting happens after verification and digest probes. Each timer includes the engine query and formatting up to 100 rows into a buffered stream.

| Descending order | First page including full sort | Page at offset 8,500,000 with cached order |
| --- | ---: | ---: |
| Size | 8.729 s | 1.049 ms |
| Modification time | 18.153 s | 2.218 ms |

This run produced 1,565,618,176 bytes (92.10 bytes per file), built in 98.06 s, opened in 20.4 ms and verified in 22.77 s. The median of 100,000 warm digest hits was 5.40 µs. A retained 32-bit order for all 17 million matches takes 68,000,000 bytes per tab, apart from the query descriptor and allocator overhead. Sorting also uses temporary arrays. These timings exclude project loading, GTK rendering, physical media and tree traversal. Cross-catalog rankings require additional work.

The retained order is scoped by source UUID, publication, sibling range, query and, for content-dependent columns, project snapshot. A source-local group number is meaningful only in that publication. Across catalogs, the engine compares all 64 digest bytes and the length. An empty file or directory is covered by its exact source and path. Empty files can still receive multiple destinations.

## Reading a large approved project

The Linux session test creates one folder and distinct four-byte files, scans and disconnects the source, then asks for the first 100 root entries. Every query returns the same one folder. Both modes use the same in-process command, reopen the source catalog and format the output. The session checks byte-identical results. The directory-order cache is disabled to isolate project handling. The full-read mode decodes the complete revision 3 project and rebuilds and validates the plan. The shared mode borrows a previously checked immutable project, as the desktop can do between requests.

| Generated files | Project state | Project bytes | Full read | Shared read |
|---:|---|---:|---:|---:|
| 50,000 | Empty | 372 | 0.100 ms | 0.093 ms |
| 50,000 | Draft | 5,650,506 | 23.176 ms | 0.093 ms |
| 50,000 | Approved | 8,300,645 | 38.439 ms | 0.123 ms |
| 250,000 | Empty | 372 | 0.273 ms | 0.260 ms |
| 250,000 | Draft | 28,550,506 | 420.178 ms | 0.311 ms |
| 250,000 | Approved | 41,800,645 | 244.154 ms | 0.277 ms |

These are seven-sample medians after one warm-up per mode on shared Linux x86-64, GCC `-O2`, tmpfs, 31 December 2026. Other workloads were running, including during the slower large draft trial. The planned folder adds one placement. The experiment excludes process startup, cold storage, GTK rendering, writes, initial approval and the actual copy. It does not establish latency at 17 million placements. A writer still needs its own decoded project and rewrites the complete file. Transfer operations allocate a contiguous span for all approved origins.

Run on a disposable test host with enough free inodes and space under `/tmp`. The test removes its own fixture on success.

~~~sh
make out/session-test
CC_BENCH_PLAN=50000 out/session-test
CC_BENCH_PLAN=250000 out/session-test
~~~

### Half a million planned files

A subsequent run with `CC_BENCH_PLAN=500000` at [f7b7da3](https://github.com/noderblade/CCurate/commit/f7b7da314e4cd1751546f10ab0f1b39a9d49647b) used 500,000 actual four-byte files on tmpfs with other tests sharing the host. The fixture scanned the files, renamed the source directory to take it offline and checked identical root listings for each pair of query modes. It then cleaned up its own files. Peak resident memory of the test process was 141,760 KiB. File data, filesystem cache and scratch storage are separate.

| State | Project bytes | Reload, median | Shared project, median |
| --- | ---: | ---: | ---: |
| Empty | 372 | 0.058 ms | 0.052 ms |
| Draft | 57,300,506 | 593.906 ms | 0.053 ms |
| Approved | 83,800,645 | 925.751 ms | 0.058 ms |

The root has one folder with all files beneath it. The numbers isolate the cost of loading project state for a repeated in-process request. They exclude GTK painting, the initial project open, approval and navigation through the half-million siblings.

## Project revision 3 integration run

The Linux x86-64 build from `e10c7d8` ran `make bench SCALE=17000000 SOURCES=10` with GCC and optimization level 2 on 31 December 2026. Other tests ran concurrently. The fixture generated records directly on tmpfs and created one CCC2 file.

| Measurement | Result |
| --- | ---: |
| Catalog bytes for 17,000,000 rows | 1,565,618,176 |
| Bytes per row | 92.10 |
| Build, including publication checks | 99.54 s |
| Open | 27.4 ms |
| Separate integrity check | 27.96 s |
| Digest hit, median / p95 / p99 | 5.58 / 10.36 / 91.10 µs |
| Digest miss, median / p95 / p99 | 5.29 / 7.04 / 68.41 µs |
| Full overlap of ten views of this file | 37.67 s |
| Same aggregate from cache, identical output | 0.268 ms |

Each warm digest run used 100,000 probes. The ten-view merge processed 170,000,000 input groups. The ten views shared storage. See the implementation record for the independent ten-catalog file tests. These measurements do not predict cold drive reads, the size of a catalog with long paths and extensive attributes, or the duration of a physical scan.

## Complete result orders on 17 million entries

The development pass for `54ab7fa` added a second timing for the middle page after a complete sort. This Linux x86-64 run used GCC with `-O2`, a single tmpfs catalog, one flat directory and 17 million generated paths with distinct SHA-512 keys. Compiler and test jobs shared the machine. Each timing materializes 100 entries without drawing a GTK window. Pages in the same row of this table use one in-process cache. Separate CLI invocations do not share that cache.

```sh
make out/catalog-scale
CC_BENCH_DIRECTORY=1 CC_BENCH_RESULTS=1 out/catalog-scale 17000000
```

| Scope and order | First page | Cached middle page |
| --- | ---: | ---: |
| Folder, descending size | 11.757 s | 1.266 ms |
| Folder, newest first | 11.695 s | 1.063 ms |
| Search, descending size | 15.877 s | 1.008 ms |
| Search, newest first | 19.103 s | 2.177 ms |
| Distinct content, digest | 0.075 s | 14.576 ms |
| Distinct content, newest first | 44.927 s | 1.379 ms |
| Distinct content, path before the ordered-range optimization | 85.915 s | 7.572 ms |

The file occupied 1,565,618,176 bytes (92.10 per entry). The generator supplies no embedded attributes and leaves format flags at zero. It does not model a mixed media collection. Open took 202.6 ms, integrity verification 78.22 s and construction 233.27 s. Over 100,000 warm hits the digest lookup median was 6.82 µs and p95 was 30.72 µs. Over 100,000 misses differing in the last byte the median was 6.35 µs and p95 was 9.06 µs. These are engineering measurements under variable load, with no pass or fail threshold.

## Disk Usage, 31 December 2026

The synthetic generator supplies a flat catalog with one distinct content key per path. Ten handles to one file model complete overlap. The 170 million input groups are repetitions of 17 million keys. This setup cannot measure independent disk throughput, an all-distinct collection or the latency of GTK drawing. Other builds and tests shared the CPU. The timings are single observations.

~~~sh
make out/catalog-scale
CC_BENCH_USAGE=1 CC_BENCH_ROOT=1 out/catalog-scale 17000000 10
CC_BENCH_USAGE=1 CC_BENCH_WALK=1 out/catalog-scale 20000 10
~~~

| Operation | Measured result |
| --- | ---: |
| Synthetic catalog | 1,565,618,176 bytes, 92.10 per row |
| Build, open and full verification | 97.23 s, 22.1 ms, 44.30 s |
| Full-overlap aggregate, then repeat using the same handles | 43.97 s, 0.011 ms |
| Ten marked last-row paths, depth five | 2.482 ms |
| All ten source totals, depth one | 46.954 s |

The depth-one path uses manifest totals for complete sources and still merges full digests to calculate the project union. Incomplete sources take the detailed traversal path to account for pending bytes. Fully verified flat catalogs can rank deeper leaves from row metadata. The 20,000-row run compared the complete serialized responses with the unoptimized traversal. At depth one both responses used 663 bytes and agreed byte for byte. Timings were 29.4 ms with the manifest and 161.8 ms by traversal. The depth-five results also agreed and took about 180 ms on both paths.

Before the manifest change, a full depth-five query over 17 million rows took 45.35 s on one handle and 370.51 s on ten. It ranked individual filenames as well as sources. The different depths do different work. There is no measured depth-five speedup at that scale. Omit `CC_BENCH_ROOT` to include the expensive deep chart queries.

## Ten independent catalogs with partial overlap

The generator created a separate publication with a different UUID for each of ten sources. Each catalog held 17,000,000 paths. The first 8,500,000 were shared across all ten. The remaining serial numbers were disjoint. The first payload had a synthetic 16 GiB length. Each other key represented a 17-byte filename. The generator supplied names and digests directly to the production builder. No physical source device was read.

A separate Linux process opened the approved project and compared it with counts calculated from the serial ranges. The comparison and both distributions agreed, including every pair and the single planned payload. The CLI comparison took 98.30 s under shared load. The largest child RSS observed by the status and comparison harness was 48,360 KiB. This excludes the generator, GTK, file cache and concurrent processes.

| Quantity | Observed |
| --- | ---: |
| Current paths | 170,000,000 |
| Space for ten complete catalog files | 15,656,652,800 bytes |
| Catalog bytes per current path | 92.10 |
| Distinct payloads | 93,500,000 |
| Distinct logical bytes | 18,769,369,167 |
| Payloads confined to one source | 85,000,000 |
| Shared payloads in each of 45 pairs | 8,500,000 |
| Distinct payloads outside the one-placement plan | 93,499,999 |

A second process checked each last page at offset 16,999,990 and all ten suppliers of the shared first payload from every catalog. Each request started the CLI and opened the project again. The ten page checks took 0.254–1.645 s each. The ten supplier checks took 0.250–1.807 s each. The largest child RSS in this second harness was 48,616 KiB. These are elapsed ranges for a specific sample, with no control over the OS cache.

The instrumented GTK baseline on the same catalogs first painted the active folder after 5.285, 2.639 and 6.052 seconds. All three visible groups painted after 5.285, 3.877 and 6.052 seconds. The third process aborted on exit after the final split. These observations preceded the shutdown and paged routing changes. Only the independent CLI comparison and navigation assertions completed successfully in that run.

### Second run after the desktop shutdown change

A new set of ten 17-million-entry catalogs occupied 15,656,652,800 bytes. Seven used the workspace filesystem and three used temporary memory-backed filesystems. This Linux run used the implementation published in [ca921bc](https://github.com/noderblade/CCurate/commit/ca921bc6e3a3cae503f0e65c43d7b1ca0aa7c77d). It preceded the independent name and digest table promotion change. No physical input disk or equivalent multi-terabyte transfer was involved. Cache state was uncontrolled.

Opening ten full routing tables took 0.813 s. Each mode ran 1,000 deterministic requests across the set. All successful probes checked the expected record and all misses had to be absent.

| Request | Samples | Median | p95 | p99 |
| --- | ---: | ---: | ---: | ---: |
| SHA-512 hit | 800 | 4.147 ms | 12.556 ms | 31.537 ms |
| SHA-512 miss | 200 | 1.869 ms | 8.176 ms | 10.998 ms |
| Path hit | 800 | 0.493 ms | 0.764 ms | 1.036 ms |
| Path miss | 200 | 0.941 ms | 2.647 ms | 8.730 ms |

The one-placement plan and complete comparison took 105.03 s together. The independent expectations matched all 45 pairs, 93,500,000 distinct payloads and 85,000,000 exclusive payloads. Opening the last ten rows in each source through fresh CLI processes took 0.038–0.171 s. Listing all ten known locations took 0.010–0.027 s per command. The project occupied 3,658 bytes before layout storage and 7,134 bytes after it.

Each process restored 25 tabs on an isolated X11 display with software rendering. The first active folder, first painted table and all visible groups were timed separately. The test switched sources, opened a deferred chart, reordered tabs and split a view. It required approval to survive and compared the full plan and comparison again after the last process exited. All five processes exited successfully. The final plan and comparison matched the initial outputs byte for byte.

| Restart | Active folder ready | Folder painted | All visible groups painted |
| ---: | ---: | ---: | ---: |
| 1 | 3.890 s | 4.161 s | 4.176 s |
| 2 | 3.891 s | 3.952 s | 3.963 s |
| 3 | 3.357 s | 3.525 s | 3.531 s |
| 4 | 4.491 s | 4.573 s | 4.587 s |
| 5 | 5.903 s | 6.083 s | 6.090 s |

The median first painted folder took 4.161 s. All five exceeded the three-second engineering target. This checks a specific shutdown sequence under shared load. It cannot establish the absence of other races.

### Independent name and digest routing

A follow-up ran ten new CLI processes per pass on the same catalogs. For each volume, it requested 100 rows, alternating first and last pages by volume. Every filename and every path and source multiplicity had to match. The original implementation loaded all names as a side effect of repeated digest lookups. The revised implementation promotes each table on its own after 64 lookups. Both use the same CCC2 data.

| Pass | Routing | Median command elapsed | Largest child RSS |
| ---: | --- | ---: | ---: |
| 1 | Combined | 1,423.45 ms | 48,556 KiB |
| 2 | Independent | 574.70 ms | 27,816 KiB |
| 3 | Independent | 378.15 ms | 27,816 KiB |
| 4 | Combined | 636.50 ms | 48,552 KiB |

Peak child RSS decreased by about 43%. The paired order reduces the effect of progressive cache warming. These elapsed times still include concurrent compilation, process startup, project validation and result formatting. They cannot be treated as isolated warm lookup timings or GUI latency.

### Workspace with independent routing

The subsequent Linux development build with independent routing repeated the entire scenario on the same ten input files. Each run used a new project and five separate desktop processes. Each of the 45 pair checks and both the before and after comparisons passed. Median time to the first painted table was 3.686 s. The complete comparison and plan took 125.18 s. Last-page access took 0.020–0.130 s and the shared location commands took 0.012–0.041 s. CPU load and cache state differed across runs, so timing differences alone do not establish the contribution of any one change.

| Restart | Active folder ready | Folder painted | All visible groups painted |
| ---: | ---: | ---: | ---: |
| 1 | 3.620 s | 3.928 s | 3.937 s |
| 2 | 3.125 s | 3.282 s | 3.319 s |
| 3 | 3.529 s | 3.686 s | 3.689 s |
| 4 | 3.471 s | 3.578 s | 3.586 s |
| 5 | 4.266 s | 4.480 s | 4.486 s |

The ten catalogs ranged from 1,565,609,984 to 1,565,720,576 bytes per volume and used 15,656,652,800 bytes in total. The independent routing probe opened ten full tables in 3.028 s. Across 800 hits and 200 misses in each mode, p95 was 16.109 ms and 8.325 ms for digests, 1.369 ms and 2.851 ms for paths. Cache residency was uncontrolled. The [mixed sibling test](MixedFolders.md) measures the additional case of one million children containing both folders and files.

### Repeating the independent run

Use an isolated display and enough working space for ten catalogs plus transient build files. The temporary folders must support the atomic publication operations. Use one scratch directory or ten parent directories in CC_WORKSPACE_DIRS, separated by the platform path separator. A lower worker count reduces overlapping scratch allocations.

~~~sh
make out/desktop-jobs out/catalog-scale cli
CC_WORKSPACE_ROUNDS=5 CC_WORKSPACE_ROWS=17000000 CC_WORKSPACE_WORKERS=1 \
    xvfb-run -a -s '-screen 0 1600x900x24' python3 tests/desktop_jobs.py out --workspace-only
~~~

The driver checks generated totals and all 45 intersections, last-page names and supplier lists, then opens the saved 25-tab workspace on each restart. After the last process exits, it recomputes the plan and full comparison and requires identical results. Set CC_DESKTOP_TIMEOUT to a number of seconds between 1 and 3600 for instrumentation or slower hosts. This changes the test deadline only.

For deterministic lookup trials, set CC_WORKSPACE_PROBES=1. Each of the two modes uses 1,000 requests over all ten open catalogs, including 200 misses. Every matching row must return the expected full name, length and digest. A private entry must also be absent from the other nine volumes. The trial reports the hit and miss distributions separately.

To reuse ten completed synthetic inputs, set CC_WORKSPACE_ROWS to their row count and CC_WORKSPACE_INPUTS to the ten filenames in volume order, separated by the platform path separator. The driver creates a new temporary project. It does not remove these files. Each input must have been produced by the catalog-scale executable with --volume, its row count and the zero-based volume number.

## Full source replacement

The Linux catalog regression rewrote 1,000 actual files in ten directories on eight successive passes. Each filename had 32 decimal digits. Payloads were distinct and changed on every pass, with length and modification time held constant. Each forced scan produced a new publication under the same source UUID. All eight catalogs measured 110,592 bytes apiece. At every generation the test verified the whole catalog, found the 1,000 new SHA-512 keys exactly once each and checked the absence of all earlier keys. This result excludes archive provenance. Compression varies with the path and metadata distribution.

## Workspace rendering and resource measurements

Five restarts per version used the same ten independent catalogs of 1,700,000 paths each on Linux under Xvfb at 1600 × 900. The two versions ran consecutively in a shared environment with variable load. These measurements cover 17 million paths in total. The inputs occupied 1,565,880,320 bytes. Both runs verified 9,350,000 distinct payloads, all 45 source pairs and equality of the plan and comparison after all restarts.

| Time from process start | Before, median | After, median |
| --- | ---: | ---: |
| Active Files rows ready | 2.741 s | 0.622 s |
| First painted Files page | 3.064 s | 0.924 s |
| All visible groups painted | 3.130 s | 0.968 s |

The updated desktop sets tooltips on newly created widgets before displaying them. It builds Explorer once after loading the saved layout. That build still constructed the complete 100-row page, with existing source labels, keyboard navigation and accessibility controls. The first painted page ranged from 1.581 to 3.085 seconds before and 0.544 to 1.166 seconds after. The test did not control the filesystem cache, compositor or other machine activity.

### Reproduce the resource check

After building the desktop test, CLI and catalog generator, run the following command on Linux. Change the per-catalog row count to match the available storage. Reusing an existing set through `CC_WORKSPACE_INPUTS` skips the generation measurements.

~~~sh
CC_WORKSPACE_METER=1 CC_WORKSPACE_PROBES=1 CC_WORKSPACE_ROWS=1700000 \
CC_WORKSPACE_ROUNDS=3 xvfb-run -a -s '-screen 0 1600x900x24' \
python3 tests/desktop_jobs.py out --workspace-only
~~~

Each generator, lookup probe and desktop process has an independent peak resident set measurement from wait4. Every 25 ms the driver samples allocated bytes for open unlinked regular files and staged catalog outputs in that worker, counting an inode once. The sample is a lower bound. It excludes anonymous memory files, the display server, other processes, closed files and spikes between observations. A worker without readable samples reports unavailable. The measurements do not give a simultaneous machine-wide high-water mark. Persistent bytes are file lengths for the ten catalogs, project including layout, and private configuration and state files. They exclude system libraries, application binaries and original source data.

In a separate three-restart run on the above data, the project occupied 7,132 bytes and its private desktop state 899 bytes. Total persistent size was 1,565,888,351 bytes. The highest desktop peak was 125,384 KiB. Lookup probes peaked at 13,440 KiB. No open scratch allocation was observed during those desktop or lookup samples.

### Ten catalogs of 17 million paths after desktop changes

The next Linux run used ten freshly built independent catalogs, 170,000,000 current paths in total. The GTK workspace in [c74c280](https://github.com/noderblade/CCurate/commit/c74c280bd53bd82414016a47cc28094ad470a253) used bounded typed pages, deferred hidden charts and a single Explorer rebuild. This was the same partial-overlap workload as above. Tests ran under Xvfb at 1600 × 900 with Cairo. Compilation and additional tests shared the host. The five 25-tab restarts retained approval through splitting and rearrangement. The final plan and full comparison matched their initial output exactly.

| Restart | Active folder ready | Folder painted | All visible groups painted | Peak desktop RSS |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 1.755 s | 1.886 s | 1.888 s | 142,028 KiB |
| 2 | 4.747 s | 5.135 s | 5.142 s | 153,012 KiB |
| 3 | 1.768 s | 2.127 s | 2.141 s | 144,960 KiB |
| 4 | 1.181 s | 1.256 s | 1.262 s | 141,328 KiB |
| 5 | 1.732 s | 2.497 s | 2.590 s | 144,612 KiB |
| Median | 1.755 s | 2.127 s | 2.141 s | 144,612 KiB |

Four of five first page paints met the 3 s target. One took over 5 s. The previous five-run median was 3.686 s. Filesystem caches were uncontrolled in both runs. These are observations under varying load, with no inference about cold or warm device latency.

| Independent probes | Median | p95 | p99 |
| --- | ---: | ---: | ---: |
| Digest hit, 800 | 4.370 ms | 16.053 ms | 29.757 ms |
| Digest miss, 200 | 1.966 ms | 8.152 ms | 20.323 ms |
| Path hit, 800 | 0.689 ms | 1.757 ms | 3.760 ms |
| Path miss, 200 | 1.339 ms | 4.041 ms | 19.608 ms |

All ten routing tables opened in 0.978 s. Digest lookups exceeded the 5 ms warm target at p95 under these conditions. Lookup peak RSS was 48,400 KiB. No open scratch allocation was observed during lookup or desktop sampling. The highest generator RSS was 212,064 KiB and the largest sampled scratch allocation for a generator was 2,934,226,944 bytes. The catalogs occupied 15,656,652,800 bytes, about 92.1 bytes per path on these synthetic inputs. The project occupied 7,114 bytes and private desktop state 1,227 bytes. Total persistent size was 15,656,661,141 bytes.

The initial plan and full comparison took 137.35 s. The independent oracle checked 93,500,000 distinct keys including 85,000,000 exclusive keys, 45 source pairs, all multiplicity buckets, bytes and plan coverage. Separate CLI calls reached the final pages in 0.060–0.412 s and the shared locations in 0.011–0.077 s. To reproduce, use the resource check with 17,000,000 rows per catalog and five rounds. This generator creates records directly. It does not read a physical collection or measure copy throughput.

## Linux closeout workload

The January 2027 S1 test starts from ten separately sealed synthetic catalogs.
The generator replaces enumeration only. Source UUIDs differ. Each root has
17,000,000 regular filenames, no child directories, five paths per digest,
17 logical bytes per file and no optional extended metadata. Half of the
3,400,000 groups on each source are common to all ten. The rest are exclusive.
The 45 pair intersections each contained 1,700,000 groups. The independent
oracle found 18,700,000 distinct groups and 170,000,000 paths. The earlier
93,500,000-group workload above used a different distribution.

Run on Linux with Python 3.11 or later, a release build, a fresh working
directory, 10 GiB of free working storage and a scratch filesystem that
supports preallocation. All program invocations after publication use the
same detached catalogs and reopen the saved project.

~~~sh
make -j4 cli out/catalog-scale
repo=$PWD
work=$(mktemp -d ./offline-scale-XXXXXX)
(cd "$work" && python3 "$repo/tests/closeout_scale.py" "$repo/out")
~~~

The measured run generated the ten publications in pairs and reused them
with `--reuse`. Each command had a 4 GiB virtual address ceiling. The scratch
check allows 2 GiB of simultaneous temporary storage, sampled at 50 ms
intervals on unlinked file descriptors. Samples can miss short peaks.
Linux reports maximum resident memory for each child via wait4. The retained
files below are counted separately from temporary storage. These are CLI
measurements on a virtual Linux host. They do not measure physical disk
throughput, interactive frame rate or real-world compression.

| Operation | Elapsed seconds | Peak RSS KiB | Largest sampled temporary allocation in bytes |
|---|---:|---:|---:|
| open | 0.05 | 9,144 | 0 |
| compare | 7.67 | 31,424 | 0 |
| final-input | 3.53 | 14,024 | 0 |
| mark | 3.18 | 31,808 | 0 |
| preview | 5.99 | 72,744 | 45,363,200 |
| place | 6.28 | 72,896 | 45,363,200 |
| move | 0.30 | 71,748 | 22,401,024 |
| final-output | 0.10 | 45,900 | 22,401,024 |
| undo | 0.25 | 71,756 | 22,401,024 |
| final-output | 0.10 | 45,904 | 22,401,024 |
| approve | 10.84 | 168,880 | 22,401,024 |
| reopen | 0.36 | 142,696 | 22,401,024 |
| final-output | 0.46 | 142,656 | 22,401,024 |
| full-scratch | 0.71 | 168,492 | 22,401,024 |
| cancel | 0.12 | 48,284 | 22,401,024 |
| final-output | 0.31 | 142,664 | 22,401,024 |
| preflight | 1.90 | 415,880 | 22,401,024 |
| offline | 5.70 | 415,968 | 22,401,024 |
| migration | 1.26 | 388,540 | 162,971,648 |

Catalog bytes by source in generator order were 593887232, 593883136, 593879040, 593899520, 593874944, 593874944, 593870848, 593895424, 593870848, 593895424.
Total catalog storage was 5,938,831,360 bytes (34.93 bytes per path).
The bound project occupied 95,601,985 bytes and the archive ledger 1,845
bytes for two reused files. The archive contained 34 payload bytes. Project
size can vary with the absolute location of the fixture. The per-user job
cache, test executable, output logs and filesystem allocation overhead are
outside these portable file sizes.

The filter on the tenth catalog reached row 1,000,000. Marking all matches
and previewing gave 17,000,000 logical bytes, 800,000 repeats and 200,000
placements totaling 3,400,000 bytes. After moving and undoing the whole
folder, the last output and the approval survived reopening. Injected
ENOSPC during table growth and SIGINT during another edit each left the
saved file byte-for-byte unchanged. Read-only preflight left the target
empty. Two matching files were then supplied at the first and last positions.
Execution and migration verification both returned incomplete as expected.
Two files were verified and 199,998 were pending. Missing, mismatched and
unexpected counts were zero. There was no copying of 170 million files.

## Linux decision and undo measurements

The opt-in test uses one synthetic offline catalog containing 600,000 distinct
files. Each command reopens the project. Run the following from the repository
root on Linux.

```sh
make cli out/catalog-scale
python3 tests/decision_scale.py out
```

The two local runs used builds made before and after the decision and history
changes in the same development workspace. The driver reports peak resident
memory per child via `wait4` and samples open unnamed files every 50 ms.
The address space limit was 4 GiB per process. Temporary storage can peak
between samples. Other development work ran concurrently. Multiple runs would be needed to
quantify variation.

| Operation | Earlier peak KiB | Updated peak KiB | Earlier sampled temporary bytes | Updated sampled temporary bytes |
| --- | ---: | ---: | ---: | ---: |
| Mark all reviewed | 72,552 | 44,740 | 0 | 33,554,432 |
| Clear the reviews | 44,784 | 44,576 | 0 | 19,202,048 |
| Add all placements | 143,020 | 142,912 | 143,818,752 | 143,818,752 |
| Rename the folder | 140,560 | 140,352 | 83,980,288 | 83,980,288 |
| Undo the rename | 140,444 | 140,468 | 83,980,288 | 83,980,288 |
| Remove all placements | 205,800 | 140,172 | 83,980,288 | 83,980,288 |
| Read status with all placements in undo | 119,108 | 9,380 | 0 | 0 |
| Undo the removal | 184,688 | 140,556 | 83,980,288 | 83,980,288 |
| Redo the removal | 205,940 | 140,168 | 83,980,288 | 83,980,288 |

Both runs used a 55,275,520-byte catalog and a 78,000,383-byte project
after removal. The project size depends on the fixture location. The test
checked the last review flag in both states, the placement count, the last
restored output and the empty plan after redo. The in-process session test
separately verifies that an invalid reference found only in an undo record
blocks opening the project.

## Linux file lists and source switches

On 2 January 2027 the CPU build used GCC with `-O2`, GTK 4.18, Cairo
and Xvfb at 1600 × 1080. The independent ten-volume corpus contains
170,000,000 paths in 15,656,652,800 bytes of CCC2 files. Half of each
volume's keys are shared. The independent check counted 93,500,000
distinct keys, including 85,000,000 exclusive keys, and checked all
45 pairs. This measures prepared catalogs. No physical device or
physical display was involved.

### Query measurements

The previous build (`ea89552`) generated all ten inputs. One first
probe with the updated executable took 0.127 s to open all routing
tables and recorded 3.829 ms digest-hit p95. Three alternating pairs
followed, one previous and one updated run per pair. All used the
same paths. Nothing flushed or pinned the OS cache. Each process issued
800 hits and 200 near misses per route, including row materialization
and verification as described above.

| Metric | Previous runs | Updated runs |
| --- | --- | --- |
| Load ten complete routing tables, ms | 145, 159, 160 | 114, 119, 215 |
| Digest hit p95, ms | 0.381, 0.404, 0.381 | 0.275, 0.310, 0.336 |
| Digest miss p95, ms | 0.061, 0.064, 0.067 | 0.082, 0.074, 0.158 |
| Path hit p95, ms | 0.421, 0.471, 0.359 | 0.797, 0.275, 0.658 |
| Path miss p95, ms | 0.325, 0.357, 0.262 | 0.499, 0.187, 0.378 |

Both builds met the 5 ms warm target in this run. The median digest-hit
p95 improved. Misses and path timings varied, including slower samples.
The earlier 16.053 ms result came from a different run and cache state.
These data cannot establish a controlled cold-cache improvement.
The loader now reads up to 32 adjacent pages per call, checks each page
and publishes only complete routing tables. Each catalog handle reuses
a decompression context. Lazy browsing promotes small digest tables
after repeated use while isolated lookups still read individual pages.

### Workspace and repeat visits

Set `CC_WORKSPACE_SWITCHES=1` in the workspace test to include the nine
first visits and 100 subsequent source switches per restart. The timer
starts immediately before switching the notebook page and ends on the
first paint after the destination rows are ready. The sequence uses
a fixed seed and never selects the previously active tab. Chart tabs
stay deferred until requested. These checks also compare the approved
plan and full comparison before and after the entire restart series.

The following series ran after other local desktop suites released the
test lock. Full plan and overlap computation took 28.40 s. Persistent data
for the measured workspace occupied 15,656,661,154 bytes,
including 7,132 bytes of project and 1,222 bytes of desktop state.
The largest sampled scratch allocation was 997,490,688 bytes in each
process. Peak RSS includes opening a previously deferred Disk Usage
tab after measuring the file switches.

| Restart | Files painted, ms | All visible groups painted, ms | Slowest first visit, ms | Repeat p95, ms | Repeat p99, ms | Peak RSS, KiB |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 357.6 | 359.8 | 87.7 | 20.3 | 85.9 | 1,060,436 |
| 2 | 390.6 | 392.9 | 352.7 | 23.1 | 38.2 | 1,033,892 |
| 3 | 314.3 | 316.2 | 94.0 | 21.6 | 100.9 | 1,034,824 |
| 4 | 351.3 | 353.7 | 441.9 | 20.1 | 92.0 | 1,057,968 |
| 5 | 346.3 | 349.0 | 97.4 | 33.7 | 80.5 | 1,036,312 |

Across 45 first visits the nearest-rank p95 was 222.6 ms. Two exceeded
300 ms. The median visible-group paint took 353.7 ms and every restart
met the 3 s target. In a separate five-restart series during other test
activity, visible groups painted in 316.6–380.0 ms and repeat p95 ranged
from 20.4 to 54.4 ms. Three of 45 first visits exceeded 300 ms, with a
p95 of 316.9 ms. Scheduling and frame delays still affect the tail.
First visits use a new tab's initial request with an uncontrolled OS cache.

To repeat after building the CLI, desktop jobs test and catalog generator,
set `CC_WORKSPACE_INPUTS` to the ten prepared files in volume order,
separated by colons. Omit it to generate new inputs with sufficient scratch.

~~~sh
CC_WORKSPACE_ROWS=17000000 CC_WORKSPACE_ROUNDS=5 CC_WORKSPACE_METER=1 \
CC_WORKSPACE_SWITCHES=1 CC_WORKSPACE_PROBES=1 \
xvfb-run -a -s '-screen 0 1600x1080x24' python3 tests/desktop_jobs.py out --workspace-only
~~~

Files, Find and Virtual output now request 50 rows at a time and keep
at most three batches mounted. The separate 17-million-entry flat folder
test checked the actual button bounds, the last and middle entries,
a quick second drag and return to the marked first file at 100%, 200%
and 400%. This deliberately tests a single unusually wide directory.
Ordinary browsing addresses only the direct children of the open folder.

## Linux workspace with an active scan · 2 January 2027

The [paired test](LinuxValidation.md#repeat-the-additional-linux-checks) used
the optimized Linux build from `f968b99` with the overview row placement
and cancellation feedback updates, GCC 14.2, GTK 4.18.6, Cairo and a
1600 × 900 Xvfb display. Ten offline catalogs of 1,700,000 paths each
occupied 1,565,880,320 bytes. The approved project and layout used
7,112 bytes and desktop state used 1,138 bytes. Planning and full
comparison took 14.63 s. The test checked all 45 pairs, 9,350,000
distinct payloads and 8,500,000 payloads exclusive to a single source.

| Series | Visible groups, ms | Slowest first visit of 9, ms | 1,000 repeat switches to paint, p50 / p95 / p99, ms | Prepare chart, ms | 100 redraws, p50 / p95 / p99, ms | Peak RSS, KiB | Sampled scratch, bytes |
| --- | ---: | ---: | --- | ---: | --- | ---: | ---: |
| Idle | 2,223.8 | 492.1 | 37.5 / 80.2 / 350.4 | 3,057.0 | 16.8 / 25.8 / 43.4 | 221,224 | 72,474,624 |
| Scanning a separate synthetic source | 1,396.5 | 795.0 | 41.9 / 113.4 / 200.0 | 2,135.1 | 21.2 / 48.6 / 92.9 | 233,268 | 72,478,720 |

The scan acknowledged Stop in 26.0 ms, painted in 52.0 ms and drained in
944.2 ms. During the scan repeat p95 exceeded the 100 ms target by 13.4 ms.
Three first visits at idle and seven during the scan exceeded 300 ms.
Repeat counts exclude first visits. A first visit does not imply a cold OS
cache. Display, filesystem and CPU scheduling varied on this shared host.

Before starting the desktop, the independent ten-catalog probes returned
the following timings. Each query type included 20% misses.

| Probe | Samples | p50, ms | p95, ms | p99, ms |
| --- | ---: | ---: | ---: | ---: |
| Full digest hit | 4,000 | 6.270 | 28.652 | 71.129 |
| Full digest miss | 1,000 | 4.260 | 15.607 | 32.739 |
| Path hit | 4,000 | 0.276 | 2.285 | 5.037 |
| Path miss | 1,000 | 0.191 | 2.216 | 4.643 |

Concurrent desktop work during these probes and uncontrolled cache state
preclude a cold or warm classification. Full digest hit p95 exceeded even
the 25 ms cold target. These measurements do not establish throughput on
physical media or at 170 million paths.
