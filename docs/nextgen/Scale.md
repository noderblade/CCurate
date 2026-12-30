# Scale and responsiveness

The priority is fast browsing and comparison of compact, portable catalogs. Building a catalog may take longer. A user should be able to reopen a project with ten catalogs on a laptop, leave all source drives unplugged and immediately resume at the last active tab.

## Required behavior

**NFR-01 — Scale.** Support a catalog with 17 million files and a project with ten such catalogs, totaling 170 million current file paths. Count directories, distinct content groups and actual archive placements separately. A source holds only its current inventory. The user must be able to browse, compare, search and edit the plan offline without fitting the entire collection in memory.

**NFR-02 — Access.** Opening a catalog, switching sources, jumping to a distant row and inspecting a file must work without waiting for a complete comparison. Show the first usable page and preserve focus, selection and scroll position. A user must be able to reach the last result, including in groups with millions of paths.

**NFR-03 — Feedback.** Keep navigation and cancellation available during analysis. Show the selected scope, progress and which results are incomplete. A pending count must never appear as zero. A change of scope must not leave numbers from the previous selection under the new heading.

**NFR-04 — Fidelity.** Preserve original names, full checksums and collected metadata. Do not truncate results to meet a size or speed target. Validate all totals against independently known answers, including unverified files, zero-byte files, exclusions and duplicate content spanning several sources.

**NFR-05 — Accounting.** Report the size of each portable catalog, total persistent storage needed to reproduce the measured experience, peak temporary space and peak memory. Include directories and all required lookup data when reporting bytes per current file. Break out extended metadata, optional caches, saved projects and destination provenance so the user can see what costs space. Count a shared catalog only once across projects.

**NFR-06 — Workspace restoration.** Reopen a named project with ten Files tabs, ten independent Disk Usage tabs, a pinned output, preview, scan status and two different comparisons. Measure time to interact with the active view and time until every visible group is useful. Allow navigation before inactive charts or aggregate counts finish. Reordering, reopening and splitting tabs must leave the number of registered sources, data totals and approval state unchanged.

**NFR-07 — Analytical consistency.** The ten-source graph must support all 45 undirected pairs. Project statistics, the selected matrix, graph weights, exact combinations, distributions by source and by path, and individual chart details must agree for a common scope. Opening a pair or a distribution bucket must lead to the corresponding group count and first usable page without requiring connected media. Make missing evidence and unfinished results explicit.

**NFR-08 — Current state.** Repeated scans, refreshes and copy checks must replace current file observations. Measure catalog size after repeated full rewrites of files with the same count, path lengths, metadata size and distinctness. Investigate sustained growth across passes. No superseded file records, checksum timelines or previous metadata snapshots may remain as source history. The size of an actual archive's provenance is measured separately.

## Proposed budgets for discussion

These proposals still need measurement and approval. The proposed reference machine runs Linux on eight CPU cores with 32 GiB of RAM and a local NVMe SSD. All source drives are disconnected during browsing tests.

For one current record per path, names averaging 32 bytes, one directory per 100 files and no extended attributes, aim for 160 bytes per file and review results above 192. That range corresponds to 2.53–3.04 GiB for 17 million files and 25.33–30.40 GiB for ten catalogs. Test with distinct contents first.

The [SHA-512 specification](https://csrc.nist.gov/files/pubs/fips/180-4/final/docs/fips180-4.pdf) defines a 512-bit digest. Storing 17 million independent full digests at 64 bytes each takes 1,088,000,000 bytes, about 1.013 GiB. At 170 million it takes 10.133 GiB. That figure excludes names, paths and metadata. Repeated content changes the calculation.

Aim to open one or ten prepared catalogs from a cold start in one or three seconds respectively. For 95% of random folder changes, source switches and requests for the first page of occurrences, aim for 100 ms warm and 300 ms cold. Aim for 150 ms to redraw a prepared usage chart and 250 ms to acknowledge cancellation. For a fresh, complete comparison of existing catalogs, evaluate one minute at 17 million paths and ten minutes at 170 million.

Measure random lookup time separately from drawing. For 95% of requests by path or full digest across ten prepared catalogs, aim for 5 ms warm and 25 ms cold to return the count and first page. Include 20% unsuccessful lookups. Report very large groups separately so rare slow cases remain visible.

## Measurement protocol

Measure from user input to the first usable painted result. A placeholder does not qualify. Record time to complete and time to first trustworthy result separately. Separate first launch with cold operating system caches, a new process with warm caches and repeated navigation. Record the machine, software revision, catalog sizes, peak memory and read volume. Report median, 95th and 99th percentiles over at least 1,000 randomized interactions per workload. Report startup measurements separately.

Test disjoint sources, partially overlapping sources with three-way matches and ten identical collections. Include long and multilingual names, deep trees, a million siblings, absent lookups, large attributes, partial scans and an exclusion that breaks a plan. Repeat navigation under concurrent analysis. Measure actual ingestion from USB and network mounts separately from synthetic catalog tests.

### Project test cases

| Workload | Expected result |
|---|---|
| Put one 4 GiB file at two paths on A and one path each on B and C. | A reports 4 GiB of repeats and 4 GiB shared. The three graph edges each show 4 GiB. The exact distributions contain 4 GiB at three sources and 4 GiB at four paths. The project still contains only 4 GiB of distinct content. |
| Limit one comparison to A and B. Keep a second comparison on all three. | The smaller view counts two sources and three paths. Project Explorer and the second view still show three sources and four paths. The pinned output remains unchanged. |
| Replace the path on C with different verified bytes of the same size during a copy check. | The project now contains 8 GiB distinct. The A–B link remains 4 GiB. C has no overlap, its current path appears once, and the affected output requires a decision if the new content would be used. Earlier completed placements remain traceable. |
| Show all ten identical collections with one path per content per source. | Every pair has the same weight. The exact ten-source bucket contains the entire distinct collection. Local repeats are zero. Focusing one node shows nine links. The sum of 45 edge weights is never shown as the size of the collection. |
| Restore the project with a missing catalog and another source offline. | Locate the missing catalog without closing unrelated tabs. The disconnected source with its catalog present remains explorable. Clearly identify partial project totals, paused jobs and the current output location. |

## Historical baseline

The [November 2026 measurements](https://github.com/noderblade/CCurate/blob/bee50845f3f2f652d89e62382eb362ad714d96de/TESTING.md#dated-scale-measurements) used synthetic catalogs. With 17 million paths but only 1,000 distinct digests, the catalog occupied 11.243 GiB and initial Disk Usage analysis took 555 seconds. A separate single-digest fixture returned an eight-folder root in 3.2–4.3 ms before rendering. Neither test timed a physical scan of 17 million files or a ten-source comparison.
