# CCurate Nextgen · Continuity of user-facing behavior · UX 03

This appendix records what users of [CCurate at bee5084](https://github.com/noderblade/CCurate/tree/bee50845f3f2f652d89e62382eb362ad714d96de) must still be able to do. Each row is an acceptance criterion. Retain the specified workflows in the new application. Earlier program files, commands specific to those formats and compatibility helpers are excluded. The [action map](Actions.md) records each command, including retired ones. Linux sets the functional baseline. Document any Windows or macOS gap for user review before accepting a reduced capability on that platform.

## Browse, inspect and decide

| ID | Acceptance criterion |
|---|---|
| KEEP-01 | Every action has a mouse and keyboard route, contextual help and a visible shortcut where assigned. Keep `F1` help and status legend, `F2` actions, `F9` commands, `Esc` cancel and `F10` save and exit. Cancelling setup leaves the selected folders untouched. |
| KEEP-02 | From Files, `Tab` focuses Virtual output. From Virtual output, it returns to the recent source or comparison tab. Arrows, Enter, Backspace, Home, End and page keys navigate. Returning to a folder restores the focused child and scroll position. `Space`, Insert and Ctrl-click mark multiple items across pages. Keep `/` name filtering and `Ctrl+G` path navigation. |
| KEEP-03 | Sorting and scrolling cover the entire directory. Keep folders first, stable ties, numeric sizes and counts, status, permissions, name and date sorting. `Ctrl+S` selects sort, `Ctrl+Shift+S` reverses it and `Ctrl+T` switches modified and created dates. Missing creation dates remain distinguishable. |
| KEEP-04 | Retain draggable and resettable pane splits, independent scrollbars, adjustable columns, visible-row auto-fit, saved layouts, square controls, ten themes, installed monospace fonts with fallback and 50–400% scaling. Status remains legible without color. |
| KEEP-05 | Preview and Details show the owning tab, source and path. Follow the active file or pin a named item. Hover can show transient locations without moving the selection or changing its preview. Keyboard focus exposes the same information. A disconnected source leaves its saved information visible. |
| KEEP-06 | `F3` focuses Preview, `Ctrl+D` Details and `Ctrl+X` hex. Keep oriented images, PDF pages, video frames at ten-second steps, audio tags, archive listings without extraction, text, MIME and hex/ASCII. Cancel outdated previews. Report unsupported formats and decoding failures without interrupting other work. |
| KEEP-07 | Double-click or `Ctrl+Enter` opens an available regular file in its default application without elevated privileges. Clearly identify the actual file being opened. An offline entry shows saved information and a reconnect action. |
| KEEP-08 | `Ctrl+P` marks reviewed independently. `F8` rejects a path or subtree in this project and `Shift+F8` restores it. `Ctrl+F` in Files filters unsecured, eligible entries, including unhandled empty directories. Neither review nor rejection deletes bytes. |

## Scan and understand the collection

| ID | Acceptance criterion |
|---|---|
| KEEP-09 | Include hidden and system names, empty directories, sparse files and arbitrary original filename bytes. Display unreadable bytes reversibly. Record symlink targets without following them. Inventory special objects as metadata only. Report inaccessible metadata separately from content failures. |
| KEEP-10 | Keep current file permissions, ownership, precise timestamps, ACLs and extended attributes where available. Distinguish change time from birth time. Access time alone does not reset decisions. Disclose metadata or extra content that cannot be reproduced before declaring success. |
| KEEP-11 | Keep folder refresh, incremental scan (`Ctrl+R`) and full rehash (`Ctrl+Shift+R`). Open an individual Scan tab when adding each source. Publish names during enumeration without a false ETA. Show verification progress within large files, bytes, throughput, ETA, path and errors. Report traversal completeness separately from verified coverage. Closing a tab leaves a running scan accessible in Jobs. |
| KEEP-12 | Busy, changing, unreadable and pending files stay visible and retryable. An obsolete hash cannot count as verified. Offline, interrupted or failed listings never imply deletion. Browsing, cancellation and pending work remain available while recursive counts or statistics finish. |
| KEEP-13 | List each current source and path once per verified content group. Scroll through locations. `Ctrl+H` opens the executed archive’s original paths. An archive record never increases current source counts. Retire the version picker, adjacent observations and four related shortcuts listed in ACT-50 through ACT-53. |
| KEEP-14 | `Ctrl+Tab` switches recent tabs and preserves their state. Open Disk Usage for a project, source, folder, selection, comparison, search result or virtual output. Keep offline Rings and Treemap, one to five levels, matching tree colors, seamless rings, drill-down, breadcrumbs, exact totals including tiny segments and reveal in Files. Analysis actions never act on hidden selections. |
| KEEP-15 | In each scope, logical bytes equal distinct verified bytes plus repeated verified bytes plus unverified bytes. Recompute distinct totals across siblings. Show all versus eligible entries, exact byte counts, incomplete coverage and independently handled zero-byte files. `Ctrl+B` exposes the balance. |

## Execute, audit and recover

| ID | Acceptance criterion |
|---|---|
| KEEP-16 | Sources remain read-only. Prevent path escapes, self-inclusion, silent overwrites and name collisions. Check source freshness and SHA-512 during copying and independently reread the destination. A planned entry never implies a verified copy. |
| KEEP-17 | Inspect actual destination files, including unindexed ones. Show last verification, provenance and linked original names. `Ctrl+A` audits and `Ctrl+E` locates moved content. Renaming a destination folder updates descendant mappings without rewriting the actual transfer record. |
| KEEP-18 | Reserve `Ctrl+Delete` for one indexed physical copy in Archive → Manage files. Default to Cancel. Require fresh verification of both destination and an accessible matching source. Protect archive-only files. Detach affected mappings after removal, preserve executed provenance and permit recopy. |
| KEEP-19 | After interruption preserve completed work, identify unfinished items and verify uncertain outputs. Recover staged removals without continuing deletion. Preserve both files on a recovery collision. Explain conflicting writers and allow retry without resetting the session. |
| KEEP-20 | `Ctrl+L` opens Activity with severity filtering, follow control and persistent diagnostics. Record time, operation, paths, errors and recovery. Keep logs readable for large scans. Show relevant catalog, plan and index sizes, job progress and available destination space when known. |
| KEEP-21 | Keep standalone archive browsing and readable JSONL export of the original source names and paths, chosen metadata, actual donor or reuse, final output, verification, mappings and placement events. Import into an empty archive only. Mark imported copies unchecked until audited. Failed exports preserve the last complete export. |
| KEEP-22 | Keep a headless CLI for project selection, scan, refresh, list, info, archive provenance, decisions, balance, planning, approved execution, destination management, audit, reconciliation, import and export. Preserve explicit removal confirmation and meaningful failure status. |

## Superseded behavior

| ID | Replacement |
|---|---|
| KEEP-23 | Replace the mandatory source–destination pair with a named project containing the offline plan and references to portable source catalogs. No physical target is required until Compile. Only Start copy authorizes the initial destination writes. Remove SQLite from the entire nextgen product and replace engine-specific status counters. Only nextgen formats can be opened or imported. |
| KEEP-24 | Retire filesystem-specific identity, inode and device numbers as persistent matching criteria. A mount path change alone never changes a file decision. A catalog identity must remain distinguishable from the current mount location. |
| KEEP-25 | In planning, `F5` adds from the active source or results view to the named pinned output folder. `Ctrl+F5` includes the complete eligible tree, `F6` moves or renames within the output and `F7` creates a virtual folder. These actions change only the plan. Dragging, splitting or focusing another tab never retargets the operation. |
| KEEP-26 | Distinguish scan exclusions, rejection, removal from a plan and physical removal. Exclusion purges indexed entries and retains the rule. Show affected plans and flag unresolved references. Preserve already executed provenance. |
| KEEP-27 | Keep exactly one physical output per nonempty verified content across the archive. Show planned placements separately from all known original names. Repeated additions reveal or relocate the same placement. Warn when a project folder will lack expected files because identical content resides elsewhere. |

## Project acceptance checks

| Scenario | Expected result |
|---|---|
| First use and return | Home offers New project and Open project. On return reopen the last project with its name, source links, in-progress work and arrangement intact. A disconnected disk stays browsable. A missing catalog is identified separately and can be located. No write resumes automatically. |
| Restore the workbench | Put Explorer on the left, A and B in one tab group, the virtual output in a second group and Preview below. Pin Preview, move output to the opposite edge, close and reopen the project. Verify tab order, active group, sizes, selections, focus, scroll, filter, sort, chart state, pinned path and task state. Reduce the display size and confirm every pane remains reachable. |
| Switch contexts | Open Disk Usage twice, once for A and once for B. Show Rings for one and Treemap for the other. Drill into A, then browse B and return. A keeps its own root, depth and chart. Splitting a view or opening another tab never creates another source or another planned copy. |
| Separate local duplicates from global overlap | Use one verified 4 GiB file at two paths on A and one each on B and C. A has 8 GiB logical, 4 GiB locally repeated and 4 GiB shared with other sources. Shared and locally repeated measures overlap. Do not sum them as recoverable space. |
| Explore the graph | Each pair among A, B and C shares 4 GiB. Opening a line reveals the single content group and all its paths. The exclusive A+B set is empty. Source multiplicity is three and path multiplicity is four. The project still represents 4 GiB of distinct content. Narrow Compare to A and B without changing Explorer's project-wide totals. |
| Refresh current evidence | Change a source file and discover it during a scan or copy validation. A stable read replaces the source entry in place. Recalculate affected group counts, sizes and candidate matches. Show no source timeline, superseded record or stale preview. A failed or unstable read remains unresolved. |
| Protect the approved result | If changed bytes, metadata or origins would alter an approved outcome, mark the affected placements for review before writing that change. An eligible verified alternate for an unchanged approved result can supply the bytes. A prior completed copy retains its actual donor, original paths and metadata even after a source changes. |

## UX 03 acceptance checks

Each scenario must be reachable through the named controls and keyboard **Actions** search. Use the same project throughout a scenario. Its plan, comparison set and pinned output change only when the user explicitly edits them. Check against the [requirements](Requirements.md) and [action map](Actions.md).

### Numbers and coverage

| Requirement | Scenario and expected result |
|---|---|
| GAP-01 | Pin project statistics, open another panel following the active tab and filter the files on A. The first retains project totals, the second names and counts the filtered scope. Open a total in another tab, then return to the same selection. A late result for A cannot appear under B. |
| GAP-02 | With a complete in-scope listing, 432 GiB of verified distinct content and 16 GiB of unresolved files at unchanged lengths, show 432–448 GiB of possible file content. Against 500 GB nominal and a 20% reserve, only 400 GB is available before overhead. The projected collection exceeds it even at the low end. An incomplete listing removes any unsupported upper bound. |
| GAP-03 | Select two groups containing 50 GiB and 40 GiB of distinct content with 30 GiB shared. Their union is 60 GiB. If the plan already covers 10 GiB of that union, the net addition is 50 GiB. Clearing marks or cancelling a proposal leaves the plan unchanged. |
| GAP-04 | Complete a 300 GiB plan in a collection with 432 GiB verified distinct and 16 GiB unresolved. The job is complete. The whole-collection goal still shows 132 GiB outside that plan and 16 GiB unresolved. Rejecting one location alone cannot signal deliberate omission while another eligible occurrence remains undecided. Distinguish deliberate omissions from undecided items. Excluded subtrees remain declared even where sizes are unknown. |
| GAP-05 | Simulate loss of A and B together. With 96 GiB seen only on A, 64 GiB only on B and 64 GiB only on the pair, 224 GiB have no known remaining source. An approved plan cannot reduce the observed exposure until the corresponding outputs are verified. No media are detached or marked safe to erase. |
| GAP-06 | Disconnect B after a verified scan. Its content can still match A in the catalogs. Availability of A does not prove a live read of B. Show the separate check times and actual donor. A completed write awaiting reread has no verified archive status. |

### Organizing files

| Requirement | Scenario and expected result |
|---|---|
| GAP-07 | Give a reference folder ten distinct files. In another folder put nine of the ten under different names plus two extras. The content count covers 9 of 10 one way and 9 of 11 the other. The path count is separate. A missing file present on a third drive cannot inflate the chosen pair. |
| GAP-08 | Use the same relative path with different bytes, then two differently named paths with the same bytes and different dates. Show the conflicts before placement. Compare current recorded facts without an edit timeline or an automatic quality check. |
| GAP-09 | Add a source with 20 GiB of new distinct content, 80 GiB already seen elsewhere and 10 GiB of extra local paths. The verified collection grows by 20 GiB. Reordering source tabs leaves that contribution intact. A second path on the same source adds no independent source. |
| GAP-10 | Find files from a date range with one known source and no placement. Switch from file count to distinct bytes, enter a chart segment and verify the resulting list has the same scope. Show unknown dates. Shared groups can contribute to multiple buckets, so the overall total counts them once. |
| GAP-11 | Open All Content with every source offline. A file under four names on three sources occupies one row with four visible origins on expansion. All four names are searchable. Zero-byte markers and unresolved reads never collapse into a single content row. |
| GAP-12 | Tag one occurrence and then its verified content group. The first tag applies only to the selected occurrence, the second to all matching occurrences. Use the group in two collections. A second project using the same catalogs inherits neither tag. No output bytes or source metadata change. |
| GAP-16 | Give A the preferred name and B more complete metadata. Inspect the preferred occurrence and its reason, override one and cancel the batch. The current plan remains unchanged. After confirmation, substituting a verified donor for an unavailable A preserves the approved name and metadata. |

### Execution and inspection

| Requirement | Scenario and expected result |
|---|---|
| GAP-13 | With one source port, plan a file unique to A and one available from A or B. Explain how A can serve both. A different connection order still works. Keep A in use until its remaining CCurate operations finish. Do not equate program inactivity with system eject. |
| GAP-14 | Restore the original 28-path project into a separate work folder when only 27 paths are physically grouped together in the archive. Recover the remaining file through its recorded location elsewhere in the archive. Verify outputs and disclose missing content or metadata. Refuse an archive or source as the work destination and leave existing collisions untouched. |
| GAP-19 | Compare a new catalog with an earlier archive. A renamed match counts as the same verified content. The same name with different bytes remains distinct. An unverified imported mapping cannot prove coverage. Browsing changes no files or placements. |
| GAP-20 | Use A for approved metadata, B or C as equivalent byte suppliers, and D as the only eligible supplier for a different file. D is essential for that file. Losing B leaves C available. Shared bytes are counted once in the plan even if shown against several donors. |
| GAP-21 | Start with two verified archive files. Disconnect the archive before a due check. Show that verification is outstanding and preserve the previous check times. Upon checking, fail one reread and report its path without claiming either a successful full audit or automatic repair. |
| GAP-22 | Export a filtered set larger than the visible list in CSV, JSONL and HTML. Compare the included paths, units, totals and missing evidence with the same on-screen scope. Verify that hidden marks from other tabs stay out. Existing provenance export and import continue to work independently. |

### Explicit launch checks

| Requirement | Scenario and expected result |
|---|---|
| GAP-17 | A resized picture resembles the original and has different bytes. Open Similarity, choose the scope, cancel, then reopen. No work starts until **Run similarity**. After that, show the pair for review without merging records, changing verified totals or treating either file as an interchangeable donor. |
| GAP-18 | Scan files with absent capture dates and conflicting tags. Ordinary metadata and missing fields remain visible. Quality findings appear only after **Run metadata quality** for the chosen scope. Each result names the affected file and the reason. No correction or automatic preference follows. |

Run these last two tests separately. Cover initial, incremental and full scans, folder refresh, reopening a project, reconnecting a source, scheduled integrity checks and cancelling either analysis. Assert zero unrequested starts or automatic resumes. While scanning, no explicit request may be queued for later. If a scan is requested during an analysis, pause that analysis before scanning. Retain valid partial findings, mark incomplete work, invalidate stale results and require explicit continuation with a fresh scope check. Check the same rules from the command line.

## Baseline evidence

[User guide](https://github.com/noderblade/CCurate/blob/bee5084/USER_GUIDE.md) · [CLI](https://github.com/noderblade/CCurate/blob/bee5084/src/main.c) · [Archive semantics](https://github.com/noderblade/CCurate/blob/bee5084/FORMAT.md) · [Regression coverage](https://github.com/noderblade/CCurate/blob/bee5084/TESTING.md) · [Removal cases](https://github.com/noderblade/CCurate/blob/bee5084/tests/removal.py) · [Usage calculations](https://github.com/noderblade/CCurate/blob/bee5084/tests/usage.py) · [Windows limits](https://github.com/noderblade/CCurate/blob/bee5084/docs/WINDOWS_PORT.md)
