# CCurate nextgen · Implementation plan

**1 January 2027** · [Approved UX 03](README.md) · [Requirements](Requirements.md) · [Architecture](architecture/README.md) · [C modules](architecture/Code.md) · [Engineering rules](architecture/Engineering.md)

**How to read this plan.** UX 03 and decisions A–H are approved. Decision I and GAP-15 remain excluded. The eight stages below record the original integration sequence and the evidence expected for each area. They are internal milestones and require no intermediate owner approval. For the current implementation, open work and the tested revisions, use [Status](Status.md). Hardware qualification is a separate workflow.

The [Linux closeout register](Closeout.md) freezes the follow-up cases
against `97c96b5`. It maps requirements and retained actions to tests and
identifies verification and native platform work separately. The [backlog](Backlog.md)
tracks subsequent reports outside that baseline.

## Implementation map

| Area | Current code and working references |
|---|---|
| Build and shared contracts | [GNU Make](../../Makefile), [public headers](../../include/ccurate), [native CI](../../.github/workflows/build.yml) |
| Workspace and desktop | [GTK application](../../engine/desktop), [workspace behavior](Workspace.md), [action map](Actions.md) |
| Source registration and refresh | [Source catalogs](../../engine/catalog), [recognition and explicit resume](Refresh.md), [catalog format](../../engine/catalog/FORMAT.md) |
| Comparisons and scale | [Exact merge](../../engine/compare/merge.c), [statistics](Statistics.md), [measured workloads](CatalogMeasurements.md) |
| Planning and approval | [Project format](../../engine/project/FORMAT.md), [coverage and planning](Planning.md), [preferred original](Preferred.md) |
| Transfer and archive | [Execution](../../engine/transfer), [source order](SourceOrder.md), [independent archive operations](Archive.md) |
| Advisory tools and reports | [Manual analysis](ManualReview.md), [exports](Reports.md) |
| Distribution | [Build and install](../../README.md), [Windows](../../engine/windows/README.md), [macOS](../../packaging/macos/README.md) |

## What the finished application must do

A named project opens with the user's sources, views, review state and one virtual destination. Add a mounted root with exclusions or attach its existing catalog. Repeat for other drives, unplug them and continue working offline. See distinct content and space, local repeats, overlap and incomplete evidence before making decisions. Plan with the original names and metadata. Approve an exact result, inspect a physical target without writing, then explicitly start a verified copy. Use the finished archive without the laptop.

| Agreed choice | Consequence for delivery |
|---|---|
| A · Ordered catalogs | One compact file per source in a chosen location. Store the source UUID once per registry. Use short local references, exact names, 4 KiB aligned digest pages, full binary SHA-512 and pageable occurrence lists. |
| B · Current state | Publish confirmed corrections promptly. Use bounded changes and clean sealing. Purge excluded data, retain the exclusion and never preserve browsable source history. Keep completed archive evidence independently. |
| C · Libraries | OpenSSL EVP and libzstd, established media and metadata readers. All first-party application code in C11. No SQLite dependency, reader, migration, compatibility helper or prior-session support. Audit shipped dependencies. |
| D · Workspace | GTK 4 in C, application-owned docking and workspace state. Ship one GUI. Retain the [historical toolkit comparison](architecture/Desktop.md) and qualify native interactions against UX 03. The Raven source snapshot is available in Git history only. |
| E · Platforms | Linux sets the complete baseline. Build and test Windows and macOS from the start. Report a platform gap with examples and options before accepting any reduced behavior. Wayland manages outer window placement. |
| F · Build | One GNU Make graph. Plain `make`, `make all` and `make -j all` build the full native product with required assets. Separate test, benchmark, package and installation targets. |
| G · C11 | Shared modular engine, opaque handles and explicit lifetimes. All first-party identifiers use underscores, including types and callbacks. Use `struct cc_content_key`, `enum cc_status`, `cc_catalog_find`, `source_id` and `CC_STALE`. |
| H · Evidence | Exact direct lookup and complete ordered merge remain available. Optional membership vectors may accelerate validated answers. A plan binds full keys and original occurrences. No vector or row position authorizes physical work. |
| I · Excluded | Users manage their backups. No project backup function or automatic copying of at-risk data. Keep approved read-only exposure views, archive restoration and recovery after interruption. |

