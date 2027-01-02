# GUI reports after the Linux scope freeze

Reported 1–2 January 2027. The changes below are implemented in the Linux
GTK workspace. Software checks use disposable data and virtual displays.
Physical input devices, monitors and other operating systems have their own
qualification work.

## GUI-01 · Shortcuts list height in Appearance

**Reported** · A tall window showed only three shortcuts at a time.

**Acceptance** · Give the list the remaining height beneath its controls.
Grow and shrink with the window. Keep filtering, keyboard rebinding, reset
and the final row accessible.

**Checks** · `tests/shortcuts_ui.h` covers the expandable list and controls.
With `CC_TEST_RESIZE=1`, resizing the window from 610 to 950 logical pixels
and back changed the list from 195 to 535 and back to 195 on Linux. The
last selected command retained focus and stayed visible. At 125% text
scale, both End and wheel scrolling reached Open archive. Exact heights
depend on the font and theme. The contrast check includes both selected
and unselected shortcuts.

Run the geometry checks on an isolated X11 display without a window manager.

~~~sh
CC_TEST_RESIZE=1 xvfb-run -a -s '-screen 0 1600x1080x24' make check-desktop-jobs
~~~

## GUI-02 · Overall and current file progress

**Reported** · The scan displayed a single moving line with a file ETA.
It did not show how much of the source had been processed.

**Acceptance** · Show file counts, logical byte totals, both percentages and a
scan ETA. Under the current file path, show size and read amount, then speed
and file ETA on a separate row. Keep the fields in place as values change.
Leave unavailable totals blank. Distinguish inventory checks from publication.

**Checks** · `tests/catalog.c` and `tests/scan_meter.h` cover counting, changed
sizes, reused and locked files, hard links, retries, unknown totals, ETAs and
meter layout. [Scan details](Refresh.md) explain the three progress bars and
the cost of looking ahead through directory entries.

## GUI-03 · Optional exclusions

**Reported** · Adding a source required reviewing exclusions even when
there were none. Editing paths required working in a text block.

**Acceptance** · A valid source and catalog can start scanning directly.
Add a path by typing or browsing for a file or directory. Use plus and
minus controls to edit the list. Reject entries outside the source.

**Checks** · `tests/scan_attempts.h` covers direct starts, editing the list,
validation and retry. See [Adding a source](Workspace.md).

## GUI-04 · Continuous folder selection

**Reported** · The folder chooser required explicit page changes.

**Acceptance** · Scroll a single list of folders, including hidden directories.
Use the same chooser for exclusions with files enabled. Keep path entry and
keyboard selection. Continue browsing long catalog directories by scrolling.

**Checks** · `tests/archive_checks.h` reaches the end of a 311-entry chooser.
`tests/folder_scroll.h` exercises multiple batches in Files and Virtual
output. Source navigation from Project Explorer is covered under GUI-10. See GUI-07 and GUI-08 for result lists.

## GUI-05 · Active scans in Sources

**Reported** · A source appeared only after completion. Closing the Scan
tab made it difficult to find the running job again.

**Acceptance** · Show a live row when the job starts. Reopen its tab from
Sources without restarting the scan. Separate concurrent jobs. Keep stopped
or failed attempts available to retry. Replace the temporary row with one
catalog entry after publication. Refreshing an existing source preserves
access to the last published revision.

**Checks** · `tests/scan_attempts.h` exercises concurrent jobs, closing and
reopening tabs, stop, retry and publication. In a separate X11 exercise,
a scan of 24 sparse files of 256 MiB each started directly. After Ctrl+W,
the source kept updating. Clicking its name reopened the same job with the
percentage first and the count beside it, without shifting Explorer sideways.
One catalog replaced the running entry. See [Scan lifecycle](Refresh.md).

## GUI-06 · Fixed status bar

**Reported** · A long status message turned the bottom bar into a scrollable
strip.

**Acceptance** · Keep one row at a fixed height for the chosen text scale.
Fit the window width without scrollbars or wrapping. Ellipsize overflowing
text. Make the full message available on hover.

