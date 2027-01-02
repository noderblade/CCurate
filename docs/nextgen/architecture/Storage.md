# Portable catalogs and exact comparisons

**Approved direction.** The aligned 4 KiB digest page is the selected baseline. Exact record widths remain subject to testing. [The exact comparison contract](Exactness.md) takes precedence for invalidation and authority. Optimize a sealed, read-mostly source catalog for path browsing and full-digest lookup at the same time. Build a sorted file once, then publish small current-state corrections inside it. The numbers below are candidate widths for a prototype. [Measurements](Measurements.md) separates costs from observed data.

**Implementation map.** The [wire format](../../../engine/catalog/FORMAT.md) describes what readers open today. The current [builder](../../../engine/catalog/build.c) groups up to 128 consecutive rows per independent frame. The digest index stores up to 56 records per 4 KiB page. A changed publication uses a verified sibling file. Incremental refresh can reuse identical compressed frame runs, retain an unchanged folder publication or clone an identical body for a new scan timestamp. [Refresh and resume](../Refresh.md) describes the guards. The narrower encodings, range vectors, mutable overlay and threshold policy below are design proposals. Compare estimates with the [measured implementation](../CatalogMeasurements.md).

Changes to directory metadata and empty entries can preserve the entire digest index. After verifying the old catalog the builder checks that every verified nonempty file kept its row number and that no occurrence was removed, added or rehashed. It copies the digest, fence and posting page contents with fresh page checksums. The new hierarchy supplies the root count, frame descriptors and child references. If a single indexed file shifts, the writer switches to the normal merge. Both paths verify the complete result before publication.

## Invariants before encoding

- Assign one application UUID per root and suggest that UUID as the catalog filename. In a source file it is implicit in every row. Project and archive registries store a UUID once, with short local indexes in records. A short index never leaves its owning registry. Duplicated UUIDs require reconciliation of publication tokens before use.
- Keep absolute paths and mount candidates separate from the exact sequence of relative name components. A durable occurrence reference contains a source UUID and lossless relative path. A decision about bytes also pins length and full SHA-512. Renames, drive letters, device IDs and row numbers cannot silently transfer a decision. A short fingerprint only narrows lookup. Use immutable, randomly generated publication tokens plus a monotonic commit sequence within the file. Two independently edited copies of the same UUID must never be merged by comparing sequence numbers alone.
- Store no filesystem type, pool, hardware serial, kernel device or inode identity. Preserve actual file metadata and its provenance separately. Preserve POSIX bytes, Windows UTF-16 code units, encoding tags, resolution, absent versus unreadable fields and raw values. Derived search keys may normalize display text. Equality of original names uses the original components.
- Group stable, verified, nonempty regular streams by full SHA-512 and logical byte length. Quarantine a digest with inconsistent lengths. A partial read, stale fact or error cannot supply an affirmative match. Record verified empty files with their own paths and an implicit standard empty digest. Empty directories, links and special entries have independent records. Never follow a link to create content membership.
- Keep all size arithmetic checked. Totals include a reported unknown component. Large counts or sizes switch encoding or stop publication with an explicit error. No saturation or wrapping. Keep the 64-byte digest uncompressed in each distinct content record.

## One file, two orderings

| Section | Physical proposal | Why |
|---|---|---|
| Superblocks and manifest | Two independent checked root slots, format major/minor, feature bits, file role, UUID, publication token, commit sequence, committed length and section descriptors | Validate bounds and select an intact publication. An unknown required feature fails closed. |
| Directories | Parent ID, raw component, metadata, contiguous ranges for direct subdirectories and file children, reverse ranges and byte aggregates | Names share parent paths. Opening a directory does not walk the tree. Empty directories survive. |
| Directory search | Sorted 64-bit fingerprint of the length-delimited raw parent path plus 32-bit directory ordinal. Use OpenSSL SHA-256 for routing. | Verify the entire candidate path by following its parents. Search every equal fingerprint. Optional in-memory acceleration costs about 2 MiB for 170k directories. |
| Files | Fixed 20-byte rows ordered by parent, then raw name within each parent | Open a range and paginate. Recover parent by predecessor search over nonempty directory ranges. |
| Name pool | One independent raw or Zstandard frame for each 128 rows, including a partial final frame | Row number selects a frame without a 4-byte pointer on every file. Restarts every 16 names bound decoding inside it. |
| Content | Pages of sorted 64-byte digests plus lengths and reverse references | The same ordered data supports individual lookups and a sequential multi-catalog merge. |
| Occurrences | Inline locator for one, direct pair for two, descriptor plus contiguous row IDs for many | Return counts and any page of locations without expanding a large duplicate group. |
| Other facts | Ordinary secondary timestamps, verification time, interned field profiles and sparse, typed extension records | Keep lists independent of large ACLs, metadata blobs, error descriptions and overflow fields. |

