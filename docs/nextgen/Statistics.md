# Statistics and verification

Choose **Statistics** in Project Explorer for project totals. Press **Ctrl+Alt+B** on a view to open another panel beside it. Move and split tabs using the ordinary workspace controls. **Pin** keeps the query while navigation changes elsewhere. **Follow** takes the latest visible subject. **Refresh** repeats the query. A pinned query still uses the current project and catalog publications.

- In Files or Find, the panel counts visible marks and shows how many are hidden. Choose **Include hidden** in that tab to include all marked paths. Nested marks count once. If a filter hides every mark, the panel offers instructions instead of reporting an empty result. A pinned panel keeps its original scope. Catalog replacement invalidates the selection.
- An individually selected file opens its evidence. A folder filter applies to the immediate child name and includes a matching child folder's subtree. **Exclude rejected paths** removes rejected files and subtrees.
- Results cover every match of the applied expression. Comparison results use the source set and filter that created the result. A comparison panel retains that source selection even when another source joins the project.
- Virtual output measures placements under the selected output folder. Archive index reads the specified root or detached index. Neither operation copies anything.

## Reading the numbers

In Project Explorer, use the chart button beside a source to see its scan date, verified file count and project coverage. The menu beside **Sources** switches between **Both**, **Sizes** and **Counts** without reloading the catalogs. This choice follows the saved workspace. File and extra-path counts refer to paths. Distinct, shared and exclusive counts refer to content groups.

The **All content** view still shows verified groups when some catalogs are missing. Its header states the available and expected catalog counts. Membership and path counts are lower bounds. A result tab keeps the comparison selection that created it. Use its source-count menu for the full list of labels and IDs when several sources are selected.

Click a nonzero row to open its contributors in a separate pinned tab. Pages contain at most 100 entries. A group has one representative. Open it to see aliases, including locations on offline sources. Explorer rows use the entire project even when the comparison view has its own source selection. A local extra path is an additional verified occurrence after the first on that source.

Logical bytes include repeated, empty and unverified files. Distinct content, sharing and plan coverage use verified nonempty content with matching length and SHA-512. An empty marker has its own placement identity. Unknown paths never count as duplicates. Coverage elsewhere describes matching bytes on another source. It does not imply a matching directory structure, donor eligibility or a readable copy. Missing catalogs make the observed counts partial.

## Moving between Statistics and Disk Usage

Choose **Usage** on a Statistics summary for the project, a source, folder, entry, selected sources, marks, search, comparison results or virtual output. The new tab carries the applied filter and selection. Its **Report** menu exports the complete measured scope. From a chart, press **Ctrl+Alt+B** to open pinned statistics for the current folder or open bucket. Tree depth and scroll position do not limit this calculation. A chart measures file paths, so its Statistics panel omits the directory count. Source sharing uses the project catalogs.

In grouped Disk Usage, scroll the group list to see every measured bucket. The chart keeps the same proportions as you scroll. It shows the first 60 groups by logical size, then combines remaining weights in the last segment. Selecting that segment scrolls to the remaining groups. Open any group to browse its files. The chart sums individual group weights, so distinct values can overlap across groups. The scope total counts each distinct payload once.

## Source contribution

Choose **Contribution** in a source's Statistics tab to compare that source with all other linked catalogs. In **Compare**, choose **Select sources**, apply the selection, then choose **Contribution** beside the source to evaluate it against the other checked sources only. The new panel keeps this choice when sources are added later.

- **New distinct groups** and **Previously known groups** partition the source's verified nonempty content. Add **Local repeats** and the unverified lengths to recover logical bytes. Empty files have zero length.
- **Groups gaining a second source** had exactly one other source in the comparison. Two aliases on one disk still provide only one source.
- **Locations of known content** counts every path on the evaluated source whose content already occurs in the reference set. **New relative paths** counts those paths whose exact relative spelling was absent there for the same content. **Additional names** counts each new basename once per content group. Comparisons preserve case and raw filename bytes.
- Select a row to inspect the contributing paths. A basename row links to one example. Additional names, relative paths and second-source coverage can overlap. Their byte counts do not increase the distinct total. Unverified files can change the observed overlap. Locate missing selected catalogs before running the comparison.

Choose **Usage** or **Report** on the Contribution summary for all file paths on the evaluated source. Open **Additional names**, **New relative paths** or another file metric first to measure only its contributors. Both actions rerun the complete predicate with the original source UUIDs and filters, regardless of scroll position. The new chart is pinned. Reopen it from refreshed Statistics if the project publication changes. The report preview and CSV, JSONL and HTML exports include the same files. A basename uses the first matching relative path in raw byte order. For example, 130 new names on a single three-byte payload contribute 390 logical bytes and three distinct bytes.

The same handoff works for file metrics on source, project, search, folder, marked and comparison scopes. Archive, directory-only and virtual placement lists do not provide catalog file contributors. The virtual output summary opens its own Disk Usage view.

## Capacity for a selected scope

In **Capacity Planner**, use **Select sources** to size the union of the checked catalogs. In a Statistics summary or a Disk Usage tree or grouping, expand **Capacity Planner for this scope**. The calculator uses the complete scope, including rows outside the current view. It counts verified nonempty content once for the lower bound. The upper bound adds unverified lengths when the inventory is complete. **Current plan** always refers to the project. Changing drive units, overhead or free-space reserve only updates the estimate.

**Mark all matching results** in Files or Find also works in Statistics and Disk Usage. Both follow the applied query and exclude individual paths you cleared. A selected directory contributes its descendants to storage measurements. A changed project publication invalidates the captured selection. A selection that depends on a live destination check must be made again after reopening the workspace.

