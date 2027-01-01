# Evidence for the storage decision

**What was measured.** Two synthetic worksheets isolate random byte-range I/O and name compression. A third worksheet accounts for storage. None implements the application, reads a user's disk or proves the complete catalog SLA. These are historical design experiments. [Catalog measurements](../CatalogMeasurements.md) reports results from the C engine and [Scale](../Scale.md) defines the benchmark protocol. All sizes use binary MiB and GiB unless labeled otherwise.

## 1 · What 17 million files could cost

One modeled source has 17,000,000 verified nonempty paths, 170,000 directories, 32-byte names and ordinary profiles. All ordinary lengths, timestamps, profile references and row ordinals fit. No extended attributes, embedded media metadata, exceptional errors or overflow entries are charged in this fixture. Use raw cold fields. Charge one MiB for manifests, small shared profiles, control tables, alignment allowance and ordinary catalog-level data. A real collection can exceed that allowance.

| Section, all distinct | Formula | Bytes per path | MiB |
|---|---|---:|---:|
| Digest and locator pages | 4,096 × ceil(U / 56) | 73.143 | 1,185.83 |
| Page routing | Guarded 8 bytes per digest page | 0.144 | 2.33 |
| File rows | 4,096 × ceil(N / 202) | 20.277 | 328.75 |
| Extra times and verification | Guarded 28 × N | 28.083 | 455.30 |
| Raw names and restarts | 33 × N + 16 × ceil(N / 128) | 33.125 | 537.04 |
| Frame lookup and integrity | Guarded 48 × ceil(N / 128) | 0.377 | 6.11 |
| Large-folder search allowance | Guarded 12 × floor(N / 128) | 0.094 | 1.53 |
| Directories, ranges and search | Guarded 128 × D | 1.285 | 20.83 |
| Fixed allowance | 1,048,576 | 0.062 | 1.00 |
| **Complete model for this fixture** | **2,662,026,000 bytes** | **156.590** | **2,538.71** |

N counts paths, D counts directories and U counts distinct groups on that source. Each guarded section rounds up to full 16,384-byte blocks with 48 bytes of checks and header per block. The 128-byte average directory budget covers 33 name bytes, 32 time bytes, 4 parent bytes, 16 range bytes, 4 profile and flag bytes, 12 search bytes, 8 reverse lookup bytes, 16 byte-total bytes and 3 spare. Additional columns or unusually long components are charged at actual size.

For every group of two or more, add a guarded row-ID array at four bytes per occurrence. Only groups of three or more need another guarded descriptor array at eight bytes per such group. Singletons point back directly. A paired group can identify both rows from a pair offset. The model uses a common 32-bit local form and promotes exceptions.

| Local distribution, same 17M paths | Distinct groups | Raw B/path | Raw GiB | Mixed-name GiB |
|---|---:|---:|---:|---:|
| Every path different | 17,000,000 | 156.59 | 2.479 | 2.213 |
| 8.5M singletons and 4.25M pairs | 12,750,000 | 140.27 | 2.221 | 1.955 |
| Every content appears twice | 8,500,000 | 123.96 | 1.963 | 1.696 |
| 1,000 groups of 17,000 paths each | 1,000 | 87.32 | 1.383 | 1.116 |

The 160 B/path proposal has only 3.41 B/path of raw headroom. It is a test target, never a hard cap on facts. A 100-byte extra attribute per file adds about 1.58 GiB before overhead or compression. Ten all-distinct catalogs total 24.79 GiB raw or 22.13 GiB under the mixed-name assumption. Cross-source duplicates do not shrink independent catalogs. The comparison index, workspace, project, durable approvals and destination record have separate costs.

**Scale outside the source file.** A complete approved result with 170M unique items would spend 10.13 GiB on a second set of independent full digests alone if materialized. An archive that must work without the project eventually needs its own verified identities and names. Intern origins, names and metadata. Share facts inside each file and avoid eagerly materializing unselected items. Forecast project and archive growth before approval. Do not silently omit provenance.

**Scratch example.** Rewriting the 2.479 GiB raw example needs about 4.96 GiB for old and replacement together. A single intermediate digest sort stream with 64 digest bytes, 4 row bytes and 4 size bytes per distinct path adds about 1.14 GiB. Additional merge passes, staging names, changed blocks, waiting readers and verification can increase this cost. Measure actual transient peaks. Report available space in the working location separately from capacity for the physical result.

## 2 · Random byte-range reads

Linux 6.18.64 x86-64 guest, Xeon Platinum 8573C reported by the host, nine available logical CPUs, about 9.73 GiB RAM, 4 KiB pages, virtual block storage, Python 3.12.16 and NumPy 2.3.5. The storage hardware and lower-level caches are unknown. This is a different machine from the proposed eight-core, 32 GiB reference laptop.

The worksheet generated 17M sorted unsigned 64-bit prefixes using NumPy default_rng with seed 20261231. All sampled stored prefixes were distinct. The payload contained random words. The 100,000 requests used uniformly selected rows, replacing every fifth query with an independent key to model misses. No actual file content was hashed. The three arrays were 1,224,000,000 bytes packed, 1,243,430,912 bytes aligned and 1,224,000,000 bytes split, excluding routing.

