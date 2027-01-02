# CCurate · A project for every collection

**UX 03 approved** · [Working build and gaps](Status.md) · [Linux closeout](Closeout.md) · [Implementation plan](Implementation.md) · [Architecture decisions and C design](architecture/README.md) · [Open the updated screens](CCurate-Nextgen-UX-03.pdf) · [Requirements](Requirements.md#8-decisions-across-the-collection) · [Actions](Actions.md) · [Trials](Usability.md)

A project brings together independent catalogs, a single virtual output, your decisions and the arrangement of your views. Before you select a destination, find out how much different content exists, how much is already in the plan and which files depend on a particular source.

[![Project overview with distinct file count, total size, pending reads and offline capacity estimate](images/ux03-project.png)](CCurate-Nextgen-UX-03.pdf)

**Scope update.** Nextgen starts with new catalogs and projects. Disregard any earlier-session entry points in historical walkthroughs. There is no compatibility mode. Numerical performance targets guide optimization and do not block release.

**Reading the PDF.** Pages 1–28 show the new experience. Page 27 is a clickable screen index. Pages 29–60 reproduce the approved [UX 02 walkthrough](CCurate-Nextgen-UX.pdf) as a reference. Its original page numbers are preserved in that section. Use **Return to UX 03 screen index** at the bottom of any reference page. A new screen takes precedence where it expands an older example. The drawings link related examples. No file operation is performed. Individual scenes illustrate different stages of the same project and are not a live session.

## What changes as you explore

[![A selection of two folders adds 24 GiB to the pinned output after shared bytes are counted once](images/ux03-selection.png)](images/ux03-selection.png)

**Try 02 → 25.** With two folders marked on A, their 68 GiB of logical files contain 52 GiB of distinct content. The draft already covers 28 GiB, so the net addition is 24 GiB. If you ask for each folder separately the estimates are 18 GiB and 14 GiB. Both figures include the same 8 GiB. In the proposed arrangement, 14 GiB in the destination folder would become 38 GiB and the whole plan would grow from 300 to 324 GiB. One naming decision is still open.

Pin project totals in one group and the plan in another. Let a third Statistics panel follow the marked files. Scope, evidence and freshness travel with the panel. Every total backed by file records offers the contributing files, with the original scope and filters preserved. A calculated estimate exposes its assumptions.

[![Two pinned statistics panels and a third panel following the current selection](images/ux03-statistics.png)](images/ux03-statistics.png)

## Decide how much space to prepare

**Try 01 → 03 → 04.** The 1,500 different verified files contain 432 GiB. If the two pending files keep their lengths they can add up to 16 GiB. This bound covers the indexed scope only. With unknown lengths or an incomplete directory listing the upper bound is unknown.

At the high end, 448 GiB is about 481.04 decimal GB. Screen 03 uses two illustrative allowances, 2 GB for archive records and 10 GB for other overhead. Keeping 20% of capacity free requires about (481.04 + 12) / 0.8 = 616.3 GB. The 300 GiB plan would require about 417.7 GB with the same assumptions. These estimates are editable. A connected target still needs its own checks.

**Try 26 → 04 → 19.** The selected job has verified all 300 GiB. This represents 69.4% of the 432 GiB of verified source content. The other 132 GiB splits in two different ways.

| Question | Breakdown of the same 132 GiB |
|---|---|
| Where was it seen? | 68 GiB on one source and 64 GiB on more than one |
| Has someone decided what to do? | 48 GiB intentionally omitted, 20 GiB reviewed without a decision and 64 GiB still to review |

The remaining 16 GiB without verified content and the two excluded subtrees are separate. A completed job never certifies that a source can be erased.

## Two tools with independent start actions

[![Analysis with separate setup actions for Similarity and Metadata quality](images/ux03-analysis.png)](images/ux03-analysis.png)

- **16 → 17 → 24.** Choose inputs, inspect types and read requirements, then explicitly select **Run similarity**. Two PDF diagrams resemble each other, but only one has R14. Their distinct hashes, copies and placement decisions remain separate.
- **16 → 18 → 23.** Choose fields and explicitly select **Run metadata quality**. An extension discrepancy, a suspicious date, a missing value and a field that could not be read have different meanings. There is no automatic correction.
- **22.** Both tools are unavailable during a scan. If a scan starts, it first pauses the active analysis. No queued start, background preparation or automatic continuation is permitted. The user must check the current scope and explicitly continue. A normal scan still collects ordinary file metadata and exact checksums.

[Inspect the R14 example](images/ux03-similarity.png) · [Inspect the scan pause](images/ux03-scan.png)

## New requirement coverage

The identifiers below follow the approved list. GAP-15 is excluded. Page numbers identify examples independently of requirement numbers. No alternate plan is introduced.

| Requirement | Updated screens | What to verify |
|---|---|---|
| GAP-01 | 01, 02, 25 | Follow or pin the project, a source, a file, results, a selection or the output. |
| GAP-02 | 01, 03 | Test a drive size offline, including spare space, unknowns and overhead. |
| GAP-03 | 02, 25 | See the net effect of overlapping selections before F5. |
| GAP-04 | 04, 19, 26 | Distinguish the job, the project goal and the coverage actually verified. |
| GAP-05 | 05 | Inspect the 224 GiB without another known source if A and B are lost together. |
| GAP-06 | 06, 20, 28 | Separate recorded hashes, live availability, recent reads and target verification. |
| GAP-07 | 07 | Compare content and relative path coverage using separate denominators. |
| GAP-08 | 08 | Inspect matching names with different contents and renamed matches. |
| GAP-09 | 09 | See what C adds beyond the union of A and B. |
| GAP-10 | 10 | Group disk usage by content type and change the measure. |
| GAP-11 | 06 | Browse distinct content and inspect every known occurrence. |
| GAP-12 | 11 | Apply a project label to one path or the entire group. |
| GAP-13 | 12 | Plan reads with one source slot and adjust the order. |
| GAP-14 | 14, 28 | Rebuild recorded relative paths in a separate working location. |
| GAP-16 | 15 | Explain suggested names and metadata. Protect manual choices. |
| GAP-17 | 16, 17, 22, 24 | Run advisory similarity matching manually. |
| GAP-18 | 16, 18, 22, 23 | Run a separate manual metadata review. |
| GAP-19 | 19 | Compare current catalogs with existing audited content. |
| GAP-20 | 12, 13 | Distinguish all eligible suppliers from sole suppliers. |
| GAP-21 | 20, 28 | Inspect verification times and recurring archive checks. |
| GAP-22 | 21 | Export the chosen scope as HTML, CSV or JSONL with clear evidence limits. |

## Approved workspace reference

The remaining examples in this guide use **UX 02 screen numbers**. In the combined PDF add 28 to the printed reference number. For example, the original catalog size column remains on reference screen 14, PDF page 42.

[![Home archive with three linked sources, the current folder on A, a virtual output group and the live PDF preview below](images/curation.png)](CCurate-Nextgen-UX.pdf)

**Try the context switch.** On page 01 select **Studio SSD**. Page 31 shows the same content under another name on B. The tree, tab, path, status and following preview now identify B. The pinned output still reads `/Projects/Receiver/`. Choose **Field drive** to return. Compare this with page 02, where the preview is pinned to A and the output has moved to the left.

The walkthrough contains static mockups with navigation links. Use the page strip, bookmarks and selected controls to move between examples. No files are read, scanned or copied. The numbers illustrate the intended calculations. They are not benchmarks.

## What to try in the approved reference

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

**Add source** lives under Sources in Project Explorer. After choosing a root, source name and catalog location, start **Scan entire source** directly or add optional [exclusions](Workspace.md#reviewing-the-scope-of-a-new-scan). Linking an existing catalog shows its last Scan result immediately, with no automatic rescan. Removing a link affects this project alone. An exclusion purges matching catalog entries after showing the impact on plans using that inventory. Neither operation deletes original files.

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
| [Requirements.md](Requirements.md) | 102 requirements with acceptance evidence, accepted choices and open platform limitations. |
| [Actions.md](Actions.md) | New project controls, the 89 original menu entries, four explicit retirements and 14 additional interactions. |
| [Continuity.md](Continuity.md) | Existing workflows, changed commands and scenarios to check across views. |
| [Scale.md](Scale.md) | Offline and random-access targets for 17 million files per source, ten catalogs and rapid view changes. These targets await measurement. |
| [Usability.md](Usability.md) | 29 proposed trials covering first use, orientation, layouts, comparisons and recovery. |
| [Research.md](Research.md) | Product references, desktop workspace patterns and evidence behind using both a graph and a matrix. |

Linux defines the functional baseline. Windows and macOS builds are required. Bring platform gaps back for an explicit decision before narrowing any behavior. The [platform review](Requirements.md#platform-issues-to-bring-back-to-the-owner) records known Windows gaps and unverified macOS parity.

UX 03 and decisions A–H are accepted. The owner declined built-in backup (I). [The implementation plan](Implementation.md) records the original sequence. The current branch builds the GTK workspace, CLI and media reader with GNU Make. See the [implementation record](Status.md) for active formats, tested workflows and open work.
