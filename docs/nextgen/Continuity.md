# CCurate Nextgen — Continuity of user-facing behavior

This appendix records what users of [CCurate at bee5084](https://github.com/noderblade/CCurate/tree/bee50845f3f2f652d89e62382eb362ad714d96de) must still be able to do. Each row is an acceptance criterion. The project workspace and current-only source catalogs supersede the corresponding legacy interactions. The [action map](Actions.md) records each command, including retired ones. Linux sets the functional baseline. Document any Windows or macOS gap for user review before accepting a reduced capability on that platform.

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
| KEEP-13 | List each current source and path once per verified content group. Page through locations. `Ctrl+H` opens the executed archive’s original paths. An archive record never increases current source counts. Retire the version picker, adjacent observations and four related shortcuts listed in ACT-50 through ACT-53. |
| KEEP-14 | `Ctrl+Tab` switches recent tabs and preserves their state. Open Disk Usage for any source, comparison set or virtual output. Keep offline Rings and Treemap, one to five levels, matching tree colors, seamless rings, drill-down, breadcrumbs, exact totals including tiny segments and reveal in Files. Analysis actions never act on hidden selections. |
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
| KEEP-23 | Replace the mandatory source–destination pair with a named project containing the offline plan and references to portable source catalogs. No physical target is required until Compile. Only Start copy authorizes the initial destination writes. Retire SQLite as the source index and replace engine-specific status counters. |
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

## Baseline evidence

[User guide](https://github.com/noderblade/CCurate/blob/bee5084/USER_GUIDE.md) · [CLI](https://github.com/noderblade/CCurate/blob/bee5084/src/main.c) · [Archive semantics](https://github.com/noderblade/CCurate/blob/bee5084/FORMAT.md) · [Regression coverage](https://github.com/noderblade/CCurate/blob/bee5084/TESTING.md) · [Removal cases](https://github.com/noderblade/CCurate/blob/bee5084/tests/removal.py) · [Usage calculations](https://github.com/noderblade/CCurate/blob/bee5084/tests/usage.py) · [Windows limits](https://github.com/noderblade/CCurate/blob/bee5084/docs/WINDOWS_PORT.md)
