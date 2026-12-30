# CCurate Nextgen — Continuity of user-facing behavior

This appendix records what users of [CCurate at bee5084](https://github.com/noderblade/CCurate/tree/bee50845f3f2f652d89e62382eb362ad714d96de) must still be able to do. Each row is an acceptance criterion. The replacements below take precedence over earlier behavior. Linux sets the functional baseline. Document any Windows or macOS gap for user review before accepting a reduced capability on that platform.

## Browse, inspect and decide

| ID | Acceptance criterion |
|---|---|
| KEEP-01 | Every action has a mouse and keyboard route, contextual help and a visible shortcut where assigned. Keep `F1` help and status legend, `F2` actions, `F9` commands, `Esc` cancel and `F10` save and exit. Cancelling setup leaves the selected folders untouched. |
| KEEP-02 | `Tab` switches file panes. Arrows, Enter, Backspace, Home, End and page keys navigate. Returning to a folder restores the focused child and scroll position. `Space`, Insert and Ctrl-click mark multiple items across pages. Keep `/` name filtering and `Ctrl+G` path navigation. |
| KEEP-03 | Sorting and scrolling cover the entire directory. Keep folders first, stable ties, numeric sizes and counts, status, permissions, name and date sorting. `Ctrl+S` selects sort, `Ctrl+Shift+S` reverses it and `Ctrl+T` switches modified and created dates. Missing creation dates remain distinguishable. |
| KEEP-04 | Retain draggable and resettable pane splits, independent scrollbars, adjustable columns, visible-row auto-fit, saved layouts, square controls, ten themes, installed monospace fonts with fallback and 50–400% scaling. Status remains legible without color. |
| KEEP-05 | Preview and Details identify the active pane, source and path. Menus and lower panels preserve that context. Hover can show transient locations without moving the selection or changing its preview. Keyboard focus exposes the same information. |
| KEEP-06 | `F3` focuses Preview, `Ctrl+D` Details and `Ctrl+X` hex. Keep oriented images, PDF pages, video frames at ten-second steps, audio tags, archive listings without extraction, text, MIME and hex/ASCII. Cancel outdated previews. Report unsupported formats and decoding failures without interrupting other work. |
| KEEP-07 | Double-click or `Ctrl+Enter` opens an available regular file in its default application without elevated privileges. Clearly identify the actual file being opened. An offline entry shows saved information and a reconnect action. |
| KEEP-08 | `Ctrl+P` marks reviewed independently. `F8` rejects a path or subtree and `Shift+F8` restores it. `Ctrl+F` in Curation filters unsecured, eligible entries, including unhandled empty directories. Neither review nor rejection deletes bytes. |

## Scan and understand the collection

| ID | Acceptance criterion |
|---|---|
| KEEP-09 | Include hidden and system names, empty directories, sparse files and arbitrary original filename bytes. Display unreadable bytes reversibly. Record symlink targets without following them. Inventory special objects as metadata only. Report inaccessible metadata separately from content failures. |
| KEEP-10 | Preserve available file permissions, ownership, precise timestamps, ACLs and extended attributes as historical metadata. Distinguish change time from birth time. Access time alone creates no revision. Disclose metadata or extra content that cannot be reproduced before declaring success. |
| KEEP-11 | Keep folder refresh, incremental scan (`Ctrl+R`) and full rehash (`Ctrl+Shift+R`). Publish names during enumeration without a false ETA. Show verification progress within large files, bytes, throughput, ETA, path and errors. Report traversal completeness separately from verified coverage. |
| KEEP-12 | Busy, changing, unreadable and pending files stay visible and retryable. An obsolete hash cannot count as verified. Offline, interrupted or failed listings never imply deletion. Browsing, cancellation and pending work remain available while recursive counts or statistics finish. |
| KEEP-13 | List each source and original path once per content group. Page through locations and versions separately. `Ctrl+Shift+V` shows adjacent metadata differences and changed, unchanged or unknown content. `Ctrl+H` opens retained history and `Ctrl+V` cycles retained versions. Historical paths never inflate current counts. |
| KEEP-14 | `Ctrl+Tab` preserves workspace state. Disk Usage retains offline Rings and Treemap, one to five levels, matching tree colors, seamless rings, drill-down, breadcrumbs, exact totals including tiny segments and reveal in Curation. Analysis actions never act on hidden selections. |
| KEEP-15 | In each scope, logical bytes equal distinct verified bytes plus repeated verified bytes plus unverified bytes. Recompute distinct totals across siblings. Show all versus eligible entries, exact byte counts, incomplete coverage and independently handled zero-byte files. `Ctrl+B` exposes the balance. |

## Execute, audit and recover

| ID | Acceptance criterion |
|---|---|
| KEEP-16 | Sources remain read-only. Prevent path escapes, self-inclusion, silent overwrites and name collisions. Check source freshness and SHA-512 during copying and independently reread the destination. A planned entry never implies a verified copy. |
| KEEP-17 | Inspect actual destination files, including unindexed ones. Show last verification, provenance and linked original names. `Ctrl+A` audits and `Ctrl+E` locates moved content. Renaming a destination folder updates descendant mappings without rewriting history. |
| KEEP-18 | Reserve `Ctrl+Delete` for one indexed physical copy. Default to Cancel. Require fresh verification of both destination and an accessible matching source. Protect archive-only versions. Detach affected mappings after removal, preserve history and permit recopy. |
| KEEP-19 | After interruption preserve completed work, identify unfinished items and verify uncertain outputs. Recover staged removals without continuing deletion. Preserve both files on a recovery collision. Explain conflicting writers and allow retry without resetting the session. |
| KEEP-20 | `Ctrl+L` opens Activity with severity filtering, follow control and persistent diagnostics. Record time, operation, paths, errors and recovery. Keep logs readable for large scans. Show relevant catalog, plan and index sizes, job progress and available destination space when known. |
| KEEP-21 | Keep standalone archive browsing and readable JSONL export of retained versions, original paths, metadata, mappings and placement events. Import into an empty archive only. Mark imported copies unchecked until audited. Failed exports preserve the last complete export. |
| KEEP-22 | Keep a headless CLI for scan, refresh, list, info, history, decisions, balance, planning, approved execution, destination management, audit, reconciliation, import and export. Preserve explicit removal confirmation and meaningful failure status. |

## Superseded behavior

| ID | Replacement |
|---|---|
| KEEP-23 | Replace the mandatory source–destination pair and destination-owned inventory with portable source catalogs and a separate offline plan. No destination is required until execution. Retire SQLite as the source index and replace engine-specific status counters. |
| KEEP-24 | Retire filesystem-specific identity, inode and device numbers as persistent matching and revision criteria. A mount path change alone never changes file history or decisions. A catalog identity must remain distinguishable from the current mount location. |
| KEEP-25 | In planning, `F5` adds from right to left, `Ctrl+F5` includes the complete eligible tree, `F6` moves or renames and `F7` creates a folder. These actions change only the plan. A rescan cannot silently expand approved work. |
| KEEP-26 | Distinguish scan exclusions, rejection, removal from a plan and physical removal. Exclusion purges indexed entries and retains the rule. Show affected plans and flag unresolved references. Preserve already executed provenance. |
| KEEP-27 | Keep exactly one physical output per nonempty verified content across the archive. Show planned physical paths separately from historical names. Repeated additions reveal or relocate the same placement. Warn when a complete historical tree will have fewer physical files. |

## Baseline evidence

[User guide](https://github.com/noderblade/CCurate/blob/bee5084/USER_GUIDE.md) · [CLI](https://github.com/noderblade/CCurate/blob/bee5084/src/main.c) · [Archive semantics](https://github.com/noderblade/CCurate/blob/bee5084/FORMAT.md) · [Regression coverage](https://github.com/noderblade/CCurate/blob/bee5084/TESTING.md) · [Removal cases](https://github.com/noderblade/CCurate/blob/bee5084/tests/removal.py) · [Usage calculations](https://github.com/noderblade/CCurate/blob/bee5084/tests/usage.py) · [Windows limits](https://github.com/noderblade/CCurate/blob/bee5084/docs/WINDOWS_PORT.md)
