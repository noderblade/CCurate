# UX research appendix · The project workspace

The second review addresses how to keep several disks, their analyses and a proposed destination visible together. The references describe established interactions and evidence about graph reading. The choices for CCurate are proposals to test with the [usability trials](Usability.md).

## What to borrow from development tools

| Reference | Observed behavior | Application to file curation |
|---|---|---|
| [VS Code multi-root workspaces](https://code.visualstudio.com/docs/editing/workspaces/multi-root-workspaces) | A saved workspace groups folders. Tab labels can include the containing folder, especially when filenames collide. | A named CCurate project groups independent source catalogs with the intended output. Use the same short source label in the tree, tab, breadcrumb and preview. Even two sources called “Backup” remain distinguishable. |
| [VS Code custom layout](https://code.visualstudio.com/docs/configure/custom-layout) | Tabs can move into groups. Splits to the left, right, above or below are available through both dragging and commands. A group can temporarily occupy the main area. | Open Disk Usage for A and B side by side. Keep each root, chart depth and scale local to its tab. Allow a chart to expand temporarily. Restoring the split returns the original arrangement. |
| [Visual Studio docking and layouts](https://learn.microsoft.com/en-us/visualstudio/ide/customizing-window-layouts-in-visual-studio?view=visualstudio) | A shaded preview shows the drop location. Saved layouts can be named, recalled and reset. | Show the resulting split before the user drops a tab. Dropping in the center joins that group. Offer the equivalent move in the tab menu. A layout change affects the view alone. The pinned output path and project decisions stay put. |

**Keep source context independent of position.** Moving a tab changes where it appears. Only a deliberate change of source, output folder or comparison scope changes what the user is working on. A Preview that follows focus names its owner. A pinned Preview keeps that label and content while another tab has focus. Closing a Scan tab leaves its job visible under its source and in Jobs.

## Which overlap view answers which question?

[Ghoniem, Fekete and Castagliola](https://mohammad.ghoniem.info/research/ivs-usability-2005.pdf) compared seven graph-reading tasks. A matrix performed better on most of their tasks for larger graphs, while tracing paths favored node-link diagrams. Their experiment did not evaluate weighted disk overlaps. It provides a reason to test both views, with no automatic cutoff based on disk count.

| Question | View and interaction |
|---|---|
| Which sources share the most with D? | In the **graph**, focus D to emphasize its neighbors. An undirected line represents identical content shared by its endpoints. Width encodes distinct shared bytes. Label the visible relationships in GiB and keep exact figures in a keyboard-accessible list. |
| How much do D and E share? | Select the line or the matching **matrix** cell. Both open the same contributing groups. Show the common bytes once, plus coverage relative to D and relative to E. A weighted link expresses no copy direction. |
| Which pairs are small or absent? | The matrix exposes all 45 possible pairs for ten sources. Keep headers fixed. A graph threshold hides lines only. Show how many were hidden, preserve node positions and distinguish verified zero from incomplete evidence. |
| What exists on three or more sources? | Group content by its count of distinct sources. Allow a separate count of original paths. Use [UpSet-style exact intersections](https://upset.app/) for a specific combination of sources. Every bar opens its underlying groups. |

**Why two counts matter.** A verified 4 GiB video appears twice on A and once each on B and C. A has 4 GiB of local repetition and 4 GiB shared with the rest of the project. Each of the three source pairs shares 4 GiB. The video contributes 4 GiB once to the three-source bucket and once to the four-path bucket in the alternate view. Adding the three edges would overstate distinct content. Narrowing a comparison to A and B changes the counts in that view while the project tree still reports all three sources.

## Cataloging and archival precedents

The closest precedents cover different parts of the same job. Virtual Volumes View lets people arrange files from several disks into one tree. File Hunter adds cross-drive duplicate review and consolidation. Katalog previews work using offline catalogs. The critical question for CCurate is whether the user can finish designing the result before choosing a destination or reconnecting any source.

The observations below come from product manuals, project documentation and published screenshots. They describe documented behavior. No product was benchmarked against a 17-million-file catalog.

## What the products show

| Product and primary source | Documented interaction | Why it matters |
|---|---|---|
| [Virtual Volumes View](https://www.fsoft.it/VVV/) | Physical, virtual and search views coexist. A virtual folder can mix disks and a file can belong to several folders. | One file can have several intended placements. Counting placements alone overstates the amount of distinct content. |
| [File Hunter](https://github.com/zen-logic/file-hunter/blob/main/docs/FEATURES.md) | Named locations remain browsable offline. Badges expose duplicates in the file list. Consolidation offers a preview and records original paths. Its move mode replaces duplicates with stubs. | People can see redundancy during normal browsing. Consolidation also needs an explicit policy for originals. |
| [dupeGuru](https://dupeguru.voltaicideas.net/help/en/results.html) | Each group has a changeable reference file. Selection, marking and the reference role are distinct. Details compare the focused file with the reference. | Browsing a group should never silently change which name or metadata will be kept. |
| [GNOME Disk Usage Analyzer](https://help.gnome.org/baobab/pref-view-chart.html) | Rings and treemap encode size. Selecting a segment or rectangle makes its folder the new chart root. | Both views can answer the same question at different levels of detail. |
| [DaisyDisk](https://web.daisydiskapp.com/guide/4/en/UnderstandingSunburst) | Small segments are grouped. A sidebar reveals their individual contents. The center returns to the parent. | A readable overview can still provide access to every small file. |
| [YoYotta](https://yoyotta.com/help/projectBrowser.html) | Users browse snapshots offline and see partial folder selections. Copy records accumulate as files pass verification. Disk sources must be online when added to a restore job. | The interface can distinguish indexed, selected and verified items. Requiring simultaneous connections would complicate a one-port workflow. |
| [Katalog](https://stephanecouturier.github.io/Katalog/docs/BackUp/) | A link pairs source and target catalogs. Preview shows pending files, conflicts and existing files. Space is checked again before execution. Some duplicate decisions use name and size. | The preview is useful offline. Matching names and sizes alone cannot establish equal content. |
| [Syncthing](https://docs.syncthing.net/users/faq.html#i-am-seeing-the-error-message-folder-marker-missing-what-do-i-do) | A folder marker helps distinguish a disconnected drive from an intentionally emptied folder. A missing marker stops synchronization. | A mount path can survive the removal of its disk. An empty listing alone cannot justify changing the catalog. |
| [Veeam Backup & Replication](https://helpcenter.veeam.com/docs/vbr/userguide/tape_restoring_files_from_tape.html) | The tape catalog identifies required media. The user is prompted for the specific tapes that are offline. | A request for a named source is actionable even when the archive spans many devices. |
| [OffShoot](https://docs.hedge.video/offshoot/features/stop-and-resume) | Resume checks the source index and retries incomplete or unverified transfers. A local transfer log remains available after destination loss. | Recovery needs visible evidence of what succeeded even when the destination is inaccessible. |

## Screens worth examining

- [YoYotta selective restore](https://yoyotta.com/help/img/restore5.png) shows how a partial selection propagates up the folder tree. The colored dots alone do not quantify what remains.
- [YoYotta multiple-source restore](https://yoyotta.com/help/img/restore8.png) keeps both media selections visible while combining files into one list.
- [Katalog backup preview](https://stephanecouturier.github.io/Katalog/docs/BackUp/#preview) reports the items to copy, conflicts and files already present. A direct route from each count to its affected files would reduce review effort.

## Recommendations for CCurate

1. **Keep the chosen output visible while switching sources.** Preserve each source tab's last folder, filters and selection. Show partial coverage as text, such as **42 of 60 planned · 3 unverified**. Keep focus, multi-selection and inclusion in the plan independent. Editing the plan must leave the original files untouched.
2. **Make redundancy visible before selection.** A row showing **5 paths · 2 sources** distinguishes several local copies from distribution across disks. Expose the comparison scope and scan coverage. Hover or keyboard focus reveals names and locations. Keep unknown content separate from unique content. Count only current verified occurrences. A stable reread replaces the entry without a source revision history. The archive retains the origins of actual copies.
3. **Link charts to the same selection and scope as the list.** Keep logical size additive. Show distinct content, repeated bytes and unverified bytes for the selected scope. A file shared by two folders contributes to each folder's distinct total but only once to their parent's distinct total. Never add child distinct totals to estimate the result.
4. **Separate plan validation from destination checks.** Let the user review the intended tree, logical bytes, distinct bytes, required sources and unresolved decisions offline. Count each verified nonempty content once. Once a target is selected, check name collisions, existing content and available space before writing. Make each problem count open its affected rows.
5. **Treat reconnecting as a normal interaction.** A familiar name or path alone cannot establish identity. Offer **Locate source** when evidence is ambiguous, without writing markers to originals. Group requests by source and show remaining files and bytes. Preserve the approved plan through interruption and distinguish waiting, copied and verified work.
6. **Keep provenance precise when using another copy.** Automatically use an eligible identical copy after a full SHA-512 check. Preserve the approved destination name and metadata. Record the selected original separately from the verified source actually read. A changed file must never silently replace the approved content.

## Additional evidence behind the screen designs

- [NeoFinder on cloned disks](https://cdfinder.de/guide/3/3.11/catalog-cloned-disks.html) documents ambiguity after a hidden identifier is cloned. [Microsoft on volume naming](https://learn.microsoft.com/windows/win32/fileio/naming-a-volume) notes that one volume can have multiple GUID paths. Use a catalog UUID and disclose uncertain matches.
- [UpSet](https://upset.app/) distinguishes exact set combinations from inclusive pairwise overlap. The overview keeps the matrix for common pairs and offers exact combinations on demand.
- [AllDup results](https://alldup.de/en/alldup/documentation/search-result/index.php) illustrate two independent sorts for groups and their member files. Expose both through visible controls.
- [W3C tree navigation](https://www.w3.org/WAI/ARIA/apg/patterns/treeview/) and [hover or focus guidance](https://www.w3.org/WAI/WCAG22/Understanding/content-on-hover-or-focus.html) inform keyboard parity and dismissible details. These are interaction references, not a claim of conformance.
- [Microsoft naming rules](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file) and [Apple’s file naming notes](https://developer.apple.com/library/archive/documentation/FileManagement/Conceptual/APFS_Guide/FAQ/FAQ.html) explain why two original names can collide at the chosen target. Keep the originals and review the physical spelling separately.

## Everyday review and navigation

The recurring task is deciding what to keep while moving through many folders. A useful test is whether someone can inspect a file, check its other names, place it in the plan and return to the next undecided item without rebuilding their view.

### What established desktop tools teach

- [Dolphin's location bar](https://docs.kde.org/stable_kf6/en/dolphin/dolphin/location-bar.html) gives each split view its own path. Breadcrumbs support navigation and switch to editable text for keyboard entry.
- [Double Commander](https://doublecmd.github.io/doc/en/help.html) lets users lock folder tabs, explore elsewhere and return to a known location. Resizable panes accommodate different tasks.
- [Lightroom Classic](https://helpx.adobe.com/lightroom-classic/desktop/introduction-to-lightroom-classic/keyboard-shortcuts.html) offers separate commands to flag an item and to flag it while advancing. Unflagging has the same two choices.
- [Visual Studio Code](https://code.visualstudio.com/docs/getstarted/personalize-vscode) displays shortcuts in its command palette and on hover. Users discover a command and learn how to repeat it.
- The GNOME guidelines distinguish [first use from an empty folder or search](https://developer.gnome.org/hig/patterns/feedback/placeholders.html). They also [favor undo for reversible actions](https://developer.gnome.org/hig/patterns/feedback/dialogs.html) and recommend confirmation where recovery is unavailable.

### Recommendations for CCurate

**Start where the work is.** On first launch Home offers project creation and opening. On return reopen the last project and restore its tree, tab groups, active view, independent paths, column widths, sorting, filters, scroll positions and focused rows. Show any interrupted transfer with **Review and resume**. Reopening a window must never start copying. An offline source still has a useful inventory. Put its last scan date beside its name and explain preview availability inside the preview area.

**Keep the review loop stable.** Pin the plan folder while switching between source tabs. Show the source and pinned output in **F5 · Add to plan** regardless of their positions. If there is no chosen output, invite the user to select one. A tab displaying physical archive files can never become the virtual target by gaining focus.

**Make the next decision cheap.** Keep selection, focused row and reviewed status independent. Hover reveals other copies without moving the cursor or replacing a pinned preview. Keyboard focus exposes the same details. Offer an optional **Advance after decision** setting that respects the current sort and filter. If a reviewed item drops out of the list, move to its former neighbor. Undo should restore the item and focus. A filtered empty list should say **No unreviewed files in this folder** and offer **Clear filter**.

**Make scope visible before action.** Show **18 selected · 4 hidden by filters** before a batch action. Offer **Visible only**. Let users search **Actions** (`F2`) by familiar commands and synonyms, see shortcuts and learn why an action is unavailable. Keep `F9` for typed commands. Use the same verbs in menus, shortcut hints and search results.

**Name the thing that changes.** Separate **Reject in project**, **Remove from plan**, **Exclude from catalog** and **Remove physical copy**. Show which plans an exclusion affects. Reserve physical deletion for the actual destination view, keep the existing source verification requirement, name the exact destination path and default to **Cancel**. No command in the planning view should delete a physical file.