Use a documented little-endian wire format with canonical digest bytes in lexical order. Decode fixed fields explicitly. Never map a C struct, bit field, native timestamp or pointer onto untrusted bytes. Section offsets, lengths, logical ordinals and counts are 64-bit. Local references use narrow fields with reserved tags and a checked overflow route. Before hitting a local limit, split into ordered shards within the same file. A wide form also handles one huge directory, group or attribute. Test each boundary with forced small limits.

### File rows and names

| Bytes | Field | Exceptional case |
|---|---|---|
| 4 | Group ordinal within a catalog segment | Reserved value plus state for empty, pending or non-content entries. Wide group reference in the extension section. |
| 4 | Logical length | The largest code escapes to unsigned 64-bit length, including every file of 4 GiB or more. |
| 8 | Modification time in nanoseconds within range | Signed value plus validity and precision profile. An escape preserves unrepresentable source values. |
| 2 | Shared metadata profile | Common owner, permissions, time precision, validity and type flags. Overflow entries use a side table. |
| 2 | Entry kind, evidence and extension flags | Sparse extension directory keyed by row and field for all additional facts. |

A 4 KiB file-row page holds 202 rows and 56 bytes of checks and header. Another 28 bytes per ordinary row budgets three further times and a last-verification delta from a recorded base with exceptions. Record precision and clock meaning explicitly. Store cold fields in independently readable blocks. Keep logical length in the row and content table to avoid one random digest read per listed file or a random path read per merged group. A benchmark must justify retaining both copies. Verify their equality on seal and audit.

A name frame holds length-prefixed raw names and eight 16-bit restart offsets into decompressed data. An escape refers to a checked, length-delimited exceptional name if the inline limit would be exceeded. A 48-byte descriptor budgets an 8-byte start, two 4-byte size/codec fields and a 32-byte integrity digest. Pack frames consecutively. Cap decoded size, decode window and expansion before allocation. Compress only when the stored frame shrinks. Keep frames self-contained, with no global dictionary required. Restart offsets reduce parsing after decompression. They do not enable partial Zstandard decompression.

For large folders, store an ordered prefix and row locator at each internal frame boundary. Resolve equal prefixes by comparing complete names, including the preceding boundary. For a million siblings with identical prefixes, binary-search the full boundary names or materialize an optional complete boundary-name cache. Benchmark both paths. For point lookup, the raw sort order is authoritative. User-facing natural, time and size orders use separate revision-bound permutations.

### Content pages

A 4 KiB page contains a 64-byte header including a checked page identity, entry count and SHA-256 integrity field, then 56 full digests, 56 size codes and 56 tagged row locators. The proposed structure groups like fields within the page. A binary search touches adjacent digests. The measured read envelope also applies to 56 interleaved records, since both layouts read exactly the same page. Their CPU costs still need comparison.

A separate contiguous routing table holds the first eight digest bytes from every page. At 17M groups it is 303,572 entries, about 2.32 MiB before block checks. Load it independently of the 1.24 GB content area. A probe usually selects one page. If the query prefix equals a page boundary, inspect the previous page and the interval of tied page starts using full boundary keys. Use logarithmic full-key boundary search on long runs. Validate the final digest and length even when the prefix is unique. Handle the first and last pages and the empty catalog separately. Include deliberately tied prefixes and absent keys in tests.

For the common range, a two-bit tag selects a single row, an index into an array of paired row IDs, a longer list descriptor or a wide escape. The remaining 30 bits are local. A pair needs eight bytes total. A long list uses an 8-byte first/count descriptor plus four bytes per row, extended when necessary. Enumerate in stable path order. The first page of a group with millions of aliases requires only its own slice. Offset calculations are checked before I/O.

### Read paths and write costs

