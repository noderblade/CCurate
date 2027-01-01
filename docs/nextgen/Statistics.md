# Statistics and verification

Choose **Statistics** in Project Explorer for project totals. Press **Ctrl+Alt+B** on a view to open another panel beside it. Move and split tabs using the ordinary workspace controls. **Pin** keeps the query while navigation changes elsewhere. **Follow** takes the latest visible subject. **Refresh** repeats the query. A pinned query still uses the current project and catalog publications.

- In Files or Find, the panel counts visible marks and shows how many are hidden. Choose **Include hidden** in that tab to include the union across pages. Nested marks count once. If a filter hides every mark, the panel offers instructions instead of reporting an empty result. A pinned panel keeps its original scope. Catalog replacement invalidates the selection.
- An individually selected file opens its evidence. A folder filter applies to the immediate child name and includes a matching child folder's subtree. **Exclude rejected paths** removes rejected files and subtrees.
- Results cover all pages of the applied expression. Comparison results use the source set and filter that created the result. A comparison panel retains that source selection even when another source joins the project.
- Virtual output measures placements under the selected output folder. Archive index reads the specified root or detached index. Neither operation copies anything.

## Reading the numbers

In Project Explorer, expand a source to see its scan date, verified file count and project coverage. The menu beside **Sources** switches between **Both**, **Sizes** and **Counts** without reloading the catalogs. This choice follows the saved workspace. File and extra-path counts refer to paths. Distinct, shared and exclusive counts refer to content groups.

The **All content** view still shows verified groups when some catalogs are missing. Its header states the available and expected catalog counts. Membership and path counts are lower bounds. A result tab keeps the comparison selection that created it. Use its source-count menu for the full list of labels and IDs when several sources are selected.

Click a nonzero row to open its contributors in a separate pinned tab. Pages contain at most 100 entries. A group has one representative. Open it to see aliases, including locations on offline sources. Explorer rows use the entire project even when the comparison view has its own source selection. A local extra path is an additional verified occurrence after the first on that source.

Logical bytes include repeated, empty and unverified files. Distinct content, sharing and plan coverage use verified nonempty content with matching length and SHA-512. An empty marker has its own placement identity. Unknown paths never count as duplicates. Coverage elsewhere describes matching bytes on another source. It does not imply a matching directory structure, donor eligibility or a readable copy. Missing catalogs make the observed counts partial.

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

Use `--bound` on `ledger` or `audit-file` to require this project’s archive UUID before any placement is reported or file verified. An unbound project or another archive fails this check.

The first argument after a metric is the contributor offset. The summary emits metric names, path or group counts and bytes. Use any emitted metric name at the same scope to inspect its rows.

## Comparing a selection

Use **Select sources** in Compare. The header shows the selected and project source counts separately. The graph, matrix, pair list and combination pages all use the same checked order. The matrix diagonal opens all distinct groups on that source. An off-diagonal cell or graph link opens the intersection including matches on additional checked sources. **Only these two** excludes those additional matches. Percentages use each endpoint's distinct verified bytes.

With more than twelve sources, choose row and column ranges and press **Show block**. The keyboard-accessible pair list follows that block. **Enlarge graph** makes closely spaced nodes easier to inspect. Matrix navigation never narrows the graph, distributions or exact combination pages.

A missing catalog stays in the expected count. Positive matches among available catalogs remain inspectable. Unverified paths and missing catalogs prevent a claim that no other checked source contains a group. The panel withholds exact sets and differences in that case. An offline source with an accessible catalog still contributes its indexed content.

For scripts, `compare PROJECT --sets OFFSET LIMIT [UUID ...]` emits decimal membership masks. Bit zero denotes the first selected UUID. Use an arbitrary-precision integer for large selections. The engine stores observed combinations for more than sixteen sources and merges sorted temporary runs when the histogram fills. No project conversion is required. The CLI rejects an explicitly requested missing catalog.


## Reusing comparison results

The desktop keeps up to eight recent comparison scopes. At most two can retain temporary files for wide exact-set results. A reusable answer requires the same source order, UUIDs and current catalog publication tokens. Changing the plan can reuse the unchanged catalog aggregates. Above 8,192 planned items a changed snapshot triggers another merge. An eviction also causes a fresh merge. This cache does not store user decisions or authorize physical operations.