**Two further obligations.** Every authoritative database can [verify itself](architecture/Recovery.md#database-self-verification). Separate GUI and CLI processes coordinate writers and enforce scan exclusion for Similarity and Metadata quality. GAP-15 remains excluded. Performance numbers guide optimization and never justify dropping content, weakening evidence or blocking a release solely on a timing miss.

## How work is coordinated

Use a single integration lead responsible for contracts, branch state and the end-to-end result. Parallel work has disjoint ownership. Maintain one authoritative `nextgen` branch with reviewable commits and a tested checkpoint after every integrated increment. Keep `main` unchanged. The stage record shall identify commit, covered requirements, commands and outcomes, native test environment, measured costs and outstanding failures. A restarted work session can continue from this record.

| Workstream | Owns | Handoff |
|---|---|---|
| Storage and queries | Checked container, catalog, index, merge, scale measurements | Validated snapshots, paged cursors, coverage and independently reproducible answers |
| Desktop and CLI | Workspace model, action binding, GTK views, CLI presentation | The same typed queries and commands, with visual and keyboard evidence |
| Platform and execution | Native root binding, capabilities, writer coordination, staging, audit and recovery | Native probes, structured errors and replayable failure cases |
| Integration and verification | Shared contracts, build graph, fixtures, clean builds, fault injection, coverage matrix and releases | Independent acceptance evidence and an explicit list of untested operations |

These are work boundaries. Parallelism depends on the available workers. Keep only one editor on a shared contract at a time. No stage is accepted by counting files or compiling a stub. A measured performance shortfall goes into the optimization record. An incorrect result must be fixed before dependent work can rely on it.

## Original integration sequence and acceptance goals

### 1 · Establish one build and one API

Start from the reviewed branch. Define status, error, identity, byte ownership, lifetime, command and platform contracts. Separate the shared internal archive, CLI, GUI and media helper. Set compiler profiles and explicit platform source lists. Eliminate old-format and device-history dependencies from the new product, its tests and packaging. Do not mix earlier databases with nextgen fixtures.

**Evidence.** Clean and incremental native builds, parallel target safety, header dependency tracking, forbidden-dependency and first-party naming checks. Establish Linux, Windows and macOS CI at this point. Early results prove the build structure only. Stage 8 repeats the checks with the finished product.

### 2 · Prove the highest-risk boundaries in parallel

| Track | First working proof | Evidence before relying on it |
|---|---|---|
| Storage | Create, reopen, seek, update and seal a small checked catalog. Check the header, touched pages and all committed sections. | Corrupt and truncate fixtures and interrupt publication. Refuse false success. Compare the chosen aligned layout with packed records and a separate LMDB benchmark where available. No benchmark database becomes a shipped dependency. |
| Workspace | Real GTK controls for the project tree, a large Files list, one usage chart, a pinned output and a detachable preview. | Compare with UX 03 using representative data. Test native Wayland redocking, keyboard controls, high DPI and restoration. Exercise native Windows and macOS behavior early. |
| Native I/O | Read exact names, reconnect a root, inspect metadata, stage in an isolated test directory, publish without replacement and detect an ambiguous outcome. | Test Linux path containment, exclusion of Windows alternate streams, POSIX modes, UTF-8 name fidelity and platform-specific durability. Document unsupported conditions. |
| Coordination | Bounded jobs, session revisions, delivery queues, process locks and manual-analysis exclusion. | Stale replies cannot replace another tab. Two writers cannot publish at once. Scans cannot overlap with either manual tool, even from a second process. |

**Integration rule.** Interface-compatible work continues while each proof is evaluated. Bring a concrete platform or toolkit limitation to the owner before changing approved behavior.

### 3 · Deliver the first usable offline workflow

Create a project, add a mounted root, optionally edit the exclusion list, scan and view progress, check the catalog, disconnect the source and reopen the project. Provide Files, Details, basic Disk Usage, activity, search, preview when available and CLI equivalents. Preserve exact names and metadata, zero-byte markers, hidden files and empty folders. Treat links, partial observations and missing coverage explicitly. Add incremental refresh, forced reads, offline exclusions and independent catalog reuse.

**Evidence.** A read-only local root and a mounted share can be disconnected without losing indexed facts. A different drive at the same path does not silently replace a source. Verify the current catalog offline and try a deliberately corrupted copy. No physical target is required or touched.

### 4 · Establish exact cross-source answers, then accelerate them

Deliver full-key direct lookup, exact multiway merge and an independent fixture oracle first. Build the disposable rank and membership cache behind the same query interface. Rebuild dirty key ranges for all sources after a change. Fall back to the exact route on stale or absent cache data. Add global and subset statistics, All Content, comparison graph and matrix, exact sets, path and source distributions, folder matching, source contribution, capacity and usage projections.

**Evidence.** Check all 45 pairs in a ten-source fixture. Rename, remove, exchange and replace files without changing counts. Compare individual keys, **every occurrence**, coverage and totals before and after wiping the cache. A missing catalog is an explicit unknown. Start 17M tests here and keep their results separate from the earlier mathematical worksheets.

### 5 · Plan and approve entirely offline

Complete source switching, follow and pin, saved searches, collections, goals, selection impact, preferred originals, one virtual result, conflict resolution, undo, source-loss simulations and dependency analysis. Integrate F5, exact origins outside the active filter and verified alternatives. Validate the plan without any destination. Compile performs only target selection and read-only preflight, including unindexed paths, existing duplicates and naming restrictions. Extend SYS-07 to every project record.

**Evidence.** In UX 03 screens 02 and 25, 68 GiB of selected paths become 52 GiB of distinct content. With 28 GiB already planned, only 24 GiB is added. Reopen this plan offline. Confirm that approval, cancellation and target inspection create no files on the destination. An edit that would change the approved result requires renewed review of affected placements.

### 6 · Execute and recover verified transfers

Enable real writes in the product only behind Start copy and a current execution permit. Persist intent, choose a verified donor, stage bytes, compare full SHA-512 and length, independently reread the result, handle required metadata, publish without overwriting and commit provenance before local acknowledgement. Verify the archive record independently. Re-evaluate the source order, wait for missing media and reconcile uncertain writes after restart.

**Evidence.** A file planned from A can be read from B after full verification while retaining A's name and metadata. Record all known origins and B as the actual donor. Exercise target substitution, disconnection, no space, locked files and interruption on each side of the publication boundaries. Never resume deletion or report uncertain output as complete. Use disposable fixtures for these tests.

### 7 · Complete independent archive use and manual tools

Finish archive-only browsing, nextgen provenance interchange, current archive comparison, guarded management, reconciliation, explicit restore of original paths to a separate location, recurring payload verification and CSV, JSONL and HTML analytical exports. Complete Similarity and Metadata quality as separate scoped, explicit jobs. These tools can be developed in parallel once read contracts and process exclusion exist.

**Evidence.** Remove access to all catalogs and the project, open the archive by itself, and reconstruct a multi-name subtree. Check that the independent database check, the payload audit and source rehash cannot be mistaken for each other. Instrument scan, refresh, attach, reopening, cancellation and restart. Require zero unauthorized feature preparation, job starts, overlaps or automatic resumes for GAP-17 and GAP-18.

### 8 · Qualify and package the integrated application

Run clean builds on native targets, verify packaged dependency closure, execute the complete product, action and continuity tests, compare real screenshots against UX 03 and repeat recovery checks. Measure one 17M-file catalog and a ten-catalog project up to 170M paths, including disconnected use. Record per-query distributions, cold and warm starts, memory, working space, sustained update cost, catalog bytes and time to the first useful page. Re-run after long sequences of edits, sealing and project reopen.

**Evidence.** Provide a tested commit, platform artifacts where built, reproduction instructions, functional and visual results, failure-injection results, actual benchmark data and known limitations. State which native workflows require a test machine or remain unverified. A cross-build alone cannot establish native behavior. No release claim rests on synthetic estimates.

## Coverage by integration stage

Each range identifies where an integrated behavior is first exercised or completed. Reuse earlier checks as regressions throughout the later stages. The [acceptance matrix](architecture/Acceptance.md) remains the detailed source of evidence.

| Stage | Primary requirements |
|---|---|
| 1 | SYS-01 through SYS-06, UX-13 |
| 2 | PRJ-05 through PRJ-08, SYS-07, UX-06 through UX-10 |
| 3 | PRJ-01 through PRJ-04, SRC-01 through SRC-07, SCN-01 through SCN-12, UX-01 through UX-05, UX-11 |
| 4 | PRJ-09, CMP-01 through CMP-13, GAP-01, GAP-02, GAP-06 through GAP-11 |
| 5 | PLN-01 through PLN-11, GAP-03 through GAP-05, GAP-12, GAP-16, GAP-20 |
| 6 | RUN-01 through RUN-06, RUN-08, RUN-09, GAP-13 |
| 7 | RUN-07, UX-12, GAP-14, GAP-17 through GAP-19, GAP-21, GAP-22 |
| 8 | All 102 product requirements, KEEP-01 through KEEP-27, NFR-01 through NFR-10 and the complete action map |

## When an owner decision is needed

Routine API details, test failures, performance tuning and integration are engineering work. Resolve them without intermediate sign-off. Ask for a decision if a concrete limitation would require changing the accepted UX, dependency boundary, platform scope or data guarantees. Describe the affected example, consequences and alternatives. Continue work on unaffected areas. Avoid automatic changes to the owner’s real catalogs, live drives and archives during development.
