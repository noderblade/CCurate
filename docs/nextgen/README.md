# CCurate · A project for every collection

**UX review 02 · Proposed experience**  |  [Open the 32-screen walkthrough](CCurate-Nextgen-UX.pdf)  |  [Product requirements](Requirements.md)  |  [Research](Research.md)

A project holds the sources you want to compare, one virtual output, your decisions and the arrangement of your views. Open a project on a laptop with every drive disconnected. Resume at the same file, compare two drives side by side or finish building the result. A physical destination is needed only for the final check and transfer.

[![Home archive with three linked sources, the current folder on A, a virtual output group and the live PDF preview below](images/curation.png)](CCurate-Nextgen-UX.pdf)

**Try the context switch.** On page 01 select **Studio SSD**. Page 31 shows the same content under another name on B. The tree, tab, path, status and following preview now identify B. The pinned output still reads `/Projects/Receiver/`. Choose **Field drive** to return. Compare this with page 02, where the preview is pinned to A and the output has moved to the left.

The walkthrough contains static mockups with navigation links. Use the page strip, bookmarks and selected controls to move between examples. No files are read, scanned or copied. The numbers illustrate the intended calculations. They are not benchmarks.

## What to try in the walkthrough

| Question | Pages | Interaction to review |
|---|---|---|
| Can I pick up work a week later? | 16 → 04 → 01, 30 | First launch, saved layouts, restore the active file, project totals and pending work. |
| Can I change drives without losing my place? | 01 ↔ 31, 02, 17 | Switch between A and B. Compare a following preview with a pinned preview and compare dark and light appearances. |
| Can I put two charts beside each other? | 05 → 03 → 10 | Use the source menu, preview the drop and compare A's Rings with B's Treemap. Select **Right** on 03. |
| What if my source changes? | 06, 26 | Replace the current file facts after a reliable read. Resolve an uncertain mount before updating anything. |
| Which drives overlap? | 15 → 07 → 32, 11 | Start with unplanned items and the matrix. Select the 144 GiB link, inspect its groups and compare source count with path count. |
| What happens with ten drives? | 08 → 19 → 09 | Select 740 GiB on D–E. Inspect files. Switch to the full 45-pair matrix with D–E still selected. |
| How do I add or rescope a drive? | 12 → 13, 14 | Choose a mounted root or saved catalog from the tree. Open a separate Scan tab for each source. Review a later exclusion. |
| Can I find a file by any earlier name? | 18, 20, 21 | Search known origins. Distinguish an identical file from a name conflict. See which relative names a planned folder will lack. |
| When do physical writes begin? | 22 → 23 → 24 → 25 | Approve offline. Check the target. Start copy. Wait for A, then inspect one physical result and its four original paths. |
| Where are infrequent actions? | 27, 28, 29 | Search commands by effect, recover an unfinished job and adjust text size, contrast or density. |

## Three things the user can take elsewhere

| Item | What it keeps | What happens when it is missing |
|---|---|---|
| Source catalog | One portable file per user-selected root. Its UUID, display name, comment, exclusions, latest confirmed names, paths, metadata, full checksums and coverage travel with it. | An offline drive leaves its catalog browsable. A missing catalog file gets a **Locate** action. The project keeps the reference and labels totals incomplete. |
| Named project | Linked catalogs, notes, plan, decisions, selected comparison scopes, approvals, outstanding jobs, named layouts and the exact place you stopped. | A catalog can be opened in another project. Reusing the same inventory never shares output decisions or marks between projects. |
| Completed archive | The actual result and its own provenance, including all known original names at execution, selected metadata and actual source of bytes. | Reconnect the archive to inspect or audit it. Planning and source browsing still work without it. |

**Add source** lives under Sources in Project Explorer. Adding a root opens the exclusions tree before scanning. Linking an existing catalog shows its last Scan result immediately, with no automatic rescan. Removing a link affects this project alone. An exclusion purges matching catalog entries after showing the impact on plans using that inventory. Neither operation deletes original files.