| User action | Data touched after opening the relevant directories | Extra costs to measure |
|---|---|---|
| Go to a full path | Verify parent fingerprint and components, locate name frame, decode the matching exact name, read hot row | Deep parent chains, shared-prefix folders, missing parents, overflow and cold cache |
| Jump to row 16,999,999 | Range descriptor, arithmetic row page and corresponding name block | User-selected sort needs the relevant order page. Revalidate the anchor on refresh. |
| Check a digest | Resident routing table and usually one aligned content page per catalog examined | Boundary ties, change index, overflow, read checks and absent probes. A match count and a page of complete locations cost more. |
| Show a file with all locations | Read the row, identify the global group, expand selected source locators, batch rows by page, join names and parents | No per-row scans of the other nine catalogs. A digest search is the fallback during rebuild. |
| Scroll a folder | Sequential row and name blocks, then batch visible group and membership requests | Coalesce repeated keys, bound look-ahead, request cold metadata only for needed fields. |
| Search all aliases, filter or sort | Stream names or relevant columns. Build discardable sorted runs or bitmaps for repeated work. | No claim of constant-time substring search. Return validated partial results and distinct completion status. |

Use a bounded, shared page cache with foreground reservations. Prefer [positional reads](https://man7.org/linux/man-pages/man2/pread.2.html) on Linux and macOS and explicit-offset ReadFile on Windows. Treat short reads, interrupted reads and disconnects as recoverable failures or damage. Benchmark read-only mapping for disposable local indexes separately. Truncation can raise [SIGBUS](https://man7.org/linux/man-pages/man2/mmap.2.html) and Windows documents [in-page errors](https://learn.microsoft.com/en-us/windows/win32/memory/reading-and-writing-from-a-file-view). A catalog on a removable device must be able to disappear without taking down the application.

## Ten catalogs without another set of hashes

Perform a k-way merge over the ordered current group streams. With ten disjoint sources at 17M distinct groups each, the digest pages alone supply about 11.58 GiB of sequential input. Fetch count tables in bulk when needed. Use a heap bounded by the source count and stream outputs. Never load the full path table just to compare content.

**Membership by rank.** For each block of 256 global groups, give each participating catalog a 256-bit presence vector and a 32-bit count of its preceding groups in the partition. Each source contributes at most one group per digest. Its local group ordinal equals the partition's local starting ordinal plus this count plus the number of its set bits before the requested bit. In reverse, find the last checkpoint at or below the local ordinal, skip empty blocks correctly and select the corresponding set bit. This is how an ordinary Files row can show overlap immediately. Bit counting has a portable C fallback.

| Global group, in hash order | A | B | C | Interpretation |
|---|---|---|---|---|
| 0 | 1 | 0 | 0 | A local group 0 |
| 1 | 1 | 1 | 0 | A local group 1 and B local group 0 |
| 2 | 0 | 1 | 1 | B local group 1 and C local group 0 |
| 3 | 1 | 0 | 1 | A local group 2 and C local group 1 |

Ten sources cost 360 bytes per 256 groups. At 170M disjoint groups the unpartitioned payload is 239,062,680 bytes, about 228 MiB. A simple 16-bit mask with ten rank counters would cost about 350 MiB. Neither estimate includes headers, partition tails, sorting, lengths, integrity checks or view caches. Ten sources are a workload, never a hard cap. Use wider counts as needed and sparse vectors for large, sparse source sets.

- **Updates.** Partition by the first 12 digest bits as a candidate, giving 4,096 ranges. Maintain per-range global and per-source base ordinals, calculated from current counts. The ordinal is in the merged logical order within a generation. Resolve base versus change rows through ordered edits and rank adjustments. Recompute affected ranges and their contributions before reuse. Rebuild all if dependency proof is missing. Bind the index to the ordered UUIDs, publication tokens and analysis definition. A stale index is never authoritative. If input streams disagree on a digest length, withhold the affected partition from publication and report the anomaly. Do not filter just one side of the rank mapping.
- **Counts.** Presence does not encode paths. A×2, B×1, C×1 and A×1, B×1, C×2 have identical presence and four paths. Compare A+B must return three versus two. Use local list counts and, if justified, a cached sparse multiplicity table. For path filters start from the matching occurrences. Report project coverage beside filtered counts without mixing denominators.
- **Aggregates.** During merge accumulate group count, logical bytes and path totals by exact source combination. Ten sources have at most 1,023 nonempty combinations. For subsets intersect each combination with the selected sources, skip empty intersections and regroup. Keep per-source multiplicity contributions for path totals. For distributions by exact path count use the actual per-group counts. A group on A, B and C contributes once to each of three pairwise edges and once to the global union. Graph weights must never be added to compute total distinct bytes.
- **Cost choices.** Retrieve length from a contributing catalog for drill-down, or add a disposable 4-byte length column plus escapes for repeated whole-project sorting. That column alone can cost about 649 MiB at 170M groups. A dense selection bitmap for 170M rows costs about 20.3 MiB. Share immutable results, spill large sorts and build only requested accelerators. Charge them separately in Statistics. Keep actual approval data outside disposable caches.

## Mutation and sealing design

1. **Build.** Enumerate confirmed roots with exclusions applied before descent. Use bounded sort runs for parent/name order and digest order. Assign row IDs, emit ordered groups and locator lists, then merge the row-to-group mapping by row to assemble pages sequentially. Resolve errors and incomplete directories explicitly. Temporary runs live in a user-selected writable work area outside every source.
2. **Publish.** Use a single writer per logical file. Commit changed path rows, removed keys, directory and group adjustments, coverage and aggregates under one new checked root. Append only complete batches to the same file. Data reaches durable storage before its new root is published. An update hides superseded facts immediately. A crash during a batch must force revalidation of uncertain work. Readers pin a consistent generation and discard late results.
3. **Bound work.** Start by testing consolidation when encoded changes reach 1% of the base or 64 MiB, whichever occurs first, and when lookup budgets are missed. Batch large refreshes directly into a replacement. A clean seal reconstructs only live state in a verified sibling and replaces the old file durably. Limit simultaneous pinned generations. Show additional space and time before starting. Never require free space on the source itself.
4. **Purge.** Exclusion immediately prevents affected use. Report completion only after a compact replacement, invalidation of caches and retirement of owned scratch and old readers. Retain the rule. A crash or insufficient space leaves a visible pending operation. Reopen for recovery before claiming a clean export. Other disconnected project copies recheck when opened. An executed archive remains independent.

This policy keeps one logical source state. An active update or interrupted seal can leave superseded physical bytes until consolidation. A clean seal writes fresh root slots that reference only the new state. The clean file has no history. This distinction is covered by the accepted clean-close decision. If even temporary remnants inside a live database are unacceptable, price a full sibling rebuild per published batch and show the write amplification. Neither policy promises secure erasure on underlying storage. See [Recovery](Recovery.md).

## Alternatives and rejection criteria

| Candidate | Why test it | Why it is not the first choice |
|---|---|---|
| Packed sorted rows with a prefix table | Smaller content payload, good warm probes, simpler packed merge. [Git pack indexes](https://git-scm.com/docs/pack-format) illustrate sorted names and fan-out. | More page crossings on this trace. Keep as the first A/B alternative if the full workload favors it. |
| Sorted prefix column and suffix column | Cheap negative probes and disjoint comparisons | Adds a dependent read to successful probes. Test with 95% misses and a resident head column before dismissing. |
| LMDB in C | Mature indexed transactions and a useful baseline for the mutable project and target | Benchmark compact copies with identical fields, indexes and full keys. [Upstream](https://raw.githubusercontent.com/LMDB/lmdb/mdb.master/libraries/liblmdb/lmdb.h) documents lock files and remote-filesystem constraints. A local LMDB can still index a network source. No size or speed win is claimed without measurement. |
| Hash table or minimal perfect hash | Could improve selected point lookups | Needs full verification on misses and another order for comparison. Add only if measured latency justifies its build, storage and update costs. |
| Entire catalog compressed as one stream | Simple to ship | Distant rows would depend on unrelated decoding. Independent [Zstandard frames](https://www.rfc-editor.org/rfc/rfc8878.html) keep the work bounded. |

Keep a written format specification, golden byte fixtures, a read-only verifier and rejection of unknown input before publishing v1. Earlier CCurate formats are outside scope. The dedicated format loses its justification if a simpler tested solution meets the same random-access, portability, recovery and size goals at lower maintenance cost.
