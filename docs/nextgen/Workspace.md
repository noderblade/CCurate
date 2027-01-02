# Working with groups

Each project starts with three groups. Sources normally open in the main group, Virtual output on the side, and Preview and the activity shortcut below. Empty groups collapse so the other views can use their space.

The desktop runs up to three expensive read requests at a time, including ordered searches, disk usage and comparisons. Visible tabs take priority over background reads awaiting a slot. Navigation, previews and project changes can proceed without waiting for a slot. Closing a tab or replacing a pending listing cancels its request.

## Start from Home

On Home, press **Ctrl+N** for a new project or **Ctrl+O** to open one. Use **Ctrl+1** to index a mounted source, **Ctrl+2** for a catalog or **Ctrl+3** for an archive. Press **Enter** to move to the next field and to submit the final field. **Esc** dismisses the form. **Ctrl+W** closes a standalone archive.

Home and File check paths in the background. Editing a field or dismissing the form cancels the pending submission, even when a disconnected mount takes time to respond.

**Alt+S** browses for a mounted source. **Alt+D** browses for an archive or the copy destination. To select a separate restore folder, focus the Restore folder field first. Type an absolute path and press **Enter** to list its subfolders, including hidden ones. **Up** moves to the parent folder. Scroll the list continuously. Double-click a folder to enter it. **Ctrl+Enter** checks the selection or typed path and fills the field. The exclusions chooser also lists files. **Esc** cancels. Selecting a folder never starts a scan, copy or restore.

On Home, use **Reopen project** for the last project or choose an existing project file. Three additional entry points work from a fresh start.

- **Index a mounted source** checks the selected root and your chosen new project file before creating a workspace. Choose the catalog location and optionally exclude files or folders before starting the scan.
- **Open catalog** links a nextgen catalog in a new project file you choose. Files opens offline. To use an existing project instead, choose **Add source** there.
- **Open archive** accepts an archive root without a project. Verify the archive database, inspect recorded outputs or choose a separate restoration folder. Opening the archive leaves the last project available from Home.

## Use File without leaving your project

Choose **File** or **CCurate** in the top bar. Both focus the same File tab, keeping your other tabs, draft notes and running jobs open. **Ctrl+W** closes just this tab. The File form is temporary and stays out of saved layouts.

- **Save workspace** records the current layout. **Add source** opens the scan and catalog attachment controls. **Open archive** opens the archive view in this workspace.
- In File, **Ctrl+N** opens **New project** and **Ctrl+O** opens **Open project**. Enter the details and use **Save and create project** or **Save and switch**. CCurate saves the current layout and checks the incoming project before replacing the workspace. A failed switch leaves the current project and form available for correction.
- Choose **Close project** then **Save and close** to return to Home. **Esc** dismisses an open File form or closes the File tab when no form is active. Finish pending project changes and save or discard any edited notes before closing or switching projects.

## Review activity

The **Attention** menu in the status bar lists missing or changed catalogs, conflicting mounts, scopes awaiting a scan, unverified files and incomplete metadata. The last two figures count separate issues that can affect the same path. Open a row to inspect paths and reasons in **Scan**. With the source connected, you can retry an eligible file individually or check eligible files across the list and choose **Retry selected**. The checks stay in place as you scroll. **Jobs** also links to the affected source, including when a removed exclusion requires a new scan.

Press **Ctrl+L** to open Activity. Scrolling down pauses the visible records. Filtering or refreshing Jobs preserves that snapshot while new messages continue to reach the log. Press **Ctrl+Shift+End** to follow the latest messages. If the private log becomes unavailable, a warning appears even while paused. Check the indicated directory and disk space, then reopen the project to resume saving new messages. Messages recorded only in memory will be lost on close.

## Arrange views around your work

Choose a docked tab and open **Layout**. In the **Group** section choose **Left**, **Right**, **Above** or **Below** to open an independent view of the same location. You can split any docked group again, including one you just created. The workspace supports up to 64 groups including the three built-in groups. Closing the last tab in a nested group frees its slot for reuse.

For example, split a source folder to the right, navigate to a different directory in that view, then split it below and drag a Disk Usage tab onto the lower tab strip. The original source stays in view. Splitting copies the current location, filters, ordering and selection where applicable. Batch checkmarks and unfinished forms stay in the original tab. Moving a tab keeps its live contents.

