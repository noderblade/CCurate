# Exact comparisons over years of changes

[Architecture](README.md) · [Storage layout](Storage.md) · [C interfaces](Code.md)

**Current implementation.** [Direct lookup](../../../engine/catalog/read.c) and the [ordered merge](../../../engine/compare/merge.c) are authoritative. The aggregate cache retains up to eight recent scopes, including at most two wide comparisons. The [set implementation](../../../engine/compare/sets.c) stores observed combinations and can use temporary files. The rank vectors and range update algorithm below specify an optional accelerator. Approvals never rely on vector positions. See [measured workloads](../CatalogMeasurements.md) for evidence from the C engine.

**The catalogs answer the question. The vectors accelerate a previously computed answer.** Deleting all comparison caches must leave every catalog, project decision, approval and physical archive usable. A valid cache can accelerate a count or suggest candidates. It has no authority to suppress a planned copy, authorize a donor, remove a file, or declare an archive complete.

## The reference answer comes first

Each verified nonempty regular file contributes an occurrence identified by the source UUID and exact relative path components. The established content key is the entire 64-byte SHA-512 digest plus logical byte length. Different lengths for the same digest are an integrity error. The first 12 bits only choose a work range. The eight-byte page fences only route an index lookup. Neither decides equality.

Within a source, coalesce equal keys into a group with an exact list of all current matching occurrences. Keep their names, metadata and eligibility separate. For a lookup by key, the reference route checks each required current catalog directly, including committed corrections. For a whole comparison, it merges all ordered streams and processes **every** key. Both routes work without any bitmap. The full merge is a streaming operation, with bounded memory. Always keep these routes available.

An exact result means exact for the stated catalog evidence under the approved full-hash-and-length rule. Offline software has no way to detect a later edit on a disconnected drive. It must state what was observed and when. A cryptographic digest cannot provide a mathematical guarantee of byte identity for every conceivable input. Require a live stable read, compare full evidence, independently reread the physical result and stop on inconsistencies. Never delete a source.

## A worked example with holes

Use symbolic labels 10, 20, 25 and 30 for four distinct complete keys in increasing order **within one prefix**. They are labels, never shortened production identifiers. Positions start at zero.

| Source | Current occurrence | Key | Length |
|---|---|---:|---:|
| A | photos/red.raw | 10 | 4 MiB |
| A | docs/map.pdf | 30 | 7 MiB |
| A | old/map-copy.pdf | 30 | 7 MiB |
| B | notes/field.txt | 20 | 2 MiB |
| B | backup/guide.pdf | 30 | 7 MiB |

A has the ordered groups [10, 30]. B has [20, 30]. **Local row zero on A has nothing to do with local row zero on B.** Merge by the full keys to obtain [10, 20, 30]. Emit one position per distinct key. The union is shown here for clarity. It can be recovered from any contributing source and does not have to be stored as another full hash array.

| Global position in this range | 0 | 1 | 2 |
|---|---:|---:|---:|
| Content key | 10 | 20 | 30 |
| A presence | 1 | 0 | 1 |
| A path count | 1 | 0 | 2 |
| B presence | 0 | 1 | 1 |
| B path count | 0 | 1 | 1 |

A has a hole in the middle. B has one at the beginning. A AND B is 001, so only 30 is shared. Three paths across two sources point to it. Its contribution to shared space is 7 MiB, its logical paths account for 21 MiB. The project has five paths, three distinct nonempty contents, 27 MiB logical and 13 MiB distinct.

**Recovering the full key.** At position 2 on A, the bit is set and exactly one set bit precedes it. Read local group 1, which holds 30. On B, one set bit precedes position 2 too. On A at position 1 the bit is clear. There is no local row to fetch. Never evaluate a rank as a reference without checking that bit first.

- `rank_before(s, i)` counts set bits in source s strictly before i within the range. If the bit at i is set, this is its zero-based local group ordinal.
- `select(s, j)` finds the position of the zero-based j-th set bit. If j is out of bounds, return an error. When followed by rank, it must recover j.
- Why this works follows from sorted insertion. Visiting every distinct key once, in increasing order, visits the keys of any single source in exactly that source's own order. The number of previous visits is its local ordinal. Gaps contribute zero. A missing catalog, an invalid vector or an incomplete observation cannot establish an absence.
- For a source with bits 01010010, the valid positions are 1, 3 and 6. Their local ordinals are 0, 1 and 2. A source may have no keys at all in a particular range. The block stores its logical length. Last-block padding is never searchable.