Catalog identity is independent of the current device number or mount path. Store the full source UUID once per source in each file that needs it and use short local references for individual records. A and B are readable project labels. Two labels do not establish that the copies are on separate physical hardware.

## Arrange the workspace around the task

[![Virtual output placed between the Explorer and source group, with the preview pinned to A](images/review-dark.png)](images/review-dark.png)

Start with **Curation**, **Output left** or **Side by side** and adjust from there. Drop in the center to stack tabs or on an edge to split a group. Nest groups, float a group on a second display, move the Explorer, resize, maximize and restore. The tab menu and command search offer the same operations. A locked group accepts new tabs only by explicit placement. Closing a tab hides the view. A running scan stays in Jobs and under its source.

| What changes | What stays put |
|---|---|
| Switch the active tab or press `Ctrl+Tab` | Each tab keeps its source, path, selection, marks, sort, filter, scroll, chart root and zoom. |
| Open B's Disk Usage beside A's | A's chart keeps its own scope, mode and depth. The comparison still uses its checked catalogs. |
| Pin Preview to A, then browse B | Preview identifies A and its path. It cannot silently show B or retain obsolete source bytes. |
| Control which sources a comparison uses | The tree still shows what overlaps across the entire project. A comparison is allowed to give a different answer. |
| Browse another output folder | Only **Use this folder for F5** changes the pinned destination. `F5` adds from the active source or results view to the displayed folder. |
| Change a layout or reconnect a monitor | The plan, decisions, folder pinned for additions and running jobs remain unchanged. |

**Reopen.** Restore the active project, view and named layout, including subsequent adjustments. Restore the selected path by identity, never by row number. If it has disappeared, identify the missing selection and offer the nearest available folder. If a monitor is missing, bring every group onto the visible screen and preserve the original saved layout. Reopening never resumes physical writes on its own.

[![Independent Disk Usage tabs showing Rings for A and Treemap for B](images/usage.png)](images/usage.png)

[Docking preview](images/docking.png) · [Offline B](images/switch.png) · [Light appearance](images/review-light.png) · [First launch](images/home.png) · [Project overview](images/overview.png)

## Read the numbers without opening a file

The tree can display sizes, counts or both. For A, switch from 32 GiB of local repeats and 176 GiB shared to 96 extra paths and 540 shared groups. Every file row shows current path count, source labels with local multiplicity, verification evidence and plan status. **A×2 B** means three paths on two sources. Hover, keyboard focus or a pinned Locations panel reveals the exact names. A disconnected source stays searchable. Its live preview is unavailable. An optional preview from a verified equivalent must name the actual supplier.

**Home archive** uses three illustrative catalogs. The inventory covers 800 GiB of logical file lengths, including 16 GiB awaiting a stable read. The other 784 GiB consist of 432 GiB of distinct content and 352 GiB of repeated bytes. Of those 432 GiB, the plan includes 300 GiB. Outside the plan, 68 GiB have been observed on one source and 64 GiB on multiple sources. Unverified data remains visible and limits claims about uniqueness.

| Source | Logical GiB | Unverified | Local repeats | Distinct verified | Shared with any other source | Seen on this source alone |
|---|---:|---:|---:|---:|---:|---:|
| A · Field drive | 320 | 16 | 32 | 272 | 176 | 96 |
| B · Studio SSD | 256 | 0 | 0 | 256 | 192 | 64 |
| C · Home NAS | 224 | 0 | 16 | 208 | 160 | 48 |

**Read A's row in two steps.** Its 320 GiB include 16 GiB unresolved and 32 GiB of extra local paths. The 272 GiB of distinct content split into 176 GiB observed elsewhere and 96 GiB seen only on A. A repeated local file can also occur elsewhere. Summing the Shared column would count the same contents more than once.

| Exact membership | A alone | B alone | C alone | A+B only | A+C only | B+C only | A+B+C |
|---|---:|---:|---:|---:|---:|---:|---:|
| Verified GiB | 96 | 64 | 48 | 64 | 32 | 48 | 80 |