**Checks** · `tests/shortcuts_ui.h` checks the bar's parent and single-line
layout. With `CC_TEST_RESIZE=1`, a 4,096-character message was ellipsized,
the tooltip retained all characters and the bar stayed 34 logical pixels
high at the tested default scale.

## GUI-07 · Stable Disk Usage measurements

**Reported** · Moving to the next set of rows changed the chart's size
context while looking at the same directory.

**Acceptance** · Scroll to any entry without changing the folder, filters,
sort, chart or denominator for size and count shares. Keep smaller entries
accessible individually even when the chart combines them into a single
segment. Restore the scroll position on return from a subfolder.

**Checks** · `tests/usage_scroll.h` traverses 460 entries, verifies the same
canvas and scope totals and checks the final file's share before exercising
folder history. `tests/usage_group_scroll.h` covers grouped results.
`tests/usage_index.h` compares the underlying index with bounded engine reads.

## GUI-08 · Continuous navigation throughout the desktop

**Reported** · Files and other views required numbered results or explicit
previous and next commands.

**Acceptance** · Scroll through all rows. Keep ordering, marks and the
active scope across reads. Make the full result reachable without a manual
load command. Invert visible rows separately from marking the full filter.
Preserve direct byte seeks, PDF document navigation and video frame controls.

**Checks** · `tests/folder_scroll.h` exercises both ends of Files, Find and
Virtual output. `tests/desktop_jobs.c` exercises long review, archive and
analysis lists. `tests/wide_comparison.py` covers both axes of a 70-source
matrix. `tests/statistics_ui.h` covers contributors and known locations.
The command line retains offsets and limits for scripts.

### Folder history

Files lists the direct children of the open folder. The total path count
of the source does not determine the scrollbar range. Disk Usage can
aggregate descendants without flattening the Files view.

A Linux GTK exercise used a synthetic offline tree of 17,000,000 files in
34,187 directories. The four successive views contained 17 collections,
10 years, 200 rolls and 500 files. Navigating back and forward restored
the selected child, marks and the saved scroll offsets in both long lists.
The regression in `tests/folder_scroll.h` checks the same return path
between a parent with 460 children and an empty child folder.

### Extreme single-folder regression

GTK lost pixel precision when a single directory needed hundreds of millions
of logical pixels. The desktop now reserves full height for visible and
neighboring rows, compresses the unused space and compensates for that
difference when the mounted range moves.

The Linux GTK check used one synthetic offline folder with 1,000,000
entries and another with 17,000,000. At 100%, 200% and 400% text scale,
it moved the scrollbar to the end, middle, 0.8% and back to the middle.
It dragged away again during an adjacent read, then returned to the end
and start. It checked button bounds in the viewport, retained the first
mark and limited mounted rows to 300. A repeat with the 17-million-entry
folder on 2 January used batches of 50 and verified a limit of 150 mounted
rows. Mapping the full GTK adjustment range to file ranks keeps the middle
file in view even with padding and a horizontal scrollbar. These checks use
a virtual display.

To repeat the larger run with an existing build and an X server, use

```sh
make all out/catalog-scale out/desktop-jobs
CC_WORKSPACE_ROWS=17000000 python3 tests/desktop_jobs.py out --large-folder-only
```

Omit `CC_WORKSPACE_ROWS` for the one-million-entry run.

## GUI-09 · Desktop scrolling and inspector memory

**Reported** · Scrolling past an edge painted a box across the list. Long
inspection sessions retained the widgets for all the locations and bytes
visited so far.

**Acceptance** · End scrolling cleanly at each edge. Keep scrollbar thumbs
in their own gutters. Preserve native keyboard, wheel and touchpad scrolling.
Recycle offscreen rows and preserve the ability to jump back through the
same result. Checking the destination once should give a stable order while
scrolling. Refreshing or acting on that evidence must revalidate it.