Two vectors with the same pattern in unrelated ranges, projects or publications convey no equality. Even for matching inputs, a presence bit alone cannot answer path counts. A×2, B×1, C×1 compared with A×1, B×1, C×2 give the same four paths and identical presence across A+B+C. Selecting A+B gives three paths in the first case and two in the second. Resolve multiplicities from the current per-source group lists and intersect path-level filters with **occurrences**.

## A changed file moves positions on unchanged disks

Suppose A's red.raw is overwritten and becomes 25, still 4 MiB. Its old key 10 had no other occurrence. Nothing changes on B.

| State | Ordered keys | A | B | Key at position 1 |
|---|---|---|---|---|
| Before | 10, 20, 30 | 101 | 011 | 20 |
| After stable read | 20, 25, 30 | 011 | 101 | 25 |

The number of global groups, local groups and files is unchanged. The old B vector would now assign B's first local group to 25 instead of 20. Both totals could still look reasonable. An update that only rewrites A would give 011 AND 011 and falsely claim two matches. In the correct result the intersection is still 001. **Every source in an affected range participates in the new merge.**

Other changes exercise different dependencies.

| Change | Membership | Additional work |
|---|---|---|
| One of A's two 30 paths disappears in a confirmed complete listing | Both membership vectors can remain identical | Update path counts, origin list, retained names, approvals and available donors. |
| A's two different files swap contents | Key set and even multiplicity may be unchanged | Rebind both paths, invalidate previews and review affected choices. Never carry the old donor by row number. |
| A changes from a key in range 123 to another in range 9af | Recompute both ranges across all sources | Refresh counts and the prefix directory. A global scrolling offset can shift even in an unaffected range. |
| Last occurrence of a key disappears everywhere | Remove the key and its column when rebuilding the range | No permanent empty slot. An outstanding approval can remain unresolved. It never silently points to a new column. |
| Only the mount point changes | No change to indexed membership | Recheck connection evidence and availability separately. |
| Source drive offline, current catalog present | Its indexed membership remains available | Availability changes. No current live verification may be claimed. |
| Catalog missing, damaged or mid-recovery | No complete answer for that scope | Show missing evidence and partial bounds. Do not insert a row of zeros or claim exclusivity. |
| Read unstable, directory not fully listed or permission denied | Missing evidence cannot prove absence | Withdraw suspect positive claims. Do not infer mass deletion. Show incomplete coverage and a retry path. |

A zero means no qualifying **verified** occurrence in the indexed stream. Negative statements about the actual scope additionally require coverage evidence. A selected subset can suppress every contributor to a column. Ignore that column for the projection without renumbering the project cache.

## Safe refresh policy

**Start simple.** Implement and qualify direct lookups and an exact full streaming merge first. The accelerators remain disposable. Use full invalidation whenever the changed key ranges cannot be proved. Introduce reuse only after differential tests establish it. Missing a speed target has no bearing on the truth of an answer.

1. **Acquire.** Read a consistent catalog publication for each required source. Record its UUID, unique publication token, full stream definition and coverage. Pin the ordered set of catalog identities. Distinguish two divergent copies of the same UUID even if they have the same sequence number.
2. **Publish current facts.** Once the change is confirmed, replace the current path observation. If an old value is already suspect, withdraw its positive status immediately and mark the path unresolved until a stable read is available. Transition coverage, key membership, occurrences and metadata under one catalog commit. A failed commit leaves an explicit recovery obligation. Previously cached answers cannot quietly become current again.
3. **Invalidate.** Key or eligibility changes invalidate every dependent comparison. When old and new keys are known, mark both of their ranges dirty. A change to one path can require updating another group. A lost change record, uncertain state, reordered source set or missing catalog requires full dependency revalidation. Counters, equal totals or equal first and last keys do not prove an unchanged stream.
4. **Answer while rebuilding.** A point query uses direct full-key lookup across current catalogs. Batch queries can use the current streaming merge. If inputs or work are unavailable, return an explicit partial or pending state. Never reuse old numbers under a new scope. Preserve the approved work that remains valid.
5. **Rebuild.** For a dirty range merge the sorted logical streams of **all** sources, including corrections and removals. A base row number cannot stand in for an updated logical rank. If the overlay cannot translate ranks safely, use direct search or reseal first. For the first implementation invalidate all dependencies within the touched ranges. Fine-grained reuse by separate key, path and evidence tokens is optional later.
6. **Verify.** Check sort order, full-key equality, length consistency, vector checks, count and coverage conservation. Confirm the reconstructed source sequences against the ordered input. On a length conflict or inconsistent input, withhold the range, show the problem and never shift only one side of the mapping. A damaged accelerator is discarded. Damage in a source catalog cannot be repaired by a cache.
7. **Commit.** Publish the complete derived manifest only if every input token still matches after the build. Do the final compare and install under a short publication guard. Readers reacquire the current dependency stamp before use. If a separate process has changed an input, reject the stale result even across a crash or a missed event. No irreversible action may race this check. Repeat direct evidence checks at execution.
8. **Retire.** Release superseded views when their readers finish. Coalesce interval replacements during active editing and consolidate owned temporary data. On restart discard incomplete caches. No historical hash positions accumulate. An explicit exclusion also purges affected cache data under the [clean-seal contract](Recovery.md).