| Action | Keyboard |
| --- | --- |
| Split the current view at a chosen edge | `Ctrl+Alt+Arrow` |
| Focus the next or previous occupied group outside Preview, Details and Disk Usage | `Ctrl+Alt+Page Down` or `Ctrl+Alt+Page Up` |
| Move the current tab to the next group | `Ctrl+M` |
| Search installed monospace families and faces | Ctrl+Alt+F, then type to filter. Ctrl+U clears, F5 refreshes and arrows preview the choice. Enter or double-click to apply, Esc to cancel. |
| Inspect project, catalog and planned payload sizes | `Ctrl+Alt+I` or Index in the status bar |
| Show or hide Project Explorer | `Ctrl+Alt+H` or `explorer` in the command picker |
| Focus Project Explorer and return to the active group | `Ctrl+Alt+J` then `Esc` |
| Maximize a docked group or restore its neighbors | `Ctrl+Alt+Space` |
| Merge a nested group's tabs into its parent group | `Ctrl+Alt+Enter` |
| Float or dock a non-main group | `Ctrl+Shift+M` |
| Switch to the most recent tab | `Ctrl+Tab` |
| Switch between a source and Virtual output outside text fields | `Tab` |
| Move Explorer to the opposite edge | `Ctrl+Alt+E` |
| Pin or unpin a tab against closure | `Ctrl+Alt+P` |
| Scan a connected source incrementally or rehash all included files | `Ctrl+R` or `Ctrl+Shift+R` |
| Sort the current Files view or reverse its order | `Ctrl+S` or `Ctrl+Shift+S` |
| Reset file or search column widths | `Ctrl+Alt+X` |
| Save the current workspace in any view | `Ctrl+Alt+S` |
| Save a named layout | `Ctrl+Alt+N`, enter a name, then `Enter` |
| Edit project notes or switch projects | **Project** or `Ctrl+O` outside the File tab |
| Open keyboard help and the status legend | `F1` |
| Save and exit | `F10` |
| Close a tab | `Ctrl+W` |

Drag dividers to resize panes. Drag a tab to another group's tab strip to move it. To create a new group with a live tab, drag it to the left, right, top or bottom edge of a docked view. Release when the blue edge appears. Keep at least one other tab in that view when splitting the same group. **Split active view** remains a shortcut to put a second view in the side or main group. **Output left** and **Output right** swap the two top-level branches with their nested views. Close a floating window to dock it. Dock a floating group before splitting it.

Save with `Ctrl+Alt+S`. Reopening a project restores its split directions, divider positions, occupied tabs, active group, maximized view, locks and floating groups. If the window size changes between sessions, CCurate scales horizontal and vertical dividers to the available space. Explorer normally keeps its width. **Layout → Save as** also stores these arrangements as named layouts within the project.

In **Project Explorer**, click a source name to open its root in a **Files** tab. With the source focused, **Enter** does the same. Browse folders and files in that tab, even when the drive is offline. Clicking the source again from a subfolder returns to the root. **Alt+Shift+Left** takes you back to the subfolder.

The chart button beside a source shows or hides its statistics. Choose **⋮**, right-click the source or press **Shift+F10** for Files, Disk Usage, Scan and Details. Each command also has an **Open to the side** option. Source details show the catalog path, source UUID, mount identity and inventory without changing the catalog. For a missing catalog, click the source name to locate it.

