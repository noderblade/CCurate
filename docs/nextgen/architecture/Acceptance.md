# Functional acceptance and performance targets

This matrix maps the approved [102 product requirements](../Requirements.md), [27 continuity checks](../Continuity.md) and [10 scale requirements](../Scale.md) to acceptance criteria. Use [Status](../Status.md) for results, [measured workloads](../CatalogMeasurements.md) for benchmark evidence and the [stage map](../Implementation.md) for code ownership. Physical displays, removable hardware and power-loss exercises belong to a separate qualification workflow. An open hardware check alone does not establish a missing feature.

## Product coverage

| IDs | Responsible area | Required evidence |
|---|---|---|
| PRJ-01 through PRJ-04 | Project, source registry, Home | Reopen two projects referencing one catalog. Attach a mounted root and a disconnected catalog. Both have independent Scan tabs. Detaching leaves data intact. |
| PRJ-05 through PRJ-09 | Workspace and queries | Restore nested groups and floating tabs, preserve locks, independent views and pinned inspection. Changing focus to C leaves Compare A+B and project totals unchanged. |
| SRC-01 through SRC-04 | Binding and catalog | Inspect a read-only network root. Move the sealed file across systems and reconnect at a different path. Detect duplicate UUIDs. No device change generates a new observation. |
| SRC-05 through SRC-07 | Binding, project and executor | Test clone, wrong root, empty mount directory and missing catalog. Finish offline approval with no target. Verify that preflight creates nothing on the target. |
| SCN-01 through SCN-04 | Scanner and publication | Preview exclusions, purge offline, check every index, invalidate affected approvals and require rescan after removing the rule. |
| SCN-05 through SCN-10 | Observation and metadata | Exercise invalid UTF-8, large files, empty objects, permissions, links, time precision, ignored alternate streams, partial listings and retry. Show separate listing, hash and metadata progress. |
| SCN-11 through SCN-12 | Publication and evidence | Change A twice, including during a read. No historical hash or eligible stale donor remains. Confirm all visible scopes update. |
| CMP-01 through CMP-07 | Merge, membership and query | Compare selected read-only catalogs offline. Verify full-digest anomalies, aliases, pair weights, path coverage and a missing source. |
| CMP-08 through CMP-13 | Usage and comparisons | Exercise every usage scope, selection and filter independently. Cross-check all 45 undirected pairs, exact sets, directional details and path versus source distributions. |
| PLN-01 through PLN-06 | Planner and origin registry | Add by F5 to pinned output. Re-add the same content under another name. Keep one physical placement, every relevant origin, selected metadata and independent zero-byte markers. |
| PLN-07 through PLN-11 | Approval and preflight | Resolve conflicts, estimate capacity, approve offline and inspect an unindexed destination. Block unreadable or duplicate scope. Only Start copy authorizes writes. |
| RUN-01 through RUN-05 | Job engine | Interrupt, reconnect, switch verified donor, recheck after target loss, exercise low space and never overwrite unrelated files. |
| RUN-06 through RUN-09 | Archive, recovery and scan | Restore from the archive alone. Reconcile a moved file. A missing required metadata outcome blocks complete status. Verified B may meet A's unchanged approval. |
| SYS-01 through SYS-06 | Distribution, format isolation and storage | Pass the platform matrix, inspect linked and packaged dependencies and preserve exact names. Build without SQLite. Reject unsupported formats without reading prior state or offering conversion. |
| SYS-07 | Storage and role-specific verifiers | Check every file role without source media. Corrupt blocks, ranges, reciprocal indexes, references and journal steps. Confirm detection, safe refusal and no false full pass after cancellation, revision change or partial I/O. |
| UX-01 through UX-05 | Shell and query scopes | Home, return, independent layout and plan changes, distinct search modes, clear context and immediately visible locations. |
| UX-06 through UX-10 | Commands, rendering and accessibility | Complete the action map without a mouse. Check hover, focus, invalid input, contrast, clipping, zoom and every retained theme. |
| UX-11 through UX-13 | Job activity, archive and CLI | Reopen actionable failures, isolate guarded physical actions and verify identical GUI and CLI outcomes on stale approvals. |
| GAP-01 through GAP-03 | Statistics, capacity and impact | Pin a project count while browsing. Verify conditional capacity and union-based selection delta. A missing subtree removes the finite upper bound. |
| GAP-04 through GAP-06 | Goal and evidence | Separate intentional omissions, undecided, planned and verified groups. Test loss of multiple sources under each basis. |
| GAP-07 through GAP-09 | Coverage and contribution | Rename a complete folder tree, change content at a retained name and compare a candidate source with the union of other sources. |
| GAP-10 through GAP-12 | Usage, content and collections | Drill down by source, type, time, size and multiplicity. Search an alias. Keep path-scoped tags distinct from content-scoped tags. |
| GAP-13 through GAP-14 | Scheduling and restore | Demonstrate a one-slot alternative and restore a 28-name tree using one output elsewhere. Verify space, metadata and path containment. |
| GAP-16 | Preferred copy | Explain ties and preview rules. Keep manual decisions. No need to run an advisory tool. |
| GAP-17 | Similarity | Run explicitly on a chosen set. A resized candidate remains separate. Verify cancellation and zero preparation during automatic events. |
| GAP-18 | Metadata quality | Run explicitly on different inputs. Explain unavailable versus absent fields and mismatched type. No automatic repair. Prove scan exclusion in both process directions. |
| GAP-19 through GAP-20 | Archive comparison and dependencies | Distinguish aliases from missing bytes and unchecked outputs. Count required and replacement suppliers after disconnection. |
| GAP-21 through GAP-22 | Integrity and reports | A due audit stays due offline. Export a full filtered result beyond one page and independently reconcile totals. Neither operation starts an advisory tool. |