### Physical organization and long-term size

Use 4,096 logical ranges selected by the first three hexadecimal digits of SHA-512. These ranges need not force 4 KiB alignment or padding per range inside the source catalog. Within each one, blocks of 256 keys use 32 presence bytes per source plus a 4-byte count of earlier set bits in that range. Widen counters if needed. Store range lengths and starting offsets in a checked directory. Use current prefix sums for global positions, keeping them out of persistent selections and approvals. A single inserted digest does not require changing all later ranges.

For S sources and U[p] current distinct keys in range p, compact membership plus checkpoints costs `36 × S × sum(ceil(U[p] / 256))` bytes for this narrow form. At ten sources and 170M disjoint groups the range rounding gives about **228–229.4 MiB**, before directories, coverage, integrity, cached views, scratch and paths. It depends on current data. Years of edits add no lifetime slots. An uneven or concentrated distribution can make one rebuild expensive without changing its correctness. A new source or changed source order may justify a full rebuild.

## Which records survive years of work

| Record | Durable key | After a source changes |
|---|---|---|
| Occurrence | Source UUID plus exact components and encoding | Refresh current observation. Invalidate actions if the expected content has changed. |
| Content-level tag | Full approved content key | Never moves to replacement bytes just because a path stays the same. |
| Path-level review | Occurrence plus evidence on which the review relied | Recheck the affected path. A new occupant cannot silently inherit a destructive choice. |
| Placement | Stable project placement ID, intended path, full key, selected metadata and independent approval facts | Keep the exact intended result. If eligible B supplies those bytes under the existing approval, verify B and record it. If no eligible copy remains, mark the item unresolved. |
| Archive | Placement and operation IDs, recorded origins, actual supplier or reuse, final facts and verification | Preserve the physical record independently of later scans. A source refresh cannot rewrite a completed event. |

**The remaining data-loss boundary.** A catalog or plan cannot recover lost payload bytes. Keep single-source exposure, disconnected media, pending work and verified archive coverage distinguishable. Use the existing Source loss and Dependencies views. Backups remain the user’s responsibility. No backup job or automatic rescue copy is part of nextgen.

## Finite checks performed for this review

These are independent arithmetic checks using small abstract key sets. They exercise the representation. They do not execute the C engine, simulate crashes or validate the future file format.

| Check | Cases | Result |
|---|---:|---|
| Four possible ordered keys, three sources, zero, one or two paths per key and source | 3¹² = 531,441 states | Every source reconstructed from its vector in its original key order. |
| Every nonempty source subset of those states | 3,720,087 comparisons | Group count, occurrence count, distinct bytes and logical bytes agreed with direct enumeration for fixed test lengths 1, 2, 3 and 4. |
| Rank and select trials at set positions | 4,251,528 | Positions round-tripped. |
| Four keys in two fixed ranges, three sources, each of 12 membership bits toggled in each of 4,096 states | 49,152 transitions | Replacing the complete touched range reconstructed the expected source streams. In 12,288 cases another source's vector changed too. |

The last fraction is a property of that test set, not a forecast of real edits. Required future checks include 255/256/257 boundaries, empty and skewed ranges, deliberate ties in routing keys, same-length replacements, lost invalidation events, concurrent refresh during use, missing catalogs, partial observations, corrupted descriptors, interrupted publication and independent fresh verification of donor and output.
