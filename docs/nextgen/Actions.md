# CCurate Nextgen — Action and shortcut map

This is a review of the proposed project workspace. The 89 entries in the [original action menu](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_menu.c#L30) keep their original names, order and shortcut labels in this appendix. A dash means no shortcut was assigned. The last column describes the new interaction. Four retired version commands appear only for traceability. The project controls below are new.

## Working in a project

First launch opens **Home**. Create a named project, open an existing one or inspect an archive. Opening an earlier CCurate session starts with a read-only review. Later launches restore the last project and its layout. Home remains available on demand. A missing catalog offers **Locate** and **Continue without it**. A pending transfer opens paused.

**Project Explorer** shows the project name, its sources, comparisons, virtual output, jobs and any physical archive. Expand a source to see its scan status, local repetition, overlap with other sources and remaining decisions. Open **Files**, **Scan**, **Details** or **Disk Usage** from that source. The virtual output has its own files and usage views before a physical target exists.

**Find** (`Ctrl+K`) searches the chosen catalogs. **Actions** (`F2`) searches commands. `F9` starts in command mode. Each result names the scope, shortcut, effect and reason if unavailable. **Help** (`F1`), **Appearance**, **Balance** (`Ctrl+B`) and **Activity** (`Ctrl+L`) remain available throughout.

The focused view owns its commands. Show the project name, focused tab, short source label, readable name, view type and path. Highlight the matching tree node. Keep the scope of any comparison visible. Text editors keep normal editing keys. Escape closes an open control first. Escape cannot cancel a hidden job.

## New project controls

| Control | Expected result |
|---|---|
| Project → New, Open, Recent, Save | Save the project name, notes, linked catalogs, decisions, comparison selections, virtual output, approvals, work in progress and workspace state. File sorting keeps `Ctrl+S` while a file list has focus. |
| Explorer → Sources → Add source | Choose the mounted root, name, comment, catalog file and exclusions. Start scan opens the new source's own Scan tab. Adding another source leaves the first tab and task intact. |
| Explorer → Sources → Add source → Open catalog | Attach a saved catalog and open its Scan tab with the last result. No scan starts. Reopening the same catalog focuses its entry without increasing the source count. |
| Explorer → Source → Open to the side | Open another view of this source beside the current one. Reopening a normal tab reveals its existing group. A deliberate split gives each view independent navigation. |
| Tab → Move, Split, Pin, Close | Drop on a group to stack tabs or on an edge to split left, right, above or below. Show the proposed placement before release. Maximize and restore any group. Offer the same destinations from the keyboard. Closing a tab leaves data and jobs intact. |
| Layout → Save layout, Restore layout | Curation, Output left and Side by side are starting layouts. Adjust, save and recall group positions, sizes, tab order, active tabs and inspector pins. Keep the current files, scope and output path when switching layouts. Offer Reset and Undo layout change. |
| Group → Lock, Float, Return to main window | A locked group accepts only tabs explicitly placed there. A floating group keeps its tabs, source labels and focus. Reopening on a single display brings all groups back on screen while preserving the saved multi-display layout. |
| Explorer → Show sizes, counts or both | Apply this choice to every expanded source. Local repeats count extra verified paths. Shared counts distinct groups on another project source. Open the contributing rows from either value. |
| Preview or Details → Follow or Pin | Follow the focused file or keep a named path visible while navigating elsewhere. Show the bound source and path even if the drive disconnects. Pinning does not preserve old bytes. |
| Virtual output → Use this folder for F5 | Pin one path for the project. Display it beside Add to plan, including when its tab is hidden. Browsing a second output view does not change it. Ask for a replacement if the path becomes invalid. |
| Explorer → Source → Statistics | Open the contributing files for repeated paths on this source, distinct content shared elsewhere in this project, or content seen only here. Show verification gaps. Opening a subset comparison leaves the project figures unchanged. |
| Compare → Graph, Matrix, Exact sets | Keep the same scope in all three views. A line between two sources represents distinct verified bytes common to both. Filter by weight, focus one node or use the keyboard pair list. Open the line or corresponding cell for the files, directional coverage and exact breakdown. |
| Compare → Copies by count | Switch between the number of sources and the number of paths. Open an exact count or a minimum count. Display groups and distinct bytes once per qualifying content. Unverified items remain separate. |
| Explorer → Source → Remove from project | Preview affected references. Remove only the project link. Other projects, the catalog file, original files and completed archive records stay intact. |

## From browsing to execution

**Add to plan** uses the focused source or comparison tab's selection and the pinned result folder. Other groups keep their marks. Simple additions leave focus in place. A collision, batch or unset folder opens a placement review with a route back. For identical nonempty bytes show **Keep location**, **Move planned file** and **Reveal**. Empty files keep separate placements.

**Validate** opens unresolved choices. **Approve plan** fixes the reviewed result. **Compile** selects and checks the physical target without writing. Only **Start copy** begins execution. Jobs shows verified outputs, waiting sources and remaining bytes. Archive management is a separate, explicitly labelled context for existing physical files.

A stable change found during a scan or live copy check replaces the source entry in place. Update every affected tab and comparison. If it changes the proposed result or its approved origins, stop those placements for review. A verified alternate can satisfy an unchanged approved item. Never silently substitute changed bytes or metadata. Unstable reads require retry. Past source states are unavailable. Completed archive records still document the actual transfer.

## Files and decisions

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-01 | Open in default application | `Ctrl+Enter` | Inspector → Open original or Open archived copy. Identify the exact live file and warn that the external app can edit it. If offline, offer Locate source. |
| ACT-02 | Copy to destination | `F5` | Files or Compare → Add to plan. Display the pinned virtual path in the active view. Reordering tabs or moving groups cannot change the path. No physical files are written. |
| ACT-03 | Keep complete directory | `Ctrl+F5` | Files → Add complete tree. Include eligible folders and empty markers. Count physical outputs, names stored elsewhere and omissions separately. |
| ACT-04 | Move / rename destination | `F6` | Virtual output → Move or rename changes the plan only. Explicit Archive → Manage files can move a real output. Show both paths and every affected link before applying. |
| ACT-05 | New destination directory | `F7` | Virtual output → New folder creates a virtual folder inline. Archive → Manage files → New folder explicitly creates a real one. Keep invalid text editable. |
| ACT-06 | Reject source entry | `F8` | Files → Reject. Apply to the chosen occurrences or subtree in this project. Keep the catalog entries and source files. |
| ACT-07 | Restore rejected entry | `Shift+F8` | Files → Restore. Return rejected occurrences to eligibility without automatically adding them to the plan. |
| ACT-08 | Save session and exit | `F10` | Project → Save and exit. Preserve the active project, views, preferences and resumable work. Explain any unfinished job before closing. |
| ACT-09 | Remove destination copy | `Ctrl+Delete` | Archive → Manage files → Remove verified copy. One indexed file only. Show linked paths, default to Cancel and require fresh verification of both the target and an accessible matching source. |

## Scan, verify and export

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-10 | Refresh this folder | `F9` → `refresh` | Files → Refresh this folder, also available on the current source breadcrumb. Check immediate children without expanding an approved plan. |
| ACT-11 | Scan entire source | `Ctrl+R` | Source → Scan → Update catalog. Show the named source and its saved exclusions in its own tab. Reuse unchanged verified data and retry unresolved entries. |
| ACT-12 | Full SHA-512 rescan | `Ctrl+Shift+R` | Source → Scan → Verify all content. Reread eligible files, replace confirmed changes in place and flag affected placements. Never retain superseded source records. |
| ACT-13 | Audit destination | `Ctrl+A` | Archive → Verify → Audit. Reread actual archived files and report changed, missing and unreadable content. Never reassign this key to Select all. |
| ACT-14 | Find relocated copies | `Ctrl+E` | Archive → Verify → Find relocated copies. Show missing mappings, verified candidates and unresolved matches. Preserve the recorded origins. |
| ACT-15 | Export archive JSONL | `F9` → `export` | Archive → Provenance → Export JSONL. Include executed placements, known original names, paths, metadata, actual read source and verification. Show the completed export location. |
| ACT-16 | Cancel current operation | `Esc` | Jobs → Selected task → Cancel. Escape closes an open editor or overlay first. Only the visible active operation can be cancelled. State which completed results remain. |

## Browse and monitor

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-17 | Source / archive history | `Ctrl+H` | Files ↔ Archive → Original paths. Open the executed archive’s original tree and return to the same source tab. If none is open, offer Open archive. |
| ACT-18 | Show unsecured only | `Ctrl+F` | Files → Unsecured only. Include eligible empty directories, omit rejected paths and keep planned entries visible until verified on the destination. |
| ACT-19 | Filter names | `/` | File list → Filter this folder. Edit in the pane header. Search every page of the directory, keeping the global search scope unchanged. |
| ACT-20 | Clear name filter | — | File list → Clear filter. Restore the full directory and keep the focused path when possible. |
| ACT-21 | Go to directory | `Ctrl+G` | File list → Editable breadcrumb. Enter a relative path or clear it for the root. Keep an invalid path in place for correction. |
| ACT-22 | Open selected directory | `Enter` | File list → Open folder. On a regular file focus Preview. Show the active source, plan or archive in the breadcrumb. |
| ACT-23 | Parent directory | `Backspace` | File list → Parent. Restore the child just left, its page and scroll position. |
| ACT-24 | Sort by name | `Ctrl+F3` | File list → Name header → Ascending. Keep folders first and retain focus by path. |
| ACT-25 | Sort by size | `Ctrl+F6` | File list → Size header → Descending. Use logical file lengths throughout the directory. |
| ACT-26 | Previous list page | `Ctrl+PgUp` | File list → Previous page. Preserve marks and show the visible range within all results. |
| ACT-27 | Next list page | `Ctrl+PgDn` | File list → Next page. Preserve marks and make the last partial page reachable. |
| ACT-28 | Modified / created date | `Ctrl+T` | File list → Date header → Modified or Created. Keep the sort aligned with the displayed date. Mark missing creation times explicitly. |
| ACT-29 | Activity log | `Ctrl+L` | Jobs → Activity. Show or hide the movable panel from any tab without losing the selection or interrupting logging. |
| ACT-30 | Filter activity log | `Ctrl+Shift+L` | Activity → Level. Choose All, Info, Warnings, Errors or Debug. The saved log retains every level. |
| ACT-31 | Focus activity log | `Ctrl+Shift+D` | Activity → Focus records. Move keyboard control into the drawer while preserving the inspected file. |
| ACT-32 | Follow latest log entries | `Ctrl+Shift+End` | Activity → Follow latest. Manual vertical scrolling pauses follow. End returns to the latest record. |
| ACT-33 | Sort by column | `Ctrl+S` | File list → Sort. Pick a column and direction for the whole directory. Retain the choice for this tab. |
| ACT-34 | Reverse sort order | `Ctrl+Shift+S` | File list → Active column arrow. Reverse the order while keeping folders first and stable name tie-breaks. |

## Selection and focus

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-35 | Select / deselect file | `Space` | File list → Mark row. Keep marks separate from focus, review status and plan membership. |
| ACT-36 | Invert selection on page | `*` | Selection bar → Invert this page. Show the affected count and keep marks on other pages unchanged. |
| ACT-37 | Clear selection | — | Selection bar → Clear all marks in this pane. Include filtered and off-page marks. Leave comparison scope and plan intact. |
| ACT-38 | Toggle reviewed | `Ctrl+P` | Files → Selection → Reviewed. Toggle the independent review indicator without copying or rejecting. |
| ACT-39 | Mark reviewed | `F9` → `review` | Files → Selection → Mark reviewed. Apply to the confirmed marks in this tab only. |
| ACT-40 | Mark unreviewed | `F9` → `unreview` | Files → Selection → Mark unreviewed. Clear review status without altering other decisions. |
| ACT-41 | Focus destination | `Tab` | From Files, focus the virtual output associated with the pinned path. Its screen position is irrelevant. Physical management always requires entering Archive explicitly. |
| ACT-42 | Focus source | `Tab` | From Virtual output, return to the last active source or results view. Restore its folder and marks. When several views are open, identify the return tab. |

## Preview, locations and retired version commands

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-43 | Focus preview | `F3` | Inspector → Preview. Focus the viewer, then return to the same file pane on a second press. |
| ACT-44 | Focus details / occurrences | `Ctrl+D` | Inspector → Details. Show the current path, metadata, verification and matching locations. Distinguish current catalog entries from origins recorded on the archive. |
| ACT-45 | Format / hex preview | `Ctrl+X` | Inspector → Preview → Format or Hex. Keep the same source and path. Offer hex for unsupported formats with accessible bytes. |
| ACT-46 | Previous PDF page / frame | `[` | Preview → Previous page or frame. Move one PDF page or ten seconds back in video. Show the current position. |
| ACT-47 | Next PDF page / frame | `]` | Preview → Next page or frame. Move one PDF page or ten seconds forward in video. |
| ACT-48 | Previous occurrences | `Ctrl+Alt+PgUp` | Inspector → Locations → Previous. Page through distinct source and path pairs without changing the selected file. |
| ACT-49 | Next occurrences | `Ctrl+Alt+PgDn` | Inspector → Locations → Next. Show scope, original names and availability for every match. |
| ACT-50 | Show / hide version history | `Ctrl+Shift+V` | **Retired.** The source catalog has only a current entry. A live mismatch leads to a review of the affected placement. |
| ACT-51 | Previous version-history page | `Ctrl+Shift+PgUp` | **Retired.** No source timeline or paging command. |
| ACT-52 | Next version-history page | `Ctrl+Shift+PgDn` | **Retired.** No source timeline or paging command. |
| ACT-53 | Next retained version | `Ctrl+V` | **Retired.** Use Archive → Original paths to locate an actual copy. Text inputs retain normal Paste behavior. |

## Appearance and layout

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-54 | Set UI scale | `Ctrl+,` | Appearance → Scale. Adjust the whole interface from 50% to 400% using a slider or exact entry. Show the effect immediately. |
| ACT-55 | Increase UI scale | `Ctrl++` | Appearance → Scale → Increase. Raise the scale by 12.5 percentage points, up to 400%. |
| ACT-56 | Decrease UI scale | `Ctrl+-` | Appearance → Scale → Decrease. Lower the scale by 12.5 percentage points, down to 50%. |
| ACT-57 | Reset UI scale | `Ctrl+0` | Appearance → Scale → Reset to 100%. Keep pane and column preferences. |
| ACT-58 | Set panel proportions | `Ctrl+Alt+L` | Layout → Group sizes. Drag splitters or edit the corresponding proportions. Show the affected groups before applying. |
| ACT-59 | Reset panel layout | `Ctrl+Alt+0` | Layout → Reset proportions. Reset the current group sizes while keeping open tabs, saved layouts, UI scale and column widths. |
| ACT-60 | Color scheme | `Ctrl+Alt+T` | Appearance → Colors. Preview all ten schemes on actual file states and labels before applying. |
| ACT-61 | Monospace font | `Ctrl+Alt+F` | Appearance → Font. Search installed monospace families and styles, preview the selected face and keep system and bundled fallbacks. |
| ACT-62 | Set column width | `Ctrl+Alt+C` | File list → Columns → Width. Resize by dragging, adjust one width inline or choose Auto. Keep the affected column visible. |
| ACT-63 | Fit columns to visible rows | `Ctrl+Alt+W` | File list → Columns → Fit visible rows. Fit headers and visible values only, including sort indicators. |
| ACT-64 | Reset column widths | `F9` → `resetcolumns` | File list → Columns → Reset widths. Restore responsive defaults for this pane only. |

## Help and actions

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-65 | Keyboard and safety help | `F1` | Top bar → Help. Open contextual shortcuts, a searchable action guide, the status legend and file safety rules without replacing Details. |
| ACT-66 | Statistics / balance | `Ctrl+B` | Project → Balance. Show scope, exact bytes, verified coverage, repetitions, unverified data and remaining work. Open affected rows from each total. |
| ACT-67 | Text command | `F9` | Top bar → Actions → Command mode. Retain typed commands and suggest valid arguments. Display the target and any required approval before action. |
| ACT-68 | File status legend | — | Help → Status legend. Explain each label, symbol and color in the current view. Make the same explanation reachable from the status itself. |

## Switching tabs

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-69 | Disk Usage workspace | `Ctrl+Tab` | Explorer → Source or Virtual output → Disk Usage. Open the named chart as its own tab. `Ctrl+Tab` now switches recent tabs across groups. |
| ACT-70 | Curation workspace | `Ctrl+Tab` | Explorer → Source → Files or Virtual output → Files. `Ctrl+Tab` returns to recent tabs, including the last file view, without disturbing other groups. |

## Disk Usage

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-71 | Rings chart | `R` | Disk Usage → Chart → Rings. Match branch colors to the tree and distinguish touching sectors with alternating shades. |
| ACT-72 | Treemap chart | `T` | Disk Usage → Chart → Treemap. Preserve the chart root, depth and scope. |
| ACT-73 | parent directory | `Backspace` | Disk Usage → Parent. Return to the previous level, restoring the selected child and scroll. |
| ACT-74 | source root | `Ctrl+Home` | Disk Usage → Root breadcrumb. Restore the selected source, comparison set or plan as the 100% reference. |
| ACT-75 | fewer chart levels | `[` | Disk Usage → Depth → Decrease. Stop at one level and keep the root unchanged. |
| ACT-76 | more chart levels | `]` | Disk Usage → Depth → Increase. Stop at five levels. Tiny entries remain in the tree and totals. |
| ACT-77 | all / keep candidates | `Ctrl+F` | Disk Usage → Scope. Toggle All entries and Keep candidates. Keep the comparison set stable and label the active filter. |
| ACT-78 | visible columns | `Ctrl+Alt+C` | Disk Usage → Columns. Choose logical size, share, distinct bytes, repeated bytes, file count and unverified values. Keep Name visible. |
| ACT-79 | fit column widths | `Ctrl+Alt+W` | Disk Usage → Columns → Fit visible rows. Fit all displayed analysis columns without scanning files. |
| ACT-80 | sort column | `Ctrl+S` | Disk Usage → Tree → Sort. Select a metric and direction for the complete current directory. |
| ACT-81 | reverse sort | `Ctrl+Shift+S` | Disk Usage → Tree → Reverse. Preserve selection and chart root. |
| ACT-82 | previous list page | `Ctrl+PgUp` | Disk Usage → Tree → Previous page. Keep expansion state and scope. |
| ACT-83 | next list page | `Ctrl+PgDn` | Disk Usage → Tree → Next page. Provide access to remaining children even when only a subset is expanded. |
| ACT-84 | previous occurrences | `Ctrl+Alt+PgUp` | Disk Usage → Locations → Previous. Show earlier current occurrences for the chosen content. |
| ACT-85 | next occurrences | `Ctrl+Alt+PgDn` | Disk Usage → Locations → Next. Include matching paths outside the chart subtree and identify their sources. |
| ACT-86 | reveal in Curation | `F3` | Disk Usage → Reveal in Files. Open the contributing source path or virtual output in its own context. Keep the pinned folder and unrelated marks unchanged. |
| ACT-87 | panel proportions | `Ctrl+Alt+L` | Disk Usage → Layout. Cycle tree and chart proportions or drag the dividers. Retain a readable stacked view at large scales. |
| ACT-88 | rebuild index | — | Disk Usage → Analysis → Recalculate. Use the saved catalog or plan without reading source files. Show progress and label affected totals as updating. |
| ACT-89 | cancel analysis | `Esc` | Disk Usage → Analysis → Cancel. Stop the visible analysis after closing any overlay. Keep the last complete result only if its inputs are still current. Otherwise display Incomplete. |

## Additional interactions outside the original menu

| ID | Place | Interaction and expected result |
|---|---|---|
| AUX-01 | Home and folder chooser | `Alt+S` browses for a source. `Alt+D` browses for an archive or a target at the appropriate step. Show hidden folders, full paths and correction messages. `Ctrl+Enter` accepts the current choice. It never authorizes copying by itself. |
| AUX-02 | Sources → Scan scope | Expand a folder and include or exclude paths by mouse or keyboard. Distinguish mixed, inherited and explicit choices. Show the impact on linked projects before a shared catalog refresh or exclusion. Restoring coverage requires a scan. |
| AUX-03 | Compare → Sources | Checking a source changes only the comparison scope. Opening a source changes only what is being browsed. Open a graph line, matrix value or group to inspect contributing files and return without losing scope. |
| AUX-04 | File lists | Click to focus. Ctrl-click toggles a mark. `Insert` toggles and advances when possible. Mark all matching results through the explicit selection control. Show marked, hidden and total counts. Include hidden marks only by explicit choice. |
| AUX-05 | File navigation | Up, Down, Page Up and Page Down navigate through page boundaries. Home and End reach the first and last entries. Right enters a folder. Left or the parent row returns to its parent. Double-click opens a folder or launches an available regular file. |
| AUX-06 | Quick inspection | Hover shows locations without taking focus, changing marks or replacing the selected preview. Keyboard selection exposes the same details. The inspector identifies original, alternate byte supplier, planned output and verified archive copy separately. |
| AUX-07 | Lists and text panels | The wheel scrolls the pane under the pointer. Shift-wheel pans horizontally. `Alt+Left` and `Alt+Right` pan file tables. Drag a scrollbar or click its track to move a viewport. Long text and paths remain readable. |
| AUX-08 | File headers and dividers | Click a heading to sort, then click again to reverse. Drag a column edge to resize. Double-click it to fit visible values. Drag a pane separator to resize or double-click to reset only that split. |
| AUX-09 | Preview, Details and Activity | Arrows pan and scroll, page keys move by viewport, Home and End reach the limits. In Preview or Details, Escape restores the owning file pane. In Activity, hiding or filtering the panel leaves logging active. |
| AUX-10 | Disk Usage tree and chart | Space or Right expands a branch. Left collapses or ascends. Enter or double-click enters a folder or reveals a file. Tab switches tree and details. `Ctrl+D` focuses details. `Ctrl+Enter` reveals in Files. `Alt+Left`, Up, the ring center and breadcrumbs navigate back. Hover shows size and share. |
| AUX-11 | Appearance → Font | Type to filter, `Ctrl+U` clears the query and `F5` refreshes installed fonts while this picker is active. Arrows preview faces. Double-click or Apply confirms. Cancel preserves the previous choice. |
| AUX-12 | Menus and dialogs | Tab and Shift+Tab move focus. Arrow keys navigate choices. Enter activates the focused control. Escape cancels. In physical removal, Cancel starts focused, Left and Right change the choice and Space activates it. Keep buttons visible while long messages scroll. |
| AUX-13 | Jobs and Recovery | Select a waiting source once for all affected files. Offer Locate, Retry, Work on available files and Pause. On restart show finished, uncertain and pending work separately. A disconnected target suspends writes until rechecked. |
| AUX-14 | Archive → Open or rebuild | Open the tree of recorded original paths with sources disconnected. Import a portable index only into an empty archive. Display imported outputs as unchecked until audit. Show failed verification and missing mappings alongside their original paths. |

## Baseline references

[Startup](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_startup.c) · [Keyboard and pointer handling](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_input.c) · [Prompts and commands](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_controller.c) · [Usage controls](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_usage_input.c) · [Font picker](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_fonts.c) · [User guide](https://github.com/noderblade/CCurate/blob/bee5084/USER_GUIDE.md)