**Retained behavior.** KEEP-01 through KEEP-08 belong to the desktop and command tests. KEEP-09 through KEEP-15 belong to observation and exact analysis. KEEP-16 through KEEP-22 belong to execution, management, CLI and recovery. KEEP-23 through KEEP-27 define the approved replacements. Run the entire [action map](../Actions.md) and [usability trials](../Usability.md), including hidden tabs, preview failure and physical removal. Preserve the existing [retained behavior checklist](../Continuity.md) as the test oracle.

## Build and coordination

Verify that `make`, `make all` and a parallel native build produce the same required artifacts on clean and incremental builds. Check all project-defined identifiers, including tags, parameters, members and enum constants, against the [naming contract](Engineering.md). Run concurrent GUI and CLI writers, a writer during replacement and simultaneous scan and advisory-tool requests. Require cross-process exclusion, clear reasons and no unauthorized resumes. Test the absence of automatic project backup and automatic source protection. Archive restoration and recovery remain required.

## What must be demonstrated during implementation

### Storage and query qualification

Use the same inputs and required facts for the aligned candidate, the packed alternative and a compact LMDB baseline. Include required indexes, descriptors, durable overlays and cache dependencies. Test a split key and mapped local reads separately. Publish both weighted averages and per-workload tails. Report a candidate as unavailable when a required guarantee fails.

**Timing and footprint numbers are non-blocking targets.** Report measured deviations. A failed safety invariant, missing operation or silently incomplete answer remains a functional failure.