**Checks** · The shared GTK scroll frame disables kinetic gestures and
overlay scrollbars. The application theme clears the GTK overshoot and
undershoot nodes. The Shortcuts regression checks both settings and both
CSS selectors. The inspector regression scrolls through 731 locations and
an 8 MiB file with a three-byte final block in both directions. Statistics,
placement evidence and diagnostic results also recycle rows. A checked
Files test changes 101 destination files during navigation and checks the
difference after refresh. Physical input testing remains separate.

## GUI-10 · Open sources in Files

**Reported** · Project Explorer duplicated folder browsing inside the sidebar.

**Acceptance** · Open the catalog root in Files with a single click or Enter.
Keep nested folders in that tab and preserve navigation history. Allow
statistics to be toggled independently and keep source actions accessible.

**Checks** · The GTK workspace tests cover entering a source, returning to a
previous folder, toggling statistics and reaching source actions. The X11
navigation test opens the context menu with Shift+F10, returns focus with
Escape and enters Files at 150% scale.

## GUI-11 · Separate scrollbar preferences

**Reported** · Narrow file scrollbars were difficult to grab. Explorer and
other panels need their own width and visibility settings.

**Acceptance** · Provide two independent controls in Appearance for each
category. Allow widths of 8–36 px, preview the actual thumb and track
sizes, and optionally keep vertical bars visible. Preserve horizontal
scrolling on overflow. Cancel restores both categories.

**Checks** · `tests/scrollbars.h` checks mapped GTK widgets, including
the default 16 px and 12 px tracks, both limits, visibility, remapping,
Escape and Apply. Appearance import tests cover older exports and reject
partial settings or invalid values.

## GUI-12 · Scrollbar choice follows the current list

**Acceptance** · A tab that switches from settings to file results must
apply the file preferences immediately and restore the panel preferences
when it returns to the form. Changing one category must leave the other
one alone.

**Linux behavior** · Files, Find, Virtual output, Disk Usage rows, folder
comparison, original selection, file details, preview, archive entries,
file locations, folder pickers and exclusion paths use the file track.
So do tag and collection members, pending file retries, analysis paths
and findings, coverage evidence, source dependencies and loss reports,
scheduled check results, copy queues and evidence, requested paths and
restore mappings. Project Explorer, settings, job history and ordinary
forms use the panel track. The outer wrappers of Appearance, Disk Usage
and Commands show a track only on overflow to avoid a second permanent
gutter beside their inner list.

## GUI-13 · Bounded result widgets

**Acceptance** · Scrolling in either direction must work after older
records leave the widget tree. Preserve the active query and explicit
selections. Scrolling must never run an action such as verifying an
archive a second time.

**Linux behavior** · Files, Find and Virtual output have indexed windows.
Disk Usage uses a GTK list view. Auxiliary lists keep up to three batches
of record widgets. Short results fit in a single batch.

- Known counts allow direct seeks in locations, placement evidence,
  diagnostics, statistics, exact combinations, ranked or compared folders,
  original choices, coverage, dependencies, scheduled outcomes, copy and
  review plans, requested paths, job history and archive names. Archive
  names are grouped in blocks of 100 with explicit verification per block.
  Returning to an evicted block reloads names only.
- Membership, pending retries and analysis results without a total extend
  the scroll range as more rows arrive. The same query supports going back.
- Inventory, source loss and restore reports retain a byte offset per
  visited batch in the original result file. Returning to an earlier
  range seeks in that file. Selection keys, editable requests and report
  data have lifetimes independent of the visible widgets.

**Windows reader** · Catalog folders, search, repeated files, issues,
locations, project and ledger rows, draft choices, recorded and live
comparisons, overlap combinations and cross-catalog matches also recycle
GTK rows. The live comparison keeps the bytes returned by its one check
and a position per 100 entries. Scrolling never opens the archive again.
The scan scope tree and Disk Usage use GTK list views. Their models
retain visited names and result strings, independently of the bounded
set of row widgets. Collapsed folders preserve exclusions.

**Checks** · `tests/auxiliary_rows.h` traverses 733 variable-height rows
in both directions with known and growing totals and checks a maximum of
96 mounted records for batches of 32. `tests/archive_checks.h` drives a
restore list across batch boundaries and checks the 150-record bound.
`tests/windows_gui.c` follows the reader through folders, live and
recorded comparison results and cross-catalog searches. The POSIX
bridge feeds synthetic directory records to the Windows scan controls.