| Candidate | Precomputed read request | Calls/query | 4 KiB page touches/query | Bytes requested/query |
|---|---|---:|---:|---:|
| Packed | Read the entire 20-bit prefix bucket at 72 bytes per row | 1.00 | 1.298 | 1,226 |
| Aligned | Read the page selected by its 8-byte first-key fence | 1.00 | 1.000 | 4,096 |
| Split | Read an 8-byte head column bucket, then 64 bytes at a known matching row for hits | 1.80 | 1.831 | 187 |

Page touches are computed from range boundaries. They are not counts of physical device reads. A checksum, exception, equal prefix across a boundary or actual alias list can require additional work. The aligned arrangement costs 18.53 MiB extra for the table or roughly 16.9 MiB extra after the different routing allowances, before like-for-like checks on a packed alternative. It reads more requested bytes per call but crosses fewer page boundaries.

### Observed request times in microseconds

Use three runs per condition and rotate layout order. Each warm run read the full file first and executed 100,000 queries. Each eviction run requested POSIX_FADV_DONTNEED and POSIX_FADV_RANDOM and used the first 5,000 queries. A mincore check reported all pages resident before the warm runs and zero resident before each eviction run. Pages could be cached again within a run. Lower-layer caches were uncontrolled.

| State | Layout | p50 | p95 | p99 | p95 hit | p95 miss | Range of three p95 values |
|---|---|---:|---:|---:|---:|---:|---:|
| Warm | Packed | 0.922 | 1.215 | 1.488 | 1.217 | 1.209 | 1.212–1.221 |
| Warm | Aligned | 1.038 | 1.248 | 1.518 | 1.247 | 1.252 | 1.240–1.270 |
| Warm | Split | 1.360 | 1.710 | 2.032 | 1.739 | 0.938 | 1.682–1.961 |
| After eviction | Packed | 137.98 | 224.42 | 405.00 | 222.10 | 229.49 | 212.66–261.23 |
| After eviction | Aligned | 132.74 | 213.38 | 433.01 | 213.30 | 233.32 | 212.14–231.23 |
| After eviction | Split | 274.91 | 429.18 | 656.08 | 443.37 | 221.86 | 390.11–432.13 |

Values are medians of the three run-level percentiles. The timed interval includes the Python loop, positional read calls and touching a returned byte. Routing, searching, checking identities and digests, validating data, expanding aliases, building paths and drawing are outside it. Ten-catalog response time cannot be inferred by multiplying one number by ten.

**Interpretation.** The packed and aligned p95 ranges after eviction overlap. Packed was slightly quicker warm and had a lower median p99 after eviction. This experiment establishes a more predictable read shape for aligned routing. It does not establish a reliable latency win over packed data. Splitting the key was substantially more expensive for hits here. The narrower negative probes may still favor misses with a resident head column.

### Sensitivity to prefix width

| Prefix bits | Resident table, approx. | Mean rows read | Mean touched pages | p95 pages |
|---|---:|---:|---:|---:|
| 16 | 256 KiB | 260.27 | 5.57 | 6 |
| 18 | 1 MiB | 65.67 | 2.15 | 3 |
| 20 | 4 MiB | 17.02 | 1.30 | 2 |
| 22 | 16 MiB | 4.86 | 1.08 | 2 |

This sweep models packed 72-byte rows with the same keys. A prefix table is a viable alternative. The sparse aligned table uses roughly 2.32 MiB at 17M groups and scales with the actual group count.

## 3 · Independent compression of names

Each of four synthetic sets contained 1,048,576 records with one length byte and a 32-byte payload. Sort within batches of 128. Use Zstandard 1.5.7 at level 3 through Python zstandard 0.25.0, no trained dictionary. Verify each frame round-trip. Keep raw payload when compression grows it. Measure 10,000 random in-memory frame decodes per case using a reusable decoder. Exclude storage I/O, full lookup, descriptor checks, restart offsets and semantic validation from these timings.

| Payload | 128 rows, B/name | 512 rows, B/name | 2,048 rows, B/name | p95 decode in µs for 128 / 512 / 2,048 |
|---|---:|---:|---:|---:|
| Sequential camera pattern | 1.31 | 0.73 | 0.66 | 4.31 / 7.80 / 40.62 |
| Four prefixes and suffixes with 20 random middle characters | 16.18 | 15.60 | 15.53 | 6.33 / 21.83 / 130.97 |
| Random lowercase hexadecimal | 17.53 | 16.94 | 16.92 | 6.88 / 13.55 / 75.20 |
| Random binary control | 33.00 | 33.00 | 33.00 | 0.89 / 1.85 / 4.78 |

The binary control is a codec stress input and includes bytes invalid as filenames. The control timings decode the generated Zstandard frames even though the proposed writer would keep their raw data. The camera pattern is intentionally optimistic. The mixed sample has synthetic regularity. Neither predicts a user's corpus.

**Decision.** Start with 128 rows. At the mixed ratio, increasing to 2,048 saves about 0.64 payload bytes per name while p95 frame decode rises from 6.33 to 130.97 µs in this test. Count directory entries, restart overhead and actual frame sizes in the production comparison. Benchmark raw, compressed and per-block adaptive modes with variable names and large attributes.

## 4 · Limits of the original evidence

The [historical run](../Scale.md#historical-baseline) reported 11.243 GiB for 17M paths with 1,000 distinct digests. The same group count alone does not establish identical metadata or indexes. Do not quote a speedup or compression factor against it. Repeat that distribution, the all-distinct case, partial overlap and real files through each candidate. Require byte-for-byte recovery of recorded facts. See [Acceptance](Acceptance.md) for required behavior and non-blocking targets.
