# CCurate Nextgen — Action and shortcut map

This review maps all 89 entries in the [original action menu](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_menu.c#L30) to proposed controls. IDs follow the original order. The repeated Usage prefix is grouped under Disk Usage. A dash means the old menu assigned no direct shortcut. The rows describe expected behavior for review, not a released build.

## Where actions live

The CCurate brand opens **Home**. The top bar leads to **Sources**, **Compare**, **Disk Usage**, **Curation**, **Jobs** and **Archive**. Curation offers **Review** for decisions and **Arrange** for composing the result. Home reopens recent catalogs, plans, paused jobs and archives. It also offers a separate legacy import with a read-only review of the old session.

**Find** (`Ctrl+K`) searches the chosen catalogs. **Actions** (`F2`) searches available commands. `F9` opens the same list ready for typed commands. Each result names the scope, shortcut, effect and reason if unavailable. **Help** (`F1`), **Appearance**, **Balance** (`Ctrl+B`) and **Activity** (`Ctrl+L`) remain available throughout.

The active pane owns the shortcut. Its footer names the affected source, plan or archive and shows the current key meanings. Text editors keep normal editing keys. An open control receives Escape first. Commands never target an invisible selection or bypass approval.

## From browsing to execution

In Sources or Compare, **Review in Curation** carries the current scope and marks into Review. **Add to plan** keeps Review open for a straightforward decision. A collision, batch or missing destination opens a placement review with a route back. A repeated nonempty content group resolves to a single output. Show **Keep location**, **Move planned file** and **Reveal**. Empty files keep separate placements.

**Validate** opens unresolved choices. **Approve plan** fixes the reviewed result. **Compile** selects and checks the physical target without writing. Only **Start copy** begins execution. Jobs shows verified outputs, waiting sources and remaining bytes. Archive management is a separate, explicitly labelled context for existing physical files.

## Files and decisions

| ID | Original action | Key or command | Proposed location and result |
|---|---|---|---|
| ACT-01 | Open in default application | `Ctrl+Enter` | Inspector → Open original or Open archived copy. Identify the exact live file and warn that the external app can edit it. If offline, offer Locate source. |
| ACT-02 | Copy to destination | `F5` | Curation → Review or Arrange → Add to plan. Use the pinned output folder. Keep the current mode for simple additions. Preview consequential batches or conflicts. No bytes move. |
| ACT-03 | Keep complete directory | `Ctrl+F5` | Curation → Arrange → Add complete tree. Include eligible folders and empty markers. Count physical outputs, names stored elsewhere and omissions separately. |
| ACT-04 | Move / rename destination | `F6` | Curation → Arrange → Move or rename changes the plan only. Only Archive → Manage files can move a real output. Show both paths and every affected link before applying. |
| ACT-05 | New destination directory | `F7` | Curation → Arrange → New folder creates a virtual folder inline. Archive → Manage files → New folder explicitly creates a real one. Keep invalid text editable. |
| ACT-06 | Reject source entry | `F8` | Curation → Review or Arrange → Reject. Apply to the chosen occurrences or subtree. Keep the catalog entries and source files. |
| ACT-07 | Restore rejected entry | `Shift+F8` | Curation → Review or Arrange → Restore. Return rejected occurrences to eligibility without automatically adding them to the plan. |
| ACT-08 | Save session and exit | `F10` | Home → Save and exit. Preserve locations, preferences and resumable work. Explain any unfinished job before closing. |
| ACT-09 | Remove destination copy | `Ctrl+Delete` | Archive → Manage files → Remove verified copy. One indexed file only. Show linked paths, default to Cancel and require fresh verification of both the target and an accessible matching source. |

## Scan, verify and export

| ID | Original action | Key or command | Proposed location and result |
|---|---|---|---|
| ACT-10 | Refresh this folder | `F9` → `refresh` | Sources → Folder → Refresh this folder, also available on the current source breadcrumb. Check immediate children without expanding an approved plan. |
| ACT-11 | Scan entire source | `Ctrl+R` | Sources → Scan → Update catalog. Show the named source and its saved exclusions. Reuse unchanged verified data and retry unresolved entries. |
| ACT-12 | Full SHA-512 rescan | `Ctrl+Shift+R` | Sources → Scan → Verify all content. Explain that every eligible file in scope will be reread. Keep previous observations available. |
| ACT-13 | Audit destination | `Ctrl+A` | Archive → Verify → Audit. Reread actual archived files and report changed, missing and unreadable content. Never reassign this key to Select all. |
| ACT-14 | Find relocated copies | `Ctrl+E` | Archive → Verify → Find relocated copies. Show missing mappings, verified candidates and unresolved matches. Preserve the recorded origins. |
| ACT-15 | Export archive JSONL | `F9` → `export` | Archive → Provenance → Export JSONL. Show what retained history includes and where the completed export was saved. |
| ACT-16 | Cancel current operation | `Esc` | Jobs → Selected task → Cancel. Escape closes an open editor or overlay first. Only the visible active operation can be cancelled. State which completed results remain. |

## Browse and monitor

| ID | Original action | Key or command | Proposed location and result |
|---|---|---|---|
| ACT-17 | Source / archive history | `Ctrl+H` | Curation → Source pane → Retained history. Restore the original tree and selected version from the chosen archive. If none is open, offer Open archive. |
| ACT-18 | Show unsecured only | `Ctrl+F` | Curation → Review or Arrange → Unsecured only. Include eligible empty directories, omit rejected paths and keep planned entries visible until verified on the destination. |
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
| ACT-29 | Activity log | `Ctrl+L` | Top bar → Activity. Toggle the drawer from any workspace without losing the selection or interrupting logging. |
| ACT-30 | Filter activity log | `Ctrl+Shift+L` | Activity → Level. Choose All, Info, Warnings, Errors or Debug. The saved log retains every level. |
| ACT-31 | Focus activity log | `Ctrl+Shift+D` | Activity → Focus records. Move keyboard control into the drawer while preserving the inspected file. |
| ACT-32 | Follow latest log entries | `Ctrl+Shift+End` | Activity → Follow latest. Manual vertical scrolling pauses follow. End returns to the latest record. |
| ACT-33 | Sort by column | `Ctrl+S` | File list → Sort. Pick a column and direction for the whole directory. Retain the choice for this pane. |
| ACT-34 | Reverse sort order | `Ctrl+Shift+S` | File list → Active column arrow. Reverse the order while keeping folders first and stable name tie-breaks. |

## Selection and focus

| ID | Original action | Key or command | Proposed location and result |
|---|---|---|---|
| ACT-35 | Select / deselect file | `Space` | File list → Mark row. Keep marks separate from focus, review status and plan membership. |
| ACT-36 | Invert selection on page | `*` | Selection bar → Invert this page. Show the affected count and keep marks on other pages unchanged. |
| ACT-37 | Clear selection | — | Selection bar → Clear all marks in this pane. Include filtered and off-page marks. Leave comparison scope and plan intact. |
| ACT-38 | Toggle reviewed | `Ctrl+P` | Curation → Selection → Reviewed. Toggle the independent review indicator without copying or rejecting. |
| ACT-39 | Mark reviewed | `F9` → `review` | Curation → Selection → Mark reviewed. Set the same state on all marked source entries. |
| ACT-40 | Mark unreviewed | `F9` → `unreview` | Curation → Selection → Mark unreviewed. Clear review status without altering other decisions. |
| ACT-41 | Focus destination | `Tab` | Curation → Arrange → Focus plan on the left. In Archive, focus the actual files pane. The pane title states which is active. |
| ACT-42 | Focus source | `Tab` | Curation → Arrange → Focus source on the right. When viewing retained paths, restore that history selection. |

## Preview, locations and revisions

| ID | Original action | Key or command | Proposed location and result |
|---|---|---|---|
| ACT-43 | Focus preview | `F3` | Inspector → Preview. Focus the viewer, then return to the same file pane on a second press. |
| ACT-44 | Focus details / occurrences | `Ctrl+D` | Inspector → Details. Show the focused path, metadata, verification evidence and original locations. Separate current occurrences from historical records. |
| ACT-45 | Format / hex preview | `Ctrl+X` | Inspector → Preview → Format or Hex. Keep the same source, path and version. Offer hex for unsupported formats with accessible bytes. |
| ACT-46 | Previous PDF page / frame | `[` | Preview → Previous page or frame. Move one PDF page or ten seconds back in video. Show the current position. |
| ACT-47 | Next PDF page / frame | `]` | Preview → Next page or frame. Move one PDF page or ten seconds forward in video. |
| ACT-48 | Previous occurrences | `Ctrl+Alt+PgUp` | Inspector → Locations → Previous. Page through distinct source and path pairs without changing the selected file. |
| ACT-49 | Next occurrences | `Ctrl+Alt+PgDn` | Inspector → Locations → Next. Show scope, original names and availability for every match. |
| ACT-50 | Show / hide version history | `Ctrl+Shift+V` | Inspector → Versions. Compare adjacent observations and distinguish changed bytes, unchanged bytes and missing evidence. |
| ACT-51 | Previous version-history page | `Ctrl+Shift+PgUp` | Inspector → Versions → Newer. Retain inspector context and show the visible range. |
| ACT-52 | Next version-history page | `Ctrl+Shift+PgDn` | Inspector → Versions → Older. Keep metadata differences independent of location paging. |
| ACT-53 | Next retained version | `Ctrl+V` | Retained history → Version picker → Next retained version. Preview the mapped archived bytes or flag missing content. |

## Appearance and layout

| ID | Original action | Key or command | Proposed location and result |
|---|---|---|---|
| ACT-54 | Set UI scale | `Ctrl+,` | Appearance → Scale. Adjust the whole interface from 50% to 400% using a slider or exact entry. Show the effect immediately. |
| ACT-55 | Increase UI scale | `Ctrl++` | Appearance → Scale → Increase. Raise the scale by 12.5 percentage points, up to 400%. |
| ACT-56 | Decrease UI scale | `Ctrl+-` | Appearance → Scale → Decrease. Lower the scale by 12.5 percentage points, down to 50%. |
| ACT-57 | Reset UI scale | `Ctrl+0` | Appearance → Scale → Reset to 100%. Keep pane and column preferences. |
| ACT-58 | Set panel proportions | `Ctrl+Alt+L` | Appearance → Panel layout. Drag a visual diagram or edit the four labelled splits individually. Show the layout before applying. |
| ACT-59 | Reset panel layout | `Ctrl+Alt+0` | Appearance → Panel layout → Reset layout. Reset all splits in the active layout, independently of scale and column widths. |
| ACT-60 | Color scheme | `Ctrl+Alt+T` | Appearance → Colors. Preview all ten schemes on actual file states and labels before applying. |
| ACT-61 | Monospace font | `Ctrl+Alt+F` | Appearance → Font. Search installed monospace families and styles, preview the selected face and keep system and bundled fallbacks. |
| ACT-62 | Set column width | `Ctrl+Alt+C` | File list → Columns → Width. Resize by dragging, adjust one width inline or choose Auto. Keep the affected column visible. |
| ACT-63 | Fit columns to visible rows | `Ctrl+Alt+W` | File list → Columns → Fit visible rows. Fit headers and visible values only, including sort indicators. |
| ACT-64 | Reset column widths | `F9` → `resetcolumns` | File list → Columns → Reset widths. Restore responsive defaults for this pane only. |

## Help and actions

| ID | Original action | Key or command | Proposed location and result |
|---|---|---|---|
| ACT-65 | Keyboard and safety help | `F1` | Top bar → Help. Open contextual shortcuts, a searchable action guide, the status legend and file safety rules without replacing Details. |
| ACT-66 | Statistics / balance | `Ctrl+B` | Top bar → Balance. Show scope, exact bytes, verified coverage, repetitions, unverified data and remaining work. Open affected rows from each total. |
| ACT-67 | Text command | `F9` | Top bar → Actions → Command mode. Retain typed commands and suggest valid arguments. Display the target and any required approval before action. |
| ACT-68 | File status legend | — | Help → Status legend. Explain each label, symbol and color in the current view. Make the same explanation reachable from the status itself. |

## Workspace switching

| ID | Original action | Key or command | Proposed location and result |
|---|---|---|---|
| ACT-69 | Disk Usage workspace | `Ctrl+Tab` | Top bar → Disk Usage. Retain the active Curation subview, output folder, source, marks, selection and scroll positions. |
| ACT-70 | Curation workspace | `Ctrl+Tab` | Top bar → Curation. Return from Disk Usage to the saved Review or Arrange context without disturbing the analysis. |

## Disk Usage

| ID | Original action | Key or command | Proposed location and result |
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
| ACT-86 | reveal in Curation | `F3` | Disk Usage → Reveal in Curation. Focus the selected source path without replacing the planned folder. Never act on hidden marks. |
| ACT-87 | panel proportions | `Ctrl+Alt+L` | Disk Usage → Layout. Cycle tree and chart proportions or drag the dividers. Retain a readable stacked view at large scales. |
| ACT-88 | rebuild index | — | Disk Usage → Analysis → Recalculate. Use the saved catalog or plan without reading source files. Keep the last complete result visible with its date. |
| ACT-89 | cancel analysis | `Esc` | Disk Usage → Analysis → Cancel. Stop the visible analysis after closing any overlay. Restore the last complete result with its original scope. |

## Controls outside the original menu

| ID | Place | Interaction and expected result |
|---|---|---|
| AUX-01 | Home and folder chooser | `Alt+S` browses for a source. `Alt+D` browses for an archive or a target at the appropriate step. Show hidden folders, full paths and correction messages. `Ctrl+Enter` accepts the current choice. It never authorizes copying by itself. |
| AUX-02 | Sources → Scan scope | Expand a folder and include or exclude paths with the mouse or keyboard. Distinguish mixed, inherited and explicit choices. Show the impact before purging existing catalog entries. Restoring a rule's coverage requires a scan. |
| AUX-03 | Compare → Sources | Checking a source changes comparison scope. Opening a source changes only what is being browsed. Select a matrix value or a group to inspect the contributing files and return without losing scope. |
| AUX-04 | File lists | Click to focus. Ctrl-click toggles a mark. `Insert` toggles and advances when possible. Mark all matching results through the explicit selection control. Show marked, hidden and total counts before a bulk action. |
| AUX-05 | File navigation | Up, Down, Page Up and Page Down navigate through page boundaries. Home and End reach the first and last entries. Right enters a folder. Left or the parent row returns to its parent. Double-click opens a folder or launches an available regular file. |
| AUX-06 | Quick inspection | Hover shows locations without taking focus, changing marks or replacing the selected preview. Keyboard selection exposes the same details. The inspector identifies original, alternate byte supplier, planned output and verified archive copy separately. |
| AUX-07 | Lists and text panels | The wheel scrolls the pane under the pointer. Shift-wheel pans horizontally. `Alt+Left` and `Alt+Right` pan file tables. Drag a scrollbar or click its track to move a viewport. Long text and paths remain readable. |
| AUX-08 | File headers and dividers | Click a heading to sort, then click again to reverse. Drag a column edge to resize. Double-click it to fit visible values. Drag a pane separator to resize or double-click to reset only that split. |
| AUX-09 | Preview, Details and Activity | Arrows pan and scroll, page keys move by viewport, Home and End reach the limits. In Preview or Details, Escape restores the owning file pane. In Activity, hiding or filtering the drawer leaves logging active. |
| AUX-10 | Disk Usage tree and chart | Space or Right expands a branch. Left collapses or ascends. Enter or double-click enters a folder or reveals a file. Tab switches tree and details. `Ctrl+D` focuses details. `Ctrl+Enter` reveals in Curation. `Alt+Left`, Up, the ring center and breadcrumbs navigate back. Hover shows size and share. |
| AUX-11 | Appearance → Font | Type to filter, `Ctrl+U` clears the query and `F5` refreshes installed fonts while this picker is active. Arrows preview faces. Double-click or Apply confirms. Cancel preserves the previous choice. |
| AUX-12 | Menus and dialogs | Tab and Shift+Tab move focus. Arrow keys navigate choices. Enter activates the focused control. Escape cancels. In physical removal, Cancel starts focused, Left and Right change the choice and Space activates it. Keep buttons visible while long messages scroll. |
| AUX-13 | Jobs and Recovery | Select a waiting source once for all affected files. Offer Locate, Retry, Work on available files and Pause. On restart show finished, uncertain and pending work separately. A disconnected target suspends writes until rechecked. |
| AUX-14 | Archive → Open or rebuild | Open the retained tree with sources disconnected. Import a portable index only into an empty archive. Display imported outputs as unchecked until audit. Show failed verification and missing mappings alongside their original paths. |

## Baseline references

[Startup](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_startup.c) · [Keyboard and pointer handling](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_input.c) · [Prompts and commands](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_controller.c) · [Usage controls](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_usage_input.c) · [Font picker](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_fonts.c) · [User guide](https://github.com/noderblade/CCurate/blob/bee5084/USER_GUIDE.md)