## GUI-14 · Unobstructed list edges

**Reported** · Scrolling past the first row painted a block over the list.
The same shape covered the first visible rows after scrolling down.

**Acceptance** · Rows stay readable at either limit and between them.
Wheeling at a boundary leaves the list there. Suppress edge decorations
without hiding rows or adding an inset to the content.

**Implementation and checks** · The application toolbar has its own CSS
class. GTK also uses the class `top` for the edges of scrolling widgets.
The previous toolbar style overrode their transparent background.
`tests/scrollbars.h` checks the rendered pixels of a mapped scrolling
surface and the adjustments at the limits.

## GUI-15 · Column headings remain in view

**Acceptance** · A vertical movement or a change of the loaded row range
leaves the column names above the body. Horizontal movement keeps each
heading over its values. Sorting and resizing still use the same controls.

**Linux behavior** · Files, Find, Virtual output and Disk Usage separate
the header from the scrolling rows. The source inventory and comparison
matrix use the same approach inside their tables. In a long dashboard,
scrolling the entire dashboard can move a table out of view. A table's
header belongs to that table.

**Checks** · `tests/folder_scroll.h` checks geometry across changes of
range and horizontal movement. The desktop scenarios exercise opening,
sorting, marking, column changes and reopening a project.

## GUI-16 · Bulk review beyond the visible rows

**Acceptance** · A retry selection survives scrolling in both directions.
A large manual analysis can be reviewed, started and resumed without a
fixed aggregate byte or field limit. Cancellation cannot publish a
partial selection.

**Checks** · `tests/retry_selection.h` and `tests/retry_stream.py` cover
the desktop and CLI paths. `tests/manual_resume.h` and `tests/media.py`
exercise anonymous input, checkpoint recovery and rejection of truncated
or changed input. Temporary space and available memory still matter.

## GUI-17 · Keyboard and pointer actions on focused paths

**Acceptance** · Open a row menu by keyboard or pointer, move between
enabled actions and return focus when closing. Operate on the chosen
path without silently changing the existing marks. Check the reviewed
revision again before an action changes the project.

**Checks** · See [Actions](Actions.md) for the controls.
`tests/actions_ui.h` and `tests/archive_checks.h` exercise the callbacks.

## GUI-18 · Browse while scanning

**Reported** · A new disk scan prevented other file lists from loading
further rows. A read-only folder check also waited for the project writer.

**Acceptance** · Browse the last published catalogs in either direction
during inventory. Preserve marks and keep the new source out of results
until publication. Allow a live check and one ordinary refresh on an
existing source under the same project guard. Reject conflicting changes.

**Checks** · `tests/scan_browse.h` holds an actual new scan at the inventory
boundary, scrolls an offline directory, Find, Virtual output and Disk Usage,
then checks and updates a second source. It verifies both publications.
`tests/session.c` exercises two overlapping inventories, the external writer
lock and stale, cancelled and successful direct-child checks.

## GUI-19 · Remove a source from the current project

**Reported** · Source removal was hard to find and the command opened
a read-only view.

**Acceptance** · Open a review from the source menu, Details, Scan or the
command palette. Identify the exact source, block dependent placements,
explain irreversible changes to decisions and history, and require confirmation.
Keep the shared catalog, source files, other projects and archive records.

**Checks** · `tests/remove_source.h` and `tests/remove_source.py` cover
cancellation, dependency review, shared catalogs and missing catalogs.

## GUI-20 · JPEG previews and failure diagnostics

**Reported** · A failed image preview displayed a generic page or frame error.

**Acceptance** · Recognize JPEG before container heuristics. Decode inside the
existing helper isolation boundary. Show selectable diagnostic details for
failed checks, startup errors, malformed replies and decoder failures.
Ignore replies for superseded selections.

