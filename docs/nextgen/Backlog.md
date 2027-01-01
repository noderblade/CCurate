# GUI reports after the Linux scope freeze

Reported 1 January 2027. The six changes below are implemented in the Linux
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

**Acceptance** · Separate discovery, completed files, total files and overall
percentage from the current file path, size, bytes read, throughput and ETA.
Keep the fields in place as their values change. Use an unknown total when
discovery is incomplete. Distinguish inventory checks from publication.

**Checks** · `tests/catalog.c` and `tests/scan_meter.h` cover counting,
unknown totals and the two progress bars. [Scan details](Refresh.md) explain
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
`tests/folder_scroll.h` exercises multiple batches in Project Explorer,
Files and Virtual output. Analytical tables retain their page controls.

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
