# UX research appendix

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

1. **Keep the output tree visible while switching sources.** Preserve each source's last folder, filters and selection. Show partial coverage as text, such as **42 of 60 planned · 3 unverified**. Keep focus, multi-selection and inclusion in the plan independent. Editing the plan must leave the original files untouched.
2. **Make redundancy visible before selection.** A row showing **5 paths · 2 sources** distinguishes several local copies from distribution across disks. Expose the comparison scope and scan coverage. Hover or keyboard focus reveals names and locations. Keep unknown content separate from unique content. Show historical versions separately from current occurrences.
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

**Start where the work is.** On first launch offer **Index a source**, **Open existing index** and **Open plan**. On return restore the last workspace, independent paths, column widths, sorting, filters, scroll positions and focused rows. Show any interrupted transfer with **Review and resume**. Reopening a window must never start copying. An offline source still has a useful inventory. Put its last scan date beside its name and explain preview availability inside the preview area.

**Keep the review loop stable.** Pin the plan folder while switching between source tabs. Give each side a visible role and its own editable path. Keep the existing right-to-left F5 direction and label it **Add to plan**. If linked navigation is enabled for matching trees, stop at a missing counterpart and offer **Show nearest parent**. Never silently change the intended placement.

**Make the next decision cheap.** Keep selection, focused row and reviewed status independent. Hover reveals other copies without moving the cursor or replacing a pinned preview. Keyboard focus exposes the same details. Offer an optional **Advance after decision** setting that respects the current sort and filter. If a reviewed item drops out of the list, move to its former neighbor. Undo should restore the item and focus. A filtered empty list should say **No unreviewed files in this folder** and offer **Clear filter**.

**Make scope visible before action.** Show **18 selected · 4 hidden by filters** before a batch action. Offer **Visible only**. Make F9 searchable across familiar commands and synonyms, show shortcuts and explain unavailable actions. Keep the same verbs in menus, shortcut hints and search results.

**Name the thing that changes.** Separate **Reject occurrence**, **Remove from plan**, **Exclude from index** and **Delete destination copy**. Show which plans an exclusion affects. Reserve physical deletion for the actual destination view, keep the existing source verification requirement, name the exact destination path and default to **Cancel**. No command in the planning view should delete a physical file.
