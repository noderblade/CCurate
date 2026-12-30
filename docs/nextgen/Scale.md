# Scale and responsiveness

The priority is fast browsing and comparison of compact, portable catalogs. Building a catalog may take longer. A user should be able to open ten catalogs on a laptop, leave all source drives unplugged and immediately start planning.

## Required behavior

**NFR-01 — Scale.** Support a catalog with 17 million files and a selection of ten such catalogs, totaling 170 million current file paths. Count directories, history records and distinct contents separately. The user must be able to browse, compare, search and edit the plan offline without fitting the entire collection in memory.

**NFR-02 — Access.** Opening a catalog, switching sources, jumping to a distant row and inspecting a file must work without waiting for a complete comparison. Show the first usable page and preserve focus, selection and scroll position. A user must be able to reach the last result, including in groups with millions of paths.

**NFR-03 — Feedback.** Keep navigation and cancellation available during analysis. Show the selected scope, progress and which results are incomplete. A pending count must never appear as zero. A change of scope must not leave numbers from the previous selection under the new heading.

**NFR-04 — Fidelity.** Preserve original names, full checksums and collected metadata. Do not truncate results to meet a size or speed target. Validate all totals against independently known answers, including unverified files, zero-byte files, exclusions and duplicate content spanning several sources.

**NFR-05 — Accounting.** Report the size of each portable catalog, total persistent storage needed to reproduce the measured experience, peak temporary space and peak memory. Include directories and all required lookup data when reporting bytes per current file. Break out history, extended metadata, optional caches and saved plans so the user can see what costs space.

## Proposed budgets for discussion

These proposals still need measurement and approval. The proposed reference machine runs Linux on eight CPU cores with 32 GiB of RAM and a local NVMe SSD. All source drives are disconnected during browsing tests.

For one current version per file, names averaging 32 bytes, one directory per 100 files and no extended attributes, aim for 160 bytes per file and review results above 192. That range corresponds to 2.53–3.04 GiB for 17 million files and 25.33–30.40 GiB for ten catalogs. Test with distinct contents first.

The [SHA-512 specification](https://csrc.nist.gov/files/pubs/fips/180-4/final/docs/fips180-4.pdf) defines a 512-bit digest. Storing 17 million independent full digests at 64 bytes each takes 1,088,000,000 bytes, about 1.013 GiB. At 170 million it takes 10.133 GiB. That figure excludes names, paths and metadata. Repeated content changes the calculation.

Aim to open one or ten prepared catalogs from a cold start in one or three seconds respectively. For 95% of random folder changes, source switches and requests for the first page of occurrences, aim for 100 ms warm and 300 ms cold. Aim for 150 ms to redraw a prepared usage chart and 250 ms to acknowledge cancellation. For a fresh, complete comparison of existing catalogs, evaluate one minute at 17 million paths and ten minutes at 170 million.

Measure random lookup time separately from drawing. For 95% of requests by path or full digest across ten prepared catalogs, aim for 5 ms warm and 25 ms cold to return the count and first page. Include 20% unsuccessful lookups. Report very large groups separately so rare slow cases remain visible.

## Measurement protocol

Measure from user input to the first usable painted result. A placeholder does not qualify. Record time to complete and time to first trustworthy result separately. Separate first launch with cold operating system caches, a new process with warm caches and repeated navigation. Record the machine, software revision, catalog sizes, peak memory and read volume. Report median, 95th and 99th percentiles over at least 1,000 randomized interactions per workload. Report startup measurements separately.

Test disjoint sources, partially overlapping sources with three-way matches and ten identical collections. Include long and multilingual names, deep trees, a million siblings, absent lookups, large attributes, partial scans and an exclusion that breaks a plan. Repeat navigation under concurrent analysis. Measure actual ingestion from USB and network mounts separately from synthetic catalog tests.

## Historical baseline

The [November 2026 measurements](https://github.com/noderblade/CCurate/blob/bee50845f3f2f652d89e62382eb362ad714d96de/TESTING.md#dated-scale-measurements) used synthetic catalogs. With 17 million paths but only 1,000 distinct digests, the catalog occupied 11.243 GiB and initial Disk Usage analysis took 555 seconds. A separate single-digest fixture returned an eight-folder root in 3.2–4.3 ms before rendering. Neither test timed a physical scan of 17 million files or a ten-source comparison.