**Checks** · `tests/media.py` uses real JPEG bytes, including misleading
container markers. `tests/preview_ui.h` checks GTK rendering, malformed JPEG
diagnostics, a missing helper and replacement of a pending preview.

## GUI-21 · File checksums

**Reported** · The full content checksum was difficult to find and copy.

**Acceptance** · Show the exact indexed SHA-512 directly in Details, Preview
and file Statistics. Preserve all 128 digits when wrapping or copying.
Distinguish archive evidence and explain absent checksums.

**Checks** · `tests/checksum_ui.h` exercises clipboard contents, offline
selection and unavailable evidence. The archive path also has session and
GTK coverage.

## GUI-22 · Image and PDF previews under Linux isolation

**Reported** · JPEG and PDF hit signal 24. A readable PNG had no recognized
loader. The previous JPEG fix in GUI-20 covered input only.

**Reproduction** · On an isolated Linux test stack with Arch GdkPixbuf
2.44.8 and glycin 2.2.6, the old helper decoded a 16 × 8 JPEG and a PDF page
but reached the CPU limit in the shared PNG saver. PNG input also failed.
These were generated fixtures. The original user files were unavailable.

**Acceptance** · Decode JPEG and PNG directly and encode every preview
inside the helper. Preserve the Linux filter and time limits. Identify the
active stage on timeout. A late reply cannot replace another selection.
Closing and restoring a pending preview must leave a usable panel.

**Checks** · `tests/preview_fallback.py` runs the real helper with a disabled
pixbuf probe and a forbidden pixbuf saver. `tests/media.py` covers interlacing,
alpha, palette, 16-bit input, orientation, damage, dimensions and deadlines.
`tests/preview_ui.h` checks texture pixels for JPEG, PNG and two PDF pages,
invalid input, superseded requests and reopening a pending tab.

## GUI-23 · Column allocation and delayed keyboard navigation

**Reproduction** · At minimum column widths, the final heading could be
220 pixels away from its cell. Pressing End and switching views or applying
a new filter before the last batch arrived could select the old target.

**Acceptance** · Align all eight headings with their cells at the horizontal
limit, including Compact and scaled layouts. Apply delayed selection and
focus only to the same active view and query.

**Checks** · `tests/inspector_scroll.h` measures actual GTK allocations in
Files and Find and changes the active tab and filter during a pending seek.
`tests/checksum_ui.h` checks long metadata in narrow panels.

## GUI-24 · Independent checks in Scan and Preview

**Reproduction** · Fetching another pending-file batch could supersede
an exclusion impact check. Reading archive evidence while resolving a
live file could leave its preview waiting indefinitely.

**Acceptance** · Independent requests can complete in either order. The
review belongs to its current source, exact path bytes and revision. A
selected raw path remains distinct from text that resembles its escapes.

**Checks** · `tests/exclusion_review.h` and `tests/exclusion_review.py` cover
stale reviews, linked projects, the picker and a competing read.
`tests/inspector_scroll.h` exercises archive evidence during a live lookup.

## GUI-25 · Large decisions and original choices

**Reproduction** · Collections mounted all label widgets at once. A long
run of folders or empty files could hide the remaining choices of original.

**Acceptance** · Scroll both ways in a bounded window. Keep raw addresses,
review state and selected originals across row eviction. Discard old results
after a tab closes or its subject changes.

**Checks** · `tests/decision_pages.py` exercises 311 labels, 322 offline
members and two similar names. `tests/origins.py` covers skipped entries,
aliases, checked choices, stale actions and undo.

## GUI-26 · Visible selection and command context

**Reproduction** · Mark a result, keep its row loaded and scroll it just
above the viewport. A mounted row could be counted as visible and receive
a command. Opening the row menu could leave the following inspector on a
different file. Resetting column widths could discard unfinished edits.

**Acceptance** · At one visible pixel the row counts. At zero visible
pixels it does not. Keep visible only preserves exact visible path identities
and excludes items in adjacent buffers. The menu, inspector and keyboard
share the same file. A pinned inspector stays put. Reset leaves focus,
query, folder filter and destination intact.

