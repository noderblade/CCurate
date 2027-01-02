# CCurate Nextgen · Action and shortcut map · UX 03

This is the approved action map for the project workspace. It specifies expected behavior. See [implementation status](Status.md) for platform limits and [workspace instructions](Workspace.md) for the current desktop controls. The 89 entries in the [original action menu](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_menu.c#L30) keep their original names, order and shortcut labels in this appendix. A dash means no shortcut was assigned. The last column describes the new interaction. Four retired version commands appear only for traceability. The project controls below are new.

## Working in a project

First launch opens **Home**. Create a named project, open an existing one or inspect an archive. The open and import actions accept only nextgen formats. Earlier CCurate sessions have no entry point. Later launches restore the last project and its layout. **File** and **CCurate** open the same [File tab](Workspace.md#use-file-without-leaving-your-project) in an active project. A missing catalog offers **Locate** and **Continue without it**. A pending transfer opens paused.

**Project Explorer** shows the project name, its sources, All Content, Collections, comparisons, virtual output, jobs and any physical archive. Click a source or press Enter to open its root in **Files**. The chart button shows local repetition, overlap with other sources and remaining decisions. Choose **⋮**, right-click or press **Shift+F10** for **Files**, **Scan**, **Details** or **Disk Usage**. The virtual output has its own files and usage views before a physical target exists.

**Find** (`Ctrl+K`) searches the chosen catalogs. **Actions** (`F2`) searches commands. `F9` starts in command mode. Each result names the scope, shortcut, effect and reason if unavailable. **Help** (`F1`), **Appearance**, **Balance** (`Ctrl+B`) and **Activity** (`Ctrl+L`) remain available throughout.

With keyboard focus on a source in Explorer, `F2` and `F9` show its
name and short UUID. Use `scan`, `fullscan` or `verify` to review
that source. The direct scan shortcuts do not start a job against the
previously active tab while focus remains in Explorer.

The focused view owns its commands. Show the project name, focused tab, short source label, readable name, view type and path. Highlight the matching Explorer entry. Keep the scope of any comparison visible. Text editors keep normal editing keys. Escape closes an open control first. Escape cannot cancel a hidden job.

Search for **remove** in **Actions** to compare five effects. **Reject in project**
marks a path or subtree ineligible. **Exclude from catalog** affects all projects
using that catalog. **Remove source from project** breaks only the project link.
**Remove from plan** edits the virtual destination. **Remove physical copy** opens
the archive workflow with its own checks and confirmation. A disabled action
shows both the requirement and its effect. In command mode, an exact command
name still identifies a single action.

## Customize keyboard shortcuts

![Recording and resetting GTK keyboard shortcuts](images/shortcuts-gtk.png)

Open **Appearance → Shortcuts** or type `shortcuts` in the command palette. Search by command name, category, current binding or original shortcut. The list includes workspace, tab, layout, Files, source, inspection, output, activity, archive and Home actions. You can also assign keys to commands that start unbound, such as **Compare sources** and **Capacity Planner**.

1. Select the command and choose **Record shortcut**. Press the combination once. Escape cancels recording without discarding other changes.
2. Use a function key, a combination with Ctrl or Alt, or the supported single keys `Tab`, `Insert`, `/` and `*`. Shift can modify a combination or function key. Escape stays available for dismissal. The desktop environment can intercept its own shortcuts before CCurate receives them.
3. If another action uses that combination, the editor identifies it and preserves both bindings. **Clear** the first binding before assigning it elsewhere. **Reset** restores the selected built-in binding. **Reset all shortcuts** restores the complete built-in map.
4. Preview the changes in other tabs. **Apply** keeps them. **Cancel** or closing the Appearance tab restores the accepted bindings. Saving the workspace during preview keeps the accepted configuration. Appearance export includes the preview, and import checks for unknown actions, duplicate assignments and invalid combinations before applying any changes.

The keys shown below describe the built-in layout or, in the historical appendix, the original commands. **Actions** and **Help** show current bindings. A shortcut retains its context when moved. For example, the default `Ctrl+S` sorts a folder and saves the workspace in other views. Moving it changes both uses. The dedicated **Save workspace** command has its own binding. A recorded key never bypasses a review, confirmation or source check. Text fields retain editing keys such as Select all, Cut, Copy and Paste.

## New project controls

| Control | Expected result |
|---|---|
| File → New project, Open project, Save workspace | Keep the current project open while filling in the form. Save the active workspace before a switch. Preserve notes, linked catalogs, decisions, comparison selections, virtual output, approvals and work in progress. File sorting keeps `Ctrl+S` while a file list has focus. |
| File → Close project → Save and close | Return to Home after saving. Offer **Reopen project** there. Closing only the File tab with `Ctrl+W` leaves the project open. |
| Explorer → Sources → Add source | Choose the mounted root, name and catalog file. The comment and exclusion list are optional. **Scan entire source** or **Scan with exclusions** opens the new source's own Scan tab. Adding another source leaves the first tab and task intact. |
| Explorer → Sources → Add source → Open catalog | Attach a saved catalog and open its Scan tab with the last result. No scan starts. Reopening the same catalog focuses its entry without increasing the source count. |
| Explorer → Source → Scan → Locate source | Choose the mounted folder, inspect available and conflicting root evidence, then confirm the binding. **Disconnect** clears the association. See [root matching](Refresh.md#reconnect-a-mounted-source). |
| Explorer → Source → Scan → Locate catalog | Follow a moved catalog after checking its UUID. This action is independent of the source mount. |
| Activity → Past attempts → Review scan setup | Recheck scope and choose **Resume interrupted scan** to reuse validated observations. Starting fresh replaces an earlier checkpoint. |
| Explorer → Source → Open to the side | Open another view of this source beside the current one. Reopening a normal tab reveals its existing group. A deliberate split gives each view independent navigation. |
| Tab → Move, Split, Pin, Close | Drop on a group to stack tabs or on an edge to split left, right, above or below. Show the proposed placement before release. Maximize and restore any group. Offer the same destinations from the keyboard. Closing a tab leaves data and jobs intact. |
| Layout → Save layout, Restore layout | Curation, Output left and Side by side are starting layouts. Adjust, save and recall group positions, sizes, tab order, active tabs and inspector pins. Keep the current files, scope and output path when switching layouts. Offer Reset and Undo layout change. |
| Group → Lock, Float, Return to main window | A locked group accepts only tabs explicitly placed there. A floating group keeps its tabs, source labels and focus. Reopening on a single display brings all groups back on screen while preserving the saved multi-display layout. |
| Explorer → Show sizes, counts or both | Apply this choice to every open source statistics panel. Local repeats count extra verified paths. Shared counts distinct groups on another project source. Open the contributing rows from either value. |
| Preview or Details → Follow or Pin | Follow the focused file or keep a named path visible while navigating elsewhere. Show the bound source and path even if the drive disconnects. Pinning does not preserve old bytes. |
| Virtual output → Use this folder for F5 | Pin one path for the project. Display it beside Add to plan, including when its tab is hidden. Browsing a second output view does not change it. Ask for a replacement if the path becomes invalid. |
| Explorer → Source → Statistics | Open the contributing files for repeated paths on this source, distinct content shared elsewhere in this project, or content seen only here. Show verification gaps. Opening a subset comparison leaves the project figures unchanged. |
| Compare → Graph, Matrix, Exact sets | Keep the same scope in all three views. A line between two sources represents distinct verified bytes common to both. Filter by weight, focus one node or use the keyboard pair list. Open the line or corresponding cell for the files, directional coverage and exact breakdown. |
| Compare → Copies by count | Switch between the number of sources and the number of paths. Open an exact count or a minimum count. Display groups and distinct bytes once per qualifying content. Unverified items remain separate. |
| Explorer → Source → Remove from project | Preview affected references. Remove only the project link. Other projects, the catalog file, original files and completed archive records stay intact. |

## Context and decisions · UX 03

**One project has one current plan.** Additional tabs, collections, comparison scopes and what-if calculations all refer to that plan. Opening a result never changes its inclusion, the preferred source, the pinned output path or the checked comparison set.

**Discover an action.** Open a project, source, folder, file, selection, result, virtual output or archive menu. Offer relevant actions in the same words as **Actions**. From the keyboard, focus that object, press `F2`, type the action name and choose it with the arrow keys and `Enter`. Show the subject and any reason the action is unavailable. For operations with a separate run, review or write step this opens the form only. The original `F9` text commands keep their meanings.

Right-click a Files, Find, virtual output or archive row to act on it. With keyboard focus on the row use the Menu key or `Shift+F10`. The shortcut is reserved for row menus. Opening a menu preserves existing marks. **Toggle mark** acts on the indicated row, while **Review marked batch in plan** opens the batch review. In the virtual output, focus the item first to use **Move or rename** (`F6`) in Actions, or choose **New folder** (`F7`) for the current directory. These operations only edit the draft.

In row menus use Up and Down to move between available actions. Home and End reach the first and last choices. Escape closes the menu and restores focus to the row. In Files or Find, **Copy displayed path** copies the relative path with any byte escapes intact. **Inspect decisions** opens the focused path's decision sheet. **Toggle reviewed** (`Ctrl+P`), **Reject in project** (`F8`) and **Restore eligibility** (`Shift+F8`) act directly on that path in the current project. They leave the source files and marks intact. Use Appearance → Shortcuts to assign keys to the selection menu, marking visible or matching results, clearing marks, copying a path and inspecting decisions.

**Scroll results.** Files, Find and the virtual output tree load rows as you scroll. Changing the visible range keeps the applied filter, sort order and marks. In Files or Find choose **Selection → Mark visible rows** or **Invert visible rows** to act on the rows in view, including partly visible rows. **Mark all matching results** covers the entire filtered list.

**Known locations** in Preview and File Details has its own order. Choose catalog order, relative path, source name, oldest first or newest first. The sort covers all known paths for the content and returns to the top of the list. It leaves the order of the parent result list unchanged.

Each result pairs an icon with its action name, keyboard shortcut where available and typed command. In Files or Find, `add` follows the same selection and review rules as `F5`. Use `stats` to inspect the active subject, including a preview, scan or archive. The `file` and `appearance` commands open their workspace tabs.

On a source, `scan` focuses **Incremental scan** and `fullscan` focuses **Refresh and rehash all**. The `verify`, `verifyproject` and `verifyarchive` commands focus the corresponding database check. Inspect the target, then activate the focused button to start the operation.

**Explore a number.** Give every count or byte total backed by file records a focusable **Show files** action. Open the contributing rows in place or to the side. Retain the source set, filters, unit, verification state and relevant selection. Keep the parent tab's scroll position. For a calculated estimate, show its inputs and assumptions instead. Label incomplete, outdated or unknown numbers. Do not silently substitute zero.

### Inspect the active scope

| Requirement | Entry point | What the user can do |
|---|---|---|
| GAP-01 | View or context menu → Statistics | **Follow** the active project, source, folder, file, selection, results, plan or archive. **Pin** to keep a named scope while browsing elsewhere. Open multiple panels independently. Refresh values for the same scope when evidence changes. |
| GAP-02 | Project → Capacity Planner | Compare the whole collection and the current plan with a hypothetical drive size. Enter GB, TB, GiB or TiB and a percentage to keep free. See logical GiB, uncertainty, archive database costs and other overhead separately. No target is required. |
| GAP-03 | Selection → Statistics | Before `F5` or removal from the plan, inspect logical bytes, distinct bytes, overlap with the plan, net change, conflicts, unresolved items and hidden marks. Count overlapping selections once. Show which relative paths would be absent after a move. |
| GAP-04 | Project → Decisions → Calculate coverage | Choose whether to preserve all distinct content, keep a selection or require a decision for each group. Compare decisions, planned content and verified archive results for the same scope. Open missing content, omissions, unresolved items, path gaps and metadata gaps separately. |
| GAP-05 | Project or context menu → Source loss | Choose which sources to omit from the simulation. Compare the remaining catalogs alone, the expected result after copying and actual verified archive contents. Open the exposed files. Simulation leaves every link and file intact. |
| GAP-06 | Files → Details → Verification | Inspect last indexed, matched in catalogs, available, live verified, planned, written and archive verified facts independently. Show the time, scope and actual source of each check when known. Offer the relevant check if available. |

### Organize the collection

| Requirement | Entry point | What the user can do |
|---|---|---|
| GAP-07 | Folder → Compare folders | Pick a reference folder and a candidate, or find folders with the most matching content across sources. Inspect reference coverage, relative paths, renamed matches, extras and missing files. Swap the reference to reverse the question. |
| GAP-08 | Compare → Differences | Inspect identical relative paths with different content, identical content under different names, and differences between recorded metadata fields. Open both occurrences side by side before placing anything. |
| GAP-09 | Source → Statistics → Contribution | Compare this source with all other linked sources. Show added content, known content, additional names and groups gaining a second source. Open the corresponding results. |
| GAP-10 | Context menu → Disk Usage | Choose grouping and measure independently. Group by folder, source, extension, detected type, year, size band, copies, plan status or verification. Inspect counts, logical, distinct, repeated or additional planned bytes. Scroll the sorted tree or group list without changing the chart or scope totals. Open a segment to scroll through its members. |
| GAP-11 | Explorer → All Content | Browse one row per distinct verified nonempty content. Expand names, sources, status and placement. Keep zero-byte markers separate and offer unresolved items without claiming matches. Search, sort, inspect or add selected rows to the same plan. |
| GAP-12 | Explorer → Collections or Selection → Add to collection | Create project collections and labels. Choose whether a tag follows one occurrence or the whole verified content group. Show the choice before applying. Membership in several collections adds no copies. |
| GAP-16 | Virtual output → Preferred copy | Preview how source priority, metadata completeness, path and filename preferences select proposed originals. Inspect reasons and ties. Preserve manual choices unless explicitly changed. Review the affected items before applying the proposal. |

### Execute and revisit

| Requirement | Entry point | What the user can do |
|---|---|---|
| GAP-13 | Virtual output or Copy job → Source order | Choose the number of available source ports. See what can be done now, required and replaceable sources, and the next useful connection. Distinguish no remaining reads in CCurate from an operating system eject. |
| GAP-14 | Archive → Original paths → Restore original tree | Select a recorded subtree, inspect missing paths, metadata limitations and conflicts, then choose a separate work location. Review space requirements and explicitly start restoration. Never modify originals or add duplicates inside the archive. |
| GAP-19 | Compare → Compare archive | Compare saved records offline or choose **Compare with live check** to verify the active archive’s outputs. Inspect matches, project-only groups, archive-only groups, path differences and unresolved evidence. Scrolling the report never repeats a live check. |
| GAP-20 | Virtual output → Dependencies | Inspect which placements rely on each potential source. Separate essential reads, interchangeable donors, missing evidence and approved metadata origins. Follow a dependency to its affected files or source order. |
| GAP-21 | Archive → Integrity | Inspect last successful verification and coverage. Choose the scope for a new check or plan a periodic check. A due date never counts as verification. Locate an unavailable target or defer the check. |
| GAP-22 | Context menu → Export | Choose CSV, JSONL or HTML. Preview the scope, filters, counts, units, missing evidence and included paths before saving. The existing `F9` → `export` command still exports archive provenance. |

### Analyses that require an explicit start

| Requirement | Entry point | Separate user action |
|---|---|---|
| GAP-17 | Selection or results → Similarity | Choose the scope and supported file types, review the data to be read and start **Run similarity**. Inspect candidate pairs, confidence and reasons. Similarity cannot establish equality, choose a donor, suppress a file or count as deduplication savings. |
| GAP-18 | Selection or results → Metadata quality | Choose the scope and at least one of **Modified date**, **Missing fields**, **Embedded dates** and **File type**. Inspect the input requirements and start **Run metadata quality**. Inspect dates, missing or conflicting fields and filenames inconsistent with detected content. Explain each flag and separate denied access from an absent value. No record is repaired, preferred or rejected automatically. |

Opening either form is passive. Show the chosen scope, estimated work when available, skipped items and the name of the operation on the final button. The keyboard route requires deliberate focus on that button. Neither tool starts from the other. Opening **Differences** compares existing facts only. Reading normal metadata or displaying a missing field during scanning never runs a quality analysis.

While a scan or refresh is active, explain the conflict and keep both run actions unavailable. Finishing the scan launches nothing. If a scan starts during either analysis, pause the analysis first. Keep partial results clearly marked and invalidate any affected findings. Require explicit continuation after rechecking the scope. Opening a view, reconnecting a source, changing a selection, restoring a layout, retrying a scan or running a scheduled check can never start or resume either analysis. The same restriction applies to command-line use.

## From browsing to execution

**Add to plan** uses the selection in the active source or results view and the pinned result folder. Other groups keep their marks. Simple additions leave focus in place. A collision, batch or unset folder opens a placement review with a route back. For identical nonempty bytes show **Keep location**, **Move planned file** and **Reveal**. Empty files keep separate placements.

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
| ACT-08 | Save project and exit | `F10` | Project → Save and exit. Preserve the active project, views, preferences and resumable work. Explain any unfinished job before closing. |
| ACT-09 | Remove destination copy | `Ctrl+Delete` | Archive → Manage files → Remove physical copy. One indexed file only. Show linked paths, default to Cancel and require fresh verification of both the target and an accessible matching source. |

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
| ACT-19 | Filter names | `/` | File list → Filter this folder. Edit in the pane header. Search the whole directory while keeping the global search scope unchanged. |
| ACT-20 | Clear name filter | — | File list → Clear filter. Restore the full directory and keep the focused path when possible. |
| ACT-21 | Go to directory | `Ctrl+G` | File list → Editable breadcrumb. Enter a relative path or clear it for the root. Keep an invalid path in place for correction. |
| ACT-22 | Open selected directory | `Enter` | File list → Open folder. On a regular file focus Preview. Show the active source, plan or archive in the breadcrumb. |
| ACT-23 | Parent directory | `Backspace` | File list → Parent. Restore focus to the child just left and return to its scroll position. |
| ACT-24 | Sort by name | `Ctrl+F3` | File list → Name header → Ascending. Keep folders first and retain focus by path. |
| ACT-25 | Sort by size | `Ctrl+F6` | File list → Size header → Descending. Use logical file lengths throughout the directory. |
| ACT-26 | Scroll up one screen | `Ctrl+PgUp` | File list → Scroll up one screen. Keep focus and marks. |
| ACT-27 | Scroll down one screen | `Ctrl+PgDn` | File list → Scroll down one screen. Keep focus and marks. |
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
| ACT-36 | Invert visible rows | `*` | Selection → Invert visible rows. Toggle each mark in view and leave all other marks unchanged. |
| ACT-37 | Clear selection | — | Selection → Clear marks. Include hidden and offscreen marks in this pane. Leave comparison scope and plan intact. |
| ACT-38 | Toggle reviewed | `Ctrl+P` | Files → Selection → Reviewed. Toggle the independent review indicator without copying or rejecting. |
| ACT-39 | Mark reviewed | `F9` → `review` | Files → Selection → Mark reviewed. Apply to the confirmed marks in this tab only. |
| ACT-40 | Mark unreviewed | `F9` → `unreview` | Files → Selection → Mark unreviewed. Clear review status without altering other decisions. |
| ACT-41 | Focus destination | `Tab` | From Files, focus the virtual output associated with the pinned path. Its screen position is irrelevant. Physical management always requires entering Archive explicitly. |
| ACT-42 | Focus source | `Tab` | From Virtual output, return to the last active source or results view. Restore its folder and marks. When several views are open, identify the return tab. |

## Preview, locations and retired version commands

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-43 | Focus preview | `F3` | Inspector → Preview. Focus the viewer, then return to the same file pane on a second press. |
| ACT-44 | Focus details / occurrences | `Ctrl+D` | Inspector → Details. Show the current path, metadata, separate verification times and matching locations. Distinguish current catalog entries from origins recorded on the archive. |
| ACT-45 | Format / hex preview | `Ctrl+X` | Inspector → Preview → Show hex or Show preview. Keep the same source and path. Scroll through bytes read in the background in 256-byte ranges, or type a decimal or hexadecimal offset and press Enter. |
| ACT-46 | Previous PDF page / frame | `[` | Preview → Previous page or frame. Move one PDF page or ten seconds back in video. Show the current position. |
| ACT-47 | Next PDF page / frame | `]` | Preview → Next page or frame. Move one PDF page or ten seconds forward in video. |
| ACT-48 | Previous occurrences | `Ctrl+Alt+PgUp` | Preview or Details → Scroll up one screen through the inspector. Keep the selected file. |
| ACT-49 | Next occurrences | `Ctrl+Alt+PgDn` | Preview or Details → Scroll down one screen through the inspector. Inspect all known locations without changing the selected file. |
| ACT-50 | Show / hide version history | `Ctrl+Shift+V` | **Retired.** The source catalog has only a current entry. A live mismatch leads to a review of the affected placement. |
| ACT-51 | Previous version-history page | `Ctrl+Shift+PgUp` | **Retired.** No source timeline or paging command. |
| ACT-52 | Next version-history page | `Ctrl+Shift+PgDn` | **Retired.** No source timeline or paging command. |
| ACT-53 | Next retained version | `Ctrl+V` | **Retired.** Use Archive → Original paths to locate an actual copy. Text inputs retain normal Paste behavior. |

## Appearance and layout

The [Appearance tab](Workspace.md#appearance) previews changes across the workspace. **Apply** or `Ctrl+Enter` accepts them for the current project, or as defaults for Home and new projects when opened without a project. Escape, **Cancel** or closing the tab discards the preview. **Restore defaults** previews the saved defaults in a project or factory settings elsewhere.

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-54 | Set UI scale | `Ctrl+,` | Appearance → Text and fonts → Text scale. Adjust the whole interface from 50% to 400% using a slider or exact entry. Show the effect immediately. |
| ACT-55 | Increase UI scale | `Ctrl++` | Appearance → Text scale → Increase. Raise the scale by 12.5 percentage points, up to 400%. |
| ACT-56 | Decrease UI scale | `Ctrl+-` | Appearance → Text scale → Decrease. Lower the scale by 12.5 percentage points, down to 50%. |
| ACT-57 | Reset UI scale | `Ctrl+0` | Appearance → Text scale → Reset to 100%. Keep pane and column preferences. |
| ACT-58 | Set panel proportions | `Ctrl+Alt+L` | Layout → Group sizes. Drag splitters or edit the corresponding proportions. Show the affected groups before applying. |
| ACT-59 | Reset panel layout | `Ctrl+Alt+0` | Layout → Reset proportions. Reset the current group sizes while keeping open tabs, saved layouts, UI scale and column widths. |
| ACT-60 | Color scheme | `Ctrl+Alt+T` | Appearance → Colors and layout → Theme. Preview fourteen palettes with a default or custom accent. Set the divider width, border contrast, alternating rows and spacing separately. |
| ACT-61 | Monospace font | `Ctrl+Alt+F` | Appearance → Text and fonts. Search installed monospace families and styles, preview the selected face and keep system and bundled fallbacks. |
| ACT-62 | Set column width | `Ctrl+Alt+C` | File list → Columns → Width. Resize by dragging, adjust one width inline or choose Auto. Keep the affected column visible. |
| ACT-63 | Fit columns to loaded rows | `Ctrl+Alt+W` | File list → Columns → Fit loaded rows. Fit headers, sort indicators and loaded values, including the small buffer of adjacent rows. |
| ACT-64 | Reset column widths | `Ctrl+Alt+X` or `F9` → `resetcolumns` | File list → Columns → Reset widths. Restore defaults for this tab and preserve edits to the filter, query and destination. |

## Help and actions

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-65 | Keyboard and safety help | `F1` | Top bar → Help. Open contextual shortcuts, a searchable action guide, the status legend and file safety rules without replacing Details. |
| ACT-66 | Statistics / balance | `Ctrl+B` | Project → Balance. Show scope, exact bytes, verified coverage, repetitions, unverified data and remaining work. Open the contributing rows or pin a Statistics panel for this scope. |
| ACT-67 | Text command | `F9` | Top bar → Actions → Command mode. Retain typed commands and suggest valid arguments. Display the target and any required approval before action. |
| ACT-68 | File status legend | — | Help → Status legend. Explain each label, symbol and color in the current view. Make the same explanation reachable from the status itself. |

## Switching tabs

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-69 | Disk Usage workspace | `Ctrl+Tab` | Project, source, folder, results, selection or virtual output menu → Disk Usage. Open the named chart as its own tab. `Ctrl+Tab` now switches recent tabs across groups. |
| ACT-70 | Curation workspace | `Ctrl+Tab` | Explorer → Source → Files or Virtual output → Files. `Ctrl+Tab` returns to recent tabs, including the last file view, without disturbing other groups. |

## Disk Usage

| ID | Original action | Original key or command | Proposed location and result |
|---|---|---|---|
| ACT-71 | Rings chart | `R` | Disk Usage → Chart → Rings. Match branch colors to the tree and distinguish touching sectors with alternating shades. |
| ACT-72 | Treemap chart | `T` | Disk Usage → Chart → Treemap. Preserve the chart root, depth and scope. |
| ACT-73 | parent directory | `Backspace` | Disk Usage → Parent. Return to the previous level, restoring the selected child and scroll. |
| ACT-74 | source root | `Ctrl+Home` | Disk Usage → Root breadcrumb. Restore the original view scope as the 100% reference. |
| ACT-75 | fewer chart levels | `[` | Disk Usage → Depth → Decrease. Stop at one level and keep the root unchanged. |
| ACT-76 | more chart levels | `]` | Disk Usage → Depth → Increase. Stop at five levels. Tiny entries remain in the tree and totals. |
| ACT-77 | all / keep candidates | `Ctrl+F` | Disk Usage → Scope. Toggle All entries and Keep candidates. Keep the comparison set stable and label the active filter. |
| ACT-78 | visible columns | `Ctrl+Alt+C` | Disk Usage → Columns. Choose logical size, share, distinct bytes, repeated bytes, file count and unverified values. Keep Name visible. |
| ACT-79 | fit column widths | `Ctrl+Alt+W` | Disk Usage → Columns → Fit visible rows. Fit all displayed analysis columns without scanning files. |
| ACT-80 | sort column | `Ctrl+S` | Disk Usage → Tree → Sort. Select a metric and direction for the complete current directory. |
| ACT-81 | reverse sort | `Ctrl+Shift+S` | Disk Usage → Tree → Reverse. Preserve selection and chart root. |
| ACT-82 | Scroll up one screen | `Ctrl+PgUp` | Disk Usage → Tree → Scroll up one screen. Keep expansion state and scope. |
| ACT-83 | Scroll down one screen | `Ctrl+PgDn` | Disk Usage → Tree → Scroll down one screen. Keep the chart and scope totals unchanged. |
| ACT-84 | previous occurrences | `Ctrl+Alt+PgUp` | Disk Usage → Selected file → Scroll the following Preview up one screen to review earlier locations. |
| ACT-85 | next occurrences | `Ctrl+Alt+PgDn` | Disk Usage → Selected file → Scroll the following Preview down one screen. Show the source for each matching path. |
| ACT-86 | reveal in Curation | `F3` | Disk Usage → Reveal in Files. Open the contributing source path or virtual output in its own context. Keep the pinned folder and unrelated marks unchanged. |
| ACT-87 | panel proportions | `Ctrl+Alt+L` | Disk Usage → Layout. Cycle tree and chart proportions or drag the dividers. Retain a readable stacked view at large scales. |
| ACT-88 | rebuild index | — | Disk Usage → Analysis → Recalculate. Use the saved catalog or plan without reading source files. Show progress and label affected totals as updating. |
| ACT-89 | cancel analysis | `Esc` | Disk Usage → Analysis → Cancel. Stop the visible analysis after closing any overlay. Keep the last complete result only if its inputs are still current. Otherwise display Incomplete. |

## Additional interactions outside the original menu

| ID | Place | Interaction and expected result |
|---|---|---|
| AUX-01 | Home and folder chooser | `Alt+S` browses for a source. `Alt+D` browses for an archive or a target at the appropriate step. Scroll one continuous list with hidden folders, full paths and correction messages. The exclusions chooser also accepts files. `Ctrl+Enter` accepts the current choice. It never authorizes copying by itself. |
| AUX-02 | Sources → Scan scope | Enter or browse to a path. Add or remove an exclusion by mouse or keyboard. Show paths already covered by a listed parent. Show the impact on linked projects before a shared catalog refresh or exclusion. Restoring coverage requires a scan. |
| AUX-03 | Compare → Sources | Checking a source changes only the comparison scope. Opening a source changes only what is being browsed. Open a graph line, matrix value or group to inspect contributing files and return without losing scope. |
| AUX-04 | File lists | Click to focus. Ctrl-click toggles a mark. `Insert` toggles and advances when possible. Mark or invert visible rows from Selection. Use Mark all matching results to include matches outside the viewport. Show marked, hidden and total counts. Include hidden marks only by explicit choice. |
| AUX-05 | File navigation | Up and Down move focus one row. Page Up and Page Down move focus one screen. Home and End reach the first and last entries. Right enters a folder. Left or the parent row returns to its parent. Double-click opens a folder or launches an available regular file. |
| AUX-06 | Quick inspection | Hover shows locations without taking focus, changing marks or replacing the selected preview. Keyboard selection exposes the same details. The inspector identifies original, alternate byte supplier, planned output and verified archive copy separately. |
| AUX-07 | Lists and text panels | The wheel scrolls the pane under the pointer. Shift-wheel pans horizontally. `Alt+Left` and `Alt+Right` pan file tables. Drag a scrollbar or click its track to move a viewport. **Appearance → Scrollbars** sets widths and vertical visibility separately for files and other panels. Long text and paths remain readable. |
| AUX-08 | File headers and dividers | Click a heading to sort, then click again to reverse. Drag a column edge to resize. Double-click it to fit visible values. Drag a pane separator to resize or double-click to reset only that split. |
| AUX-09 | Preview, Details and Activity | Arrows pan and scroll, page keys move by viewport, Home and End reach the limits. In Preview or Details, Escape restores the owning file pane. In Activity, hiding or filtering the panel leaves logging active. |
| AUX-10 | Disk Usage tree and chart | Space or Right expands a branch. Left collapses or ascends. Enter or double-click enters a folder or reveals a file. Tab switches tree and details. `Ctrl+D` focuses details. `Ctrl+Enter` reveals in Files. `Alt+Left`, Up, the ring center and breadcrumbs navigate back. Hover shows size and share. |
| AUX-11 | Appearance → Text and fonts | Type to filter and scroll through matching faces. `Ctrl+U` clears the query and `F5` refreshes installed fonts in the background while the tab has focus. Arrows preview faces. Double-click or Apply confirms all changes. Cancel preserves the previous choice. |
| AUX-12 | Menus and dialogs | Tab and Shift+Tab move focus. Arrow keys navigate choices. Enter activates the focused control. Escape cancels. In physical removal, Cancel starts focused, Left and Right change the choice and Space activates it. Keep buttons visible while long messages scroll. |
| AUX-13 | Jobs and Recovery | Select a waiting source once for all affected files. Offer Locate, Retry, Work on available files and Pause. On restart show finished, uncertain and pending work separately. A disconnected target suspends writes until rechecked. |
| AUX-14 | Archive → Open or rebuild | Open the tree of recorded original paths with sources disconnected. Import a nextgen portable index only into an empty nextgen archive. Display imported outputs as unchecked until audit. Show failed verification and missing mappings alongside their original paths. |

## Database verification

**Verify database** is available from a source catalog, project or archive record and from the command palette. The CLI exposes the same read-only action for an explicitly selected file. Show role, publication, progress, checked and unchecked sections and actionable findings. Allow cancellation. Distinguish an unavailable linked catalog from damage to the selected file. A file-level audit of archive payloads has its own command. Neither operation grants permission to repair or to run advisory analyses.

### Platform notes

The primary action map targets Linux. The Windows reader provides separate commands for native scanning, saved drafts, approved projects and archive ledgers. **Restore original tree** opens from the active archive summary on Windows. The desktop reports unsupported metadata and blocks conflicting output names. See [Windows workflows](../../engine/windows/README.md) for the supported subset. The macOS application uses the shared desktop. Window placement and available fonts depend on the host.

## Baseline references

[Startup](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_startup.c) · [Keyboard and pointer handling](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_input.c) · [Prompts and commands](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_controller.c) · [Usage controls](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_usage_input.c) · [Font picker](https://github.com/noderblade/CCurate/blob/bee5084/src/gui/gui_fonts.c) · [User guide](https://github.com/noderblade/CCurate/blob/bee5084/USER_GUIDE.md)