| Area | Trial |
|---|---|
| NFR-01, NFR-04 and NFR-05 · footprint | One and ten 17M-path sources. Start with distinct data, 32-byte names and one directory per 100 files. Aim at 160 B/path, investigate over 192. Report actual attributes separately and in total. Record rebuild peak disk, memory, approval, provenance and caches. |
| NFR-02 · opening | Cold prepared catalogs on Linux, eight CPU cores, 32 GiB RAM and local NVMe. Aim at 1 s for one and 3 s for ten, with drives detached. Record first active and all visible views separately. |
| NFR-02 and NFR-03 · random lookups | Across ten prepared catalogs, p95 target 5 ms warm and 25 ms cold for exact path or full digest through count and first occurrence page. Include 20% misses. Report hits, misses, giant groups and path depth separately. |
| NFR-03 and NFR-06 · desktop | At least 1,000 actions per workload. p95 first usable page 100 ms warm and 300 ms cold, prepared chart redraw 150 ms, cancel feedback 250 ms. Include rendering and actual wait for work to stop. |
| NFR-07 · complete comparison | Aim at 60 s for 17M and 600 s for 170M paths. Include exact sets, all pairs, trace to rows, cached reopening and verification of correct denominators. Measure USB and network ingestion independently. |
| NFR-08 · current data | Repeated same-shape changes, crashes during seal and offline exclusion with pinned readers. After sealing, inspect all sections for stale records. Log update latency, bytes rewritten, seal duration and size convergence. |
| NFR-09 · changing scope | Race three pinned and following panels, compare tabs and a 100k-path selection while a million-result query is pending. Reconcile exact totals with independent fixtures. |
| NFR-10 · manual work | Instrument child starts, feature extraction, read counts, pauses, authorization and resumes. Require zero unauthorized work and zero overlap. Stress simultaneous CLI and desktop requests and restart during cancellation. |

Run distinct, all-pairs, 1,000-group, single-giant-group, partly shared and identical catalogs. Include missing entries, empty names where an input is invalid, decompression bounds, fake matching prefixes across pages, false parent fingerprints, a million siblings with identical leading text, 64-bit escapes, depth, broken links, short reads and overflowing offsets. Independently generate expected outputs for small exhaustive sets. Differentially check the large results. Verify every publication token and partition transition, including count-preserving edits.

### Durability and portability

Run native builds and tests for Linux Wayland and X11, Windows and macOS. Qualify macOS arm64 first and test x86-64 where supported. Use cross-platform fixtures written on every OS and reopened on each other OS. Test both GUI and headless workflows with and without attached sources. Keep native diagnostics and representation loss visible.

| Platform | Risk to demonstrate | Disposition before explicit acceptance |
|---|---|---|
| Linux | Wayland cross-window DnD, mixed DPI, input methods, read-only media, ACLs, arbitrary bytes, confined creation and directory durability | This is the reference behavior. A working X11 session alone does not qualify Wayland. |
| Windows | The native engine must handle ordinary file bytes, exact UTF-8 names on capable volumes, times, locks, interruption and durable publication. | Exclude Windows alternate streams and native ACL replication. Validate Linux-style permission mapping or explicit omission of foreign permissions. Keep the Linux baseline intact. |
| macOS | Packaging, native drag, VoiceOver, Unicode name equivalence, resource forks, attributes and durable publication are unproved. | Require actual builds and fixtures. Retain original spellings. Block collisions pending mapping and present unsupported metadata decisions. |
| Network and removable storage | Binding drift, interrupted reads, uncertain locks, replacement and flush guarantees | Index accessible mounted roots. Revalidate uncertain writes or stop them. Explain a local working-copy option when the catalog location cannot publish safely. |

Run the [recovery matrix](Recovery.md) with a fault before and after each flush, lock transfer, rename, checkpoint, exclusion, compaction, archive acknowledgement and clean-start check. Include deliberately malformed catalogs, cut files, mismatched versions, damaged roots and hostile names. Run parsers with sanitizers, fuzzers and bounded allocation. Block integrity checks detect damage. They do not authenticate an untrusted author.

### Decisions that must come back

- A proposed toolkit cannot reproduce the actual interaction or appearance, or its packaging cost is disproportionate.
- An operating system or storage location cannot represent required file content, names or metadata, or cannot establish the required write guarantee.
- The storage design needs an additional mandatory library or weaker current-state behavior. A numerical performance miss alone requires a report, without a new approval gate.
- A different technology would meet the same acceptance tests with materially lower risk. Present the evidence and dependency delta before switching.

Return the affected workflow, representative data, observed consequence and costed alternatives to the owner. Never turn a platform gap into an implicit Linux limitation.