**Checks** · `tests/selection_ui.h`, `tests/actions_ui.h` and
`tests/shortcuts_ui.h` cover scrolled rows, virtual selections with
exceptions, the command palette and a pinned preview.

## GUI-27 · Names, conflict corrections and empty files

**Reproduction** · Review a tab, a literal escape sequence, a space and
a non-UTF-8 byte in names, then select an output with a conflicting path.
Open a report containing empty files. Display conversion could obscure
the original bytes or omit the empty-file count.

**Acceptance** · Keep each source UUID and original byte string separate
from its label. Correct only the proposed output, then review again.
Preserve the previous project on failure. Show empty files separately
from content groups and use the same scope in preview and export.

**Checks** · `tests/review_paths_ui.h`, `tests/review_paths.py`,
`tests/review_reply.h` and `tests/placements_reply.h` exercise these paths.

## GUI-28 · Archive lifetime and concurrent views

**Reproduction** · Open an archive, check a restore destination, close
the tab and undo the close. Compare the archive while another view reads
its contents. A retained tab could keep the checked directory open. The
indexed comparison omitted source paths for new content.

**Acceptance** · Release live resources on close. Undo reconstructs the
view and requires a fresh check for a write. One read may finish or be
discarded independently of another. Preserve new source names and reject
stale review actions. The archive ledger remains unchanged throughout.

**Checks** · `tests/archive_lifecycle.py`, `tests/archive_lifecycle.h`
and `tests/maintenance_reply.h` include an extra source file, raw names,
comparison, restore review, scheduling and audit details.

## GUI-29 · Original priorities and wide comparisons

**Reproduction** · Configure five to eight ranking rules in GTK or open
Overview for more than 128 catalogs. The priority controls exposed fewer
rules than the engine. A compact overview dropped copy distributions.

**Acceptance** · Rank by up to eight distinct rules. Retain the previous
order on invalid input. Show source and path multiplicity separately.
Request a matrix for the same scope without altering another comparison
tab. Incomplete coverage cannot establish exact exclusivity. Keep the
first source link in its existing position above the copy distribution.

**Checks** · `tests/origins_ui.h`, `tests/rank_window.py`,
`tests/wide_comparison.py` and `tests/next_gui_e2e.py`.

## GUI-30 · Source focus and selection across groups

**Reproduction** · Leave one source open, then focus a different source
in Explorer without activating it. Open Actions, or press a scan shortcut.
The previous tab could receive the command. In a split tab, select all
520 matching paths, omit two and undo the split. The tab could disappear
and the palette could report zero marks.

**Acceptance** · Bind source commands to the focused Explorer UUID and
validate the link again on activation. Do not start a scan of the old
tab. Preserve the marked split on Undo. Both palettes display 518 marks
and resolve the source of a Preview or Details tab independently.

**Checks** · `tests/actions_ui.h`, `tests/selection_ui.h`.

## GUI-31 · Disk Usage shortcuts after inline expansion and grouping

**Reproduction** · Expand a source inside the project tree, choose a file,
close Preview and press F3. The combined root did not identify its source.
Grouping also bypassed chart and location shortcuts.

**Acceptance** · Reveal the file in the contributing source. R and T
switch a prepared grouped chart without refetching it. Use both location
shortcuts on a member. Clear the member identity when returning to groups.

**Checks** · `tests/usage_group_scroll.h` and `tests/usage_scroll.h`.

## GUI-32 · Archived pages and changes during PDF rendering

**Reproduction** · Open a verified archived PDF on page two in another
application. The reconstructed preview panel was empty, even when launch
failed. A separate reader could also return pixels from a PDF changed
during rendering.

**Acceptance** · Reverify the copy before each launch. Keep page two and
its controls available on success and on a launch error. Reject results
after an in-place change or a replacement of the input path.

**Checks** · `tests/archive_lifecycle.py` and `tests/archive_lifecycle.h`
exercise both launch results and check the archive ledger. The Linux
renderer test in `tests/preview_fallback.py` applies both changes after
Poppler paints a page, before the helper publishes a reply.