## Checking project and archive coverage

Use [Coverage](Planning.md#coverage-for-a-project-source-or-folder) to compare saved decisions with a live archive for a project, source or folder. A Statistics panel describes its own scope. An observed occurrence elsewhere, a match in the plan and an actual verified archive file answer different questions. Coverage lists the original names and metadata still missing even when duplicate bytes have already been verified.

## Checking a file

Select the file and press **Ctrl+Alt+B**. The catalog scan date belongs to that source. Root availability, whether the selected path can be opened, and a live read are separate observations.

1. **Verify live file** reads that path and compares its size and full SHA-512 with the catalog while checking that the root and file stay stable.
2. **Read history** looks up matching archive placements and reports the recorded donor when available. A detached index can establish recorded history only.
3. **Verify archive file** requires the connected archive root. It checks a unique completed placement against recorded bytes and metadata. Opening a record, approving a plan or copying a file never substitutes for this independent check.

These checks are dated observations in the current panel. Changing the subject or refreshing the view clears them. The archive integrity view manages separate scheduled audit history.

## CLI examples

```sh
ccurate scope project.ccp --statistics summary 0 project
ccurate scope project.ccp --statistics summary 0 chart - "" extension all .jpg sources "$A" "$B"
ccurate scope project.ccp --statistics summary 0 contribution "$A" "$B" "$C"
ccurate scope project.ccp --statistics new-names 0 contribution "$A" "$B" "$C"
ccurate usage project.ccp --tree 3 bytes all - matches - "" statistic new-names contribution "$A" "$B" "$C"
ccurate report project.ccp jsonl --usage-scope - "" folder distinct all "" matches statistic new-paths contribution "$A" "$B" "$C"
ccurate scope project.ccp --statistics summary 0 matches --except 1 "$A:Photos/skip.jpg" search "? ext:jpg"
ccurate scope project.ccp --statistics shared 0 source "$A"
ccurate scope project.ccp --statistics elsewhere 0 folder "$A" Photos "" eligible
ccurate scope project.ccp --statistics planned 0 selection "$A" Folder "$B" file
ccurate scope project.ccp --statistics repeats 100 search "? ext:jpg"
ccurate scope project.ccp --statistics summary 0 entry "$A" Photos/pic.jpg
ccurate scope project.ccp --statistics verify "$A" Photos/pic.jpg
ccurate scope project.ccp --statistics archive "$TARGET" 0
ccurate scope project.ccp --statistics ledger "$A" Photos/pic.jpg "$TARGET"
ccurate scope project.ccp --statistics audit-file "$A" Photos/pic.jpg "$TARGET"
ccurate scope project.ccp --statistics audit-file "$A" Photos/pic.jpg "$TARGET" --bound
```

A single empty file can have several output paths. Scroll through its recorded placements in Details or Statistics. In the CLI, `ledger` returns up to 100 matches. Pass a zero-based offset after the target to continue. Totals cover all matching placements.

Use `--bound` on `ledger` or `audit-file` to require this project’s archive UUID before any placement is reported or file verified. An unbound project or another archive fails this check.

The first argument after a metric is the contributor offset. The summary emits metric names, path or group counts and bytes. Use any emitted metric name at the same scope to inspect its rows.

## Comparing a selection

Use **Select sources** in Compare. The header shows the selected and project source counts separately. The graph, matrix, pair list and exact source combinations all use the same checked order. The matrix diagonal opens all distinct groups on that source. An off-diagonal cell or graph link opens the intersection including matches on additional checked sources. **Only these two** excludes those additional matches. Percentages use each endpoint's distinct verified bytes.

With more than twelve sources, scroll the matrix in either direction. Each cell shows the row and column identifiers with the size. The keyboard-accessible pair list follows the current range. To jump to a distant pair, choose the row and column ranges and press **Show block**. **Enlarge graph** makes closely spaced nodes easier to inspect. Matrix navigation never narrows the graph, distributions or exact source combinations.

To focus on one source, choose its name above the graph or select its node. Use the arrow keys on **Minimum overlap** to change the percentage of the largest verified overlap. The summary distinguishes hidden links from pairs without verified overlap. **Reset** clears the selected pair, focus and minimum. It keeps the checked sources and matrix block.

Each Compare tab saves its pair, graph filters and matrix ranges independently. After a reload, the threshold applies to the current maximum. The workspace resolves source UUIDs and opens the blocks containing the previously selected row and column anchors. A missing or unchecked subject resets the affected control and produces a notice.

A missing catalog stays in the expected count. Positive matches among available catalogs remain inspectable. Unverified paths and missing catalogs prevent a claim that no other checked source contains a group. The panel withholds exact sets and differences in that case. An offline source with an accessible catalog still contributes its indexed content.

For scripts, `compare PROJECT --sets OFFSET LIMIT [UUID ...]` emits decimal membership masks. Bit zero denotes the first selected UUID. Use an arbitrary-precision integer for large selections. The engine stores observed combinations for more than sixteen sources and merges sorted temporary runs when the histogram fills. No project conversion is required. The CLI rejects an explicitly requested missing catalog.


## Reusing comparison results

The desktop keeps up to eight recent comparison scopes. At most two can retain temporary files for wide exact-set results. A reusable answer requires the same source order, UUIDs and current catalog publication tokens. Changing the plan can reuse the unchanged catalog aggregates. Above 8,192 planned items a changed snapshot triggers another merge. An eviction also causes a fresh merge. This cache does not store user decisions or authorize physical operations.