The **A–B** link includes 64 GiB found on just A and B plus 80 GiB also on C. Its 144 GiB cover 52.9% of A and 56.3% of B. A–C shares 112 GiB and B–C shares 128 GiB. The project total counts the common 80 GiB once.

| Exact count | 1 | 2 | 3 | 4 | Distinct total |
|---|---:|---:|---:|---:|---:|
| By sources, GiB | 208 | 144 | 80 | 0 | 432 |
| By sources, file groups | 800 | 460 | 240 | 0 | 1,500 |
| By paths, GiB | 192 | 136 | 96 | 8 | 432 |
| By paths, file groups | 736 | 460 | 288 | 16 | 1,500 |

## From a graph to an original path

[![Ten offline sources with the 740 GiB D–E connection selected and both coverage percentages visible](images/compare.png)](images/compare.png)

**Studio collection** is a separate ten-source example with 170 million paths. Node positions stay stable when the user changes selection. A link has no arrow because shared bytes are symmetric. Width and a numeric label show the weight. The inspector explains how much of each source those bytes cover.

The 100 GiB display threshold hides 34 of 45 links and retains all nodes. Select **D–E** for 740 GiB across 1,460,000 groups. Of those, 720 GiB occur only on D and E and 20 GiB occur on all ten sources. The file list shows how two paths on D and one on E still contribute a single recording to the link. The matrix and keyboard-accessible pair list expose the same selection, including links hidden in the graph.

## Current source, approved plan and actual copy

A reliable scan or copy check updates the source catalog immediately. An unstable read is unresolved. A different mount path or device number is never a file change. There is no source version list or previous file state to browse.

A plan retains the intended hash, name, metadata and approved origin choices needed for the planned output. If A changes, an eligible B can still supply the exact approved content after full SHA-512 verification. B cannot silently change the filename or metadata. If the result would change, review only those placements. Work on unaffected files can continue.

**One physical file per distinct nonempty content.** A second placement adds zero bytes. Keep its existing location or move that placement. If another file wants the same name, resolve the collision explicitly. Before adding a folder, show which relative names would be absent even though their bytes are represented elsewhere.

**Validate → Approve plan → Compile → Start copy.** Approve offline. Compile checks the selected destination without writing. In the example, 20 of 300 GiB already match at their approved paths, leaving 280 GiB to write. A missing source holds only dependent items. Losing the destination stops writes. Resume after checking the mount, available space and completed files.

[![A single verified output records four original paths, metadata chosen from A and the actual bytes read from B](images/history.png)](images/history.png)

The archive records what actually happened. The file on page 25 was selected on A, read from B and also known on C. Its four original paths are searchable on the archive even without the project. Later changes on A cannot rewrite the facts of that transfer.

## Review material and boundaries

| Document | What to check |
|---|---|
| [Requirements.md](Requirements.md) | 80 requirements with acceptance evidence, proposed choices and open platform limitations. |
| [Actions.md](Actions.md) | New project controls, the 89 original menu entries, four explicit retirements and 14 additional interactions. |
| [Continuity.md](Continuity.md) | Existing workflows, changed commands and scenarios to check across views. |
| [Scale.md](Scale.md) | Offline and random-access targets for 17 million files per source, ten catalogs and rapid view changes. These targets await measurement. |
| [Usability.md](Usability.md) | 15 proposed trials covering first use, orientation, layouts, comparisons and recovery. |
| [Research.md](Research.md) | Product references, desktop workspace patterns and evidence behind using both a graph and a matrix. |

Linux defines the functional baseline. Windows and macOS builds are required. Bring platform gaps back for an explicit decision before narrowing any behavior. The [platform review](Requirements.md#platform-issues-to-bring-back-to-the-owner) records known Windows gaps and unverified macOS parity.

This branch contains a UX proposal for review. Approval of the experience precedes technical design. Technical design requires a separate decision before implementation.