Choose **Remove from project…** in the source menu, Details or Scan to review the effect of unlinking a catalog. With a source selected, **F9** followed by `unlink` opens the same review. Check the source UUID and catalog path, especially when labels match. See [catalog links](Refresh.md#catalog-links-and-relocation) for plan dependencies and the scope of the change.

Use **Project** to save notes with the project or switch directly to a different project. The switch saves your current layout first. A remembered destination only fills in the path. Review it again before copying.

## Scroll results and mark files

Column headings stay above the scrolling rows in Files, Find, Virtual output and Disk Usage. Move horizontally to reveal more fields. The headings follow the fields. At the top or bottom, further scrolling in that direction leaves the rows in place. The source inventory and comparison tables have their own scrolling areas.

In **Files**, **Find** and the **virtual output tree**, scroll with the wheel, touchpad or scrollbar. More rows load automatically. In Find, the applied search and sort order cover the full result set. Scrolling keeps the same query, scope and marks.

In Files and Find, use **Up** and **Down** to move focus by one row or **Page Up** and **Page Down** to move it by one screen. **Home** and **End** reach the first and last results. Use **Ctrl+Page Up** or **Ctrl+Page Down** to scroll one screen without moving focus.

- Press **Space** to toggle the focused row’s mark. **Insert** also advances to the next row when possible.
- **Selection → Mark visible rows** includes partly visible rows. **Invert visible rows** (`*`) toggles marks in that same area. Both leave offscreen marks alone.
- The hidden count updates as you scroll. **Keep visible only** removes all marks outside the viewport, including rows still loaded above or below it. **Include hidden** keeps those marks in the operation. Statistics and Disk Usage follow the visible subset until you include the hidden marks.
- **Mark all matching results** includes every match for the current filter, even those you have yet to scroll to. **Clear marks** removes all marks in the active tab, including hidden ones.

## Appearance

![GTK settings tab with live layout and typeface previews](images/appearance-gtk.png)

Click **Appearance** or press `Ctrl+,` to open a settings tab. Opening it again returns to the same tab. Changes preview across the workspace. **Apply** or `Ctrl+Enter` accepts them. **Cancel**, Escape or closing the tab discards them. Saving the workspace during a preview keeps the last accepted settings.

- **Colors and layout** offers fourteen themes. Use the theme's accent or choose Blue, Deep red, Teal or Amber. Adjust **Divider width** from 8 to 20 pixels (default 12). Turn on stronger panel borders, alternating file rows or compact spacing independently. The sample rows show how the colors work together.
- **Text and fonts** offers text scale and a searchable typeface picker. It starts with the built-in choices and the active family. Use **Browse fonts**, press `F5` or type in the filter to load installed monospace styles in the background. Scroll through matching faces without changing the preview. `Ctrl+U` clears the filter. Arrow keys preview a face. Double-clicking a face applies the entire preview.

The **Shortcuts** list expands and contracts with the window. Use **Toolbar** to arrange commands, **Shortcuts** to [remap the keyboard](Actions.md#customize-keyboard-shortcuts) and **Theme editor** to [create a palette](Themes.md). **Import & export** transfers the complete preview, including keyboard and toolbar settings, in a separate file.

From Home or a standalone archive, **Apply** saves defaults for Home and new projects in the local configuration directory (`$XDG_CONFIG_HOME/ccurate/appearance.ini` on Linux, normally `~/.config/ccurate/appearance.ini`). Within a project, accepted changes travel with its saved workspace. **Restore defaults** previews the local defaults in a project and factory settings on Home or in a standalone archive.

Choose **Monospace** for the system default. The packaged desktop includes the Roboto Mono subset and its OFL license. On Linux the application registers the font with Fontconfig for its own process. Other hosts use the font map when supported. A missing named family falls back to Roboto Mono when available, then to the system monospace family. The bundled subset does not cover every script.

### Text sizes and icons

In **Text and fonts**, set **Interface**, **Explorer** and **File lists** independently from 9 to 28 pixels. All three start at 14 pixels. **Text scale** multiplies all three sizes. Use **Ctrl++** or **Ctrl+−** to zoom from 50% to 400%. **Ctrl+0** restores 100% and keeps your three base sizes.

In **Colors and layout**, use **Icon scale** to make icons smaller or larger without changing text. Set it from 50% to 250% with the slider or number field. **Reset** next to this field returns icons to 100%. Icons follow their area's text size and the global zoom. The desktop limits regular icons to 8–96 pixels, window controls to 8–32 pixels and menu arrows to 8–40 pixels.

[See larger icons at 100% text zoom](images/icon-scale-gtk.png) in the same workspace.

**Show file type icons** starts enabled in Files, Find and the virtual output folder tree. Folder icons use the recorded entry kind. File icons use the filename extension as a visual hint. This works offline and never reads file contents. Unknown types use a plain page. Hiding these icons leaves navigation, sort indicators and action icons in place.

Files and Find store column widths at 100% zoom with a 14-pixel file font. Changing **File lists** or the global zoom resizes visible and inactive tables while keeping the saved proportions, current query and marks. Drag a column edge or double-click to fit the loaded rows at the current size. This includes the small buffer of adjacent rows.

In **Appearance → Scrollbars**, set the width for **Files and folders** and **Other panels** independently. File lists start at 16 px and panels such as Project Explorer at 12 px. Use the slider or enter a value from 8 to 36 px. Each category has its own switch to keep vertical scrollbars visible even when the content fits. Both start off. Horizontal bars use the same thickness and appear only when content overflows. Apply saves both choices. Escape restores the previous appearance.

The bottom status bar stays on one line. When text exceeds the available width it ends in an ellipsis. Hover to read the full message. At high magnification use the scrollbars on the top bar, folder tools and action rows to reach commands beyond the edge. Menus scroll independently when their contents exceed the available space. Use **Ctrl+Alt+Space** to maximize the current group.

### Toolbar and title bar

![Toolbar editor showing pinned commands and the More menu list](images/toolbar-gtk.png)

The GTK workspace opens with commands and window controls on one line. Drag the project name to move the window. Double-click it to toggle maximization where supported by your window manager. Fullscreen moves commands into the workspace until the title bar returns.

Open **Appearance → Toolbar** or choose **Customize toolbar** under **More** (the three dots). Clear **Integrate toolbar into title bar** to put commands on a separate row. Clear **Show labels beside toolbar icons** for compact buttons. The **CCurate**, **File** and **Appearance** controls always keep their labels.

Use **+** to pin a command and the up and down arrows to move it. **−** returns it to **More**. All 14 configurable commands keep their keyboard assignments wherever they appear. **Reset toolbar** restores the original six pinned commands, labels and integrated title bar. Use **Apply** to keep the new arrangement.

## Source status and coverage

**Explorer** shows each connection state separately from a missing or changed catalog. **Source details** lists the source UUID, catalog, original path, current binding and the recorded and observed mount evidence. In Files and Find, hover over a source count to see whether each source is online or offline and why. Desktop mount notifications refresh source indicators without launching an inventory or advisory analysis. See [Reconnect a mounted source](Refresh.md#reconnect-a-mounted-source) for the review steps and CLI.

Open **Decisions** for the project, choose **Whole project** or a source and optionally enter a relative folder. **Calculate coverage** compares that scope with the plan. To check completed copies, select **Verify archive** and choose the archive root before calculating. This explicitly reads the matching files. The archive result describes the time of the check. Open a nonzero count to inspect paths or recalculate to update the evidence. Missing catalogs and unresolved observations can leave coverage unknown.

In the archive view, **Compare archive** uses recorded observations and works offline with a detached ledger. **Compare with live check** reads the active archive’s outputs and checks them against saved catalogs. The source disks can stay offline. A file can pass the byte check and still have metadata differences. Missing catalogs or unverified source files can leave archive-only counts unknown. Scroll through **Differences** to inspect the same report. Run the comparison again to refresh it.

**Capacity Planner** accepts GB, TB, GiB and TiB. The archive and other allowances stay in GB for decimal drive sizes and GiB for binary drive sizes. The free-space reserve is a percentage.

## Review one file at a time

Enable **Selection → Advance after adding** in a Files tab. A successful single addition selects the next row in this folder, scrolling it into view if needed. The Unsecured only filter keeps newly planned rows visible. A collision, unchanged plan or marked batch leaves the cursor in place.

Use **Undo** in Virtual output immediately after adding to return the same live Files tab to the previous folder, filter and selected path. The advance setting and Unsecured only filter are saved per view. This shortcut to the last review position lasts for the current session.

## Show unsecured originals

In **Files**, press **Ctrl+F** or choose **Selection → Unsecured only**. Rejected paths and their descendants disappear. The view keeps regular files, unresolved rows and empty directories, along with folders needed to reach them. Planning an output does not secure an original.

To check actual copies, open **Selection**, choose the bound archive root and press **Verify destination before filtering**. Mouse and keyboard scrolling reuse the folder order from that check without rereading the archive. Files shows the local completion time. Refresh, selecting a new folder, changing the name filter or changing the sort starts another check. The source disks can stay offline. A file or empty folder disappears only when the archive records a completed placement for its current original and the destination passes the metadata and content checks. An unavailable archive, a changed record or an unsuccessful check leaves the affected entries visible. Each result reflects the time of its check. After a destination change, refresh to see it. Choose **Stop checking destination** to keep the filter without reading the archive. Closing the tab ends live checks.

**Mark all matching results** and the selection's **Report** use the filtered rows. A whole selection requires another review when destination evidence changes. Folder Statistics, Disk Usage and chart exports follow the same point-in-time selection. They show **Unsecured at Files check** and leave project totals alone. Pin a view to keep that selection when Files is refreshed. Switching to all entries or navigating above the checked folder removes the destination filter. A changed project or catalog requires a fresh check. Saved layouts retain the rejection filter only. Live check results stay in memory and never authorize a copy.

```sh
ccurate directory PROJECT UUID DIRECTORY name "" 0 100 --unsecured
ccurate directory PROJECT UUID DIRECTORY name "" 0 100 --unsecured TARGET
```

The optional target must be the physical archive root. The page header includes the check state, verified original count, uncertain original count and a token for rechecking the same scope. The older `--eligible` option lists candidates outside the plan without consulting a destination.

## Keep an output or chart visible

1. Place the tab in the group you want to reserve. Drag the tab, use its arrow, or press `Ctrl+M` to move it to the next group.
2. Open **Layout** and select **Lock side**, **Lock lower** or **Lock main**. For a nested group, select **Lock** in the **Group** section. You can also press `Ctrl+Alt+G` in the active group.
3. The **Locked** button on the tab strip identifies the reserved group. Select it to unlock. The Layout menu also works for an empty group.
4. Save the workspace with `Ctrl+Alt+S`. Locks survive a restart and are included when saving a named layout.

A new tab uses an unlocked group. For example, locking the side group keeps a new automatic placement from covering the output there. Opening an existing tab still focuses it. A following Preview will skip a hidden Preview in a locked group so the visible tab can stay on screen. If you want a visible preview to stay on one file, use its own pin.

Explicit moves, drag and drop, **Split active view**, **Output left**, **Output right** and layout restoration can place tabs in locked groups. One group must remain unlocked. Unlock another group first if you need to change which one accepts new tabs.

## Recover a layout

**Layout → Undo layout change** or `Ctrl+Alt+Z` restores the previous arrangement once. It covers moving or closing a tab, a completed tab drag, a split, a merge, maximizing or restoring a group, a divider drag, swapping the output, toggling Explorer, locking a group, floating or redocking a group, resetting panes and applying a named layout. **Reset panes** or `Ctrl+Alt+R` restores the default pane sizes, shows Explorer, docks floating groups and unlocks all groups. It moves all nested tabs into the main group and keeps the existing tabs in the three built-in groups.

Applying a named layout keeps pinned tabs, marked batches and unfinished Add source forms. A matching destination tab takes the live view with its current filter, sort and marks. Otherwise the view stays as an extra tab.

Undo keeps live tabs and their local selections. Tabs opened after the layout change stay available. When reversing a split or a named layout, a newly marked Files tab and a new source form stay open to protect pending work. Undo neither changes the copy plan nor launches a scan. Use the separate **Undo** in Virtual output for plan edits.

The one-step undo is local to this open workspace. A project status reload, switching projects, returning Home or exiting clears it. Named layout saves and deletions, ordinary tab selection, text edits, window resizing and independent appearance settings are outside this command. Window placement remains under the desktop window manager.

## Navigate large projects

In Files, press **Ctrl+G** or choose **Path**, enter a folder relative to the source root and press **Enter**. An empty field returns to the root. The catalog lookup works offline. A file name or unknown folder stays editable and leaves the current folder, scroll position and history intact. Change the text or press **Esc** to cancel the lookup.

Reopening a saved workspace restores the state of inactive Files, Overview, Disk Usage and Compare tabs without issuing their initial folder and chart queries. Selecting one starts its query against the current catalog publications. Each [Compare](Statistics.md) tab restores its checked sources, selected pair, graph focus, minimum overlap and matrix position independently, including while the drives are offline. A new combined chart opens at one level in projects with at least one million files. Open a source or increase the depth to rank the folders below it. A saved depth wins over this initial setting.

## Inspect copies without losing the selection

In Files or Find, hover over a **Status** cell to explain the row. Click it, choose **Legend** or run the **legend** command to see all status symbols and their meanings. The same key appears in **F1** help. A verified file has a recorded read in the catalog. Check the archive separately to confirm the copy.

The **Sources** column in Files and Find shows the count and up to three Explorer labels. Hover over the count for the first twelve source names and connection states. Scroll through **Known locations** in Details for all recorded paths. The labels follow the current project order and carry no identity outside it.

In **Files** and **Find**, hover over a repeated file name to see a sample of up to six paths across available project catalogs. This lookup runs on demand and reads the catalogs only. It leaves the selection, destination and current tab alone. The total shown in the tooltip is project-wide, even when the row belongs to a comparison of selected sources.

At 150% zoom and above, the hover panel is limited to three lines so it fits the workspace. A repeated name shows an alternate source and path when the lookup completes. Choose a file to inspect all known locations. Sorting this list returns it to the top and leaves the parent list in its current order. Select a path there to pin its indexed metadata. In a split workspace, pins stay on their selected originals and an unpinned Preview follows the current selection. Press **F3** on a file to explicitly bring up a following view. For an eligible original outside the plan, edit the suggested output name before choosing **Add this original to plan**.

In Preview and Details, **Open original** or **Ctrl+Enter** hands the live file to its default application, which may edit it. Hover over the button to see the absolute path before opening it. For an offline source, use **Locate source** to review the mount first.

Preview and Details distinguish the indexed original, its planned output, the chosen original for metadata and an eligible potential byte supplier. Expand **Archive copy**. **Read archive history** shows the recorded output and actual supplier, including when a different original provided the bytes. This check also works with a detached ledger. **Check archive copy** reads the connected output and verifies the digest, length and recorded metadata. When the project is bound, the archive UUID must match before reading the file. Changing the path or selection removes the result.

**Indexed SHA-512** shows the complete recorded digest in Preview, File Details and file Statistics. Select the text or use **Copy SHA-512** for all 128 hexadecimal digits without spaces. This works offline and does not reread the file. The panel explains when no verified hash is available. **Archive SHA-512** identifies the archive record in a verified copy preview. Expand **Indexed metadata** for the original times and ownership.

The separate media reader recognizes JPEG and PNG by signature. It uses
libjpeg and libpng for input and libpng to return every preview, including
PDF pages rendered by Poppler. For GIF, WebP, TIFF and BMP, a missing or
failed pixbuf loader can fall back to the first image using FFmpeg. That
fallback accepts regular files up to 128 MiB and 64 million pixels.
JPEG and PNG previews require fewer than 200 million source pixels.
For JPEG, PNG and PDF, the helper checks the open file and the original
path again after decoding. If the file changed or was replaced during
that read, refresh the source before retrying. These checks cover one
read and do not compute a new digest.

Select the diagnostic text in the preview panel to copy it. A decoder
failure shows the file, helper, page or frame index, process outcome,
elapsed time, reply length and available error output. A helper timeout
also identifies the active stage. The CPU budget is 10 seconds and the
helper deadline is 18 seconds. The desktop stops waiting for startup or
unfinished pipes after 22 seconds. Check paths for private information
before sharing a diagnostic.

On a connected source, **Show hex** reads the live file in 256-byte ranges in the background as you scroll. For a direct jump, type a decimal byte offset or a hexadecimal offset such as `0x1000` and press Enter. **Ctrl+X** switches views outside editable fields. The byte view reports differences in size or timestamps, but reading a range cannot confirm the full digest. A missing source leaves the indexed details available.

```sh
ccurate locations PROJECT UUID RELATIVE_PATH 0 100 --details
ccurate locations PROJECT UUID RELATIVE_PATH 0 100 --inspect
ccurate hex PROJECT UUID RELATIVE_PATH 4096
```

In Files, use **Selection → Original archive paths** or **Ctrl+H** outside an editor to open the executed archive at the same source UUID. If no archive is selected, choose one in the Archive root field. Press **Ctrl+H** again or select **Return to Files** to focus the same tab, preserving its selection and folder. Choose **Preview copy** on a recorded file. The application checks the connected archive UUID, recorded path, live bytes and selected metadata before starting the media helper. **Ctrl+Enter** on a verified preview rechecks the file before handing it to the default application. An external program may edit the file. Detached indexes and unchecked imports are for inspection only.

Use **Manage files** for physical changes to the archive bound to the current project. **F6** reviews a physical move, **F7** reviews creating one directory and **Ctrl+Delete** reviews removing a single eligible file. Confirmation is separate and begins on Cancel. Read [Archive recovery](Archive.md) before testing physical changes.

### Windows archive recovery

In the Windows reader, open the active `.ccurate/archive.ccr` ledger and choose the local archive root. Expand **Restore original tree**, enter a recorded source UUID and optionally a relative subtree, then choose a separate existing working folder. **Preview restore** checks the selected contents and reports free space, conflicts, inaccessible placements and metadata limits. **Restore and verify** is available only after a successful review. A changed input requires another preview. Unsupported Windows names must be recovered on a compatible filesystem. A cancelled restore may leave verified files in the working folder. Inspect it before repeating the operation.

## Commands and display recovery

![Searchable GTK actions with icons and keyboard shortcuts](images/actions-gtk.png)

Use **F2** to find actions by name, shortcut or effect. A disabled action explains which view or selection it needs. **F9** accepts a command such as `scale 112.5`. Escape returns to the originating tab. Use `Ctrl+Alt+T` in a project to focus the theme or `Ctrl+Alt+F` to search fonts in the [Appearance tab](#appearance).

**Ctrl+Shift+T** reopens a tab when closing it was the last undoable layout change. Project changes invalidate old views. When a display disappears the workspace docks the affected windows and retains the floating sizes. **Layout → Restore floating groups** reopens the groups. The compositor determines their placement.

## Measuring a filtered set

1. Open a source in Disk Usage. Choose a grouping such as **Modified year (UTC)**.
2. Enter a Find expression such as `? ext:raw,cr2 year:2008..2015 sources:1 plan:out`. Choose a measure and press **Apply**.
3. Select a group to review its matching paths. **Back to groups** retains the expression. An empty query measures all files under the selected folder.
4. **Potential plan growth** counts distinct verified nonempty content missing from the plan. **Repeated bytes** excludes unverified lengths. A single content group can appear in several buckets. Read the overall totals for the union.

In Files, Right opens the focused folder and Left returns to its parent. Alt+Left and Alt+Right pan the file table. Use Alt+Shift+Left and Alt+Shift+Right for folder history. In Preview and Details, arrows pan the view, Page Up and Page Down move by a viewport, Home and End reach the limits and Esc returns to the owning tab. The same scrolling keys work on the focused activity log. **Ctrl+Alt+Page Up** and **Ctrl+Alt+Page Down** scroll Preview or Details one screen. In Disk Usage, select a file and use those shortcuts to inspect its locations in a following Preview.

In the folder tree, press **Ctrl+S** to choose an order and **Ctrl+Shift+S** to reverse the whole directory. **Ctrl+Alt+C** chooses columns and **Ctrl+Alt+W** fits visible rows without reading source files. **Ctrl+Alt+L** cycles split sizes and stacked mode. **Backspace** returns to the parent folder and **F3** opens the contributing context. A selected item may be outside the visible rows after a sort. Use **Ctrl+Page Up** and **Ctrl+Page Down** to scroll the tree one screen at a time.

Use **Right** or **Space** on a branch with an expander to show its children. Open the folder to scroll through all its entries. **Right** on an expanded entry focuses its first child. **Left** collapses the branch or returns to its parent. **Enter** opens the folder or shows a file's locations. **Ctrl+Enter** reveals the focused entry in Files or the virtual output. **Ctrl+D** focuses the chart details. **Tab** moves between a focused branch and its details. **Shift+Tab** leaves the pair in reverse focus order.

The chart and tree show the share of the parent in the active measure, either bytes or file count. The chart and scope totals remain fixed while you scroll the tree, groups or member list. Gray represents the share outside the labeled segments. Hovering over a branch leaves the selected path intact. Click **Up**, press **Backspace**, or click the center of the rings to go up one level. **Alt+Left** returns to the preceding chart scope when a drill-down skipped intermediate levels.

## Reviewing the scope of a new scan

In **Add source**, choose the mounted root, enter a source name and choose a new catalog path outside the source. **Scan entire source** starts immediately with an empty exclusion list. The comment is optional.

To skip a file or folder, type its path relative to the mounted root or use **Browse paths…** to select it in the same chooser as the root. An absolute path must be inside the root. Choose **+ Add** or press **Enter** to put the path on the list. Clear any unfinished entry before scanning. New paths appear at the top of the scrollable list. Use **− Remove** on a row to undo that exclusion.

**Scan with exclusions** skips listed files and the entire contents of listed folders. **Covered by parent** marks a rule that takes effect independently again if you remove its parent. Opening an earlier scan setup restores its saved exclusions without starting a scan. If you change the root, restore the original location or clear the previous rules before continuing.
