# Source loss and connection order

Both reports work from linked catalogs while all source disks are disconnected. The commands leave the project, catalogs, plan and physical files unchanged. They count each verified, nonempty SHA-512 and byte-length pair once, regardless of aliases. Empty entries, directories and excluded paths are outside these byte totals. A missing catalog prevents a complete report.

~~~sh
ccurate exposure PROJECT UUID_A UUID_B
ccurate exposure PROJECT --verify TARGET UUID_A UUID_B
ccurate donors PROJECT
~~~

## Choosing the population

In **Analysis**, choose **Population** independently of **Sources to lose together**. Use **Refresh populations** to capture the applied filters, folders, file lists and marks in open tabs. Select an entry again after refreshing. The picker offers the whole project, a source, the current virtual output, open virtual folders, applied Files and Find results, marked subsets and available Statistics file lists. A group and tab number distinguish similar results. A captured selection stays fixed when focus moves. Refresh after changing a query or selection. A changed project publication requires a fresh selection.

A selected folder includes its descendants. Marking all matches preserves cleared exceptions as you scroll. For explicit marks, check the selected and total counts. Choose **Include hidden** in Files or Find before refreshing populations to include hidden marks. The virtual output selects the planned content in the chosen folder, including draft placements. It establishes no evidence that a copy has finished.

The CLI accepts the same Disk Usage scope after the UUIDs to lose. Use `--scope FOCUS DIRECTORY all|eligible [--bucket DIMENSION LABEL] KIND [ARGS...]`. Supply `-` for no source focus and an empty string for the root. Without `--scope`, the population is the whole project.

~~~sh
ccurate exposure PROJECT "$A" "$B" --scope "$A" "" all source
ccurate exposure PROJECT "$A" "$B" --scope "$A" Photos all source
ccurate exposure PROJECT "$A" "$B" --scope - "" all selection "$A" Photos "$B" scans/pic.jpg
ccurate exposure PROJECT "$A" "$B" --scope - "" all matches --except 1 "$A:Photos/skip.jpg" search "? ext:jpg"
ccurate exposure PROJECT "$A" "$B" --scope - "" all search "? ext:jpg year:2020"
ccurate exposure PROJECT "$A" "$B" --scope - "" all --bucket extension .jpg project
ccurate exposure PROJECT "$A" "$B" --scope - "" all plan
~~~

The population determines which content keys enter the totals. Every linked catalog contributes evidence of survival, even if a copy is outside the chosen folder, filter or marks. A selected file on A and B survives loss of both if C also holds a verified matching copy. A second selected file held only by A and B counts as one loss. Other content is excluded. Unverified paths are counted only inside the population and never treated as proof of a surviving copy.

## Checking the archive

The default simulation uses only the source catalogs. In Analysis, choose **Read archived files and simulate loss** or use the second command to re-read every completed nonempty payload in the project’s bound archive. The ledger identity, current bytes and digest must agree. Missing or changed bytes stop the report. Pending records are excluded. This can take as long as a full content audit.

The extra rows give the archive UUID, check time in Unix seconds and number of pending records. The row `verified-lost` counts source losses covered by verified archive data. The row `lost-after-verified` gives the remaining exposure. The current draft can differ from the archive. This is a measurement during the run, without a metadata or restore guarantee.

## Simulating loss

Supply the UUIDs that would disappear together. The report merges all source catalogs before counting. A photo on A and B alone becomes one loss when both go away. Removing only A reduces its redundancy. If that photo is planned, its bytes still count as lost from sources.

The tab-separated rows below give a content count followed by bytes.

| Row | Meaning |
| --- | --- |
| total | Distinct verified nonempty content in the selected population |
| lost | No known remaining source |
| reduced | At least one lost source and one remaining source |
| unaffected | All known sources remain |
| planned-lost | Subset of losses included in the plan |
| lost-after-plan | Losses left if all planned content had been copied successfully |

The **unverified** row counts unresolved files on removed and remaining sources, respectively. Their contents are unknown. Up to 32 **example** rows per affected category identify a selected occurrence, preferring a removed source. If only a surviving occurrence was selected, the example points to that path. Columns give the category, full SHA-512, byte length, source UUID and percent-escaped relative path. The limit affects examples only.

## Inspect every affected group

In **Analysis**, select the sources to lose and run the simulation. The result names the selected sources. Each group shows whether any source remains, whether the plan represents it and what the optional archive check found. Select the representative path to inspect known locations. Scrolling reads the next 100 groups from a private temporary report. Earlier groups remain available and you can keep browsing after disconnecting the archive. Rerun the simulation for fresh evidence. Temporary storage grows with the number and path lengths of affected groups.

On Linux, choose **Export simulation (TSV)** to save the complete result from this run. The file includes the population label, removed source UUIDs, counts, archive evidence and every affected group, including groups you have yet to view. The export works after disconnecting the archive and also saves totals when there are no affected groups. Choose a new file outside source and archive trees. Treat it as private. The population label and raw paths use percent escaping.

~~~sh
ccurate exposure PROJECT --details 0 100 UUID_A UUID_B
ccurate exposure PROJECT --verify TARGET --details 0 100 UUID_A UUID_B
~~~

The optional `--details OFFSET LIMIT` replaces the examples with a page from the combined lost and reduced groups in content-key order. The first page starts at zero. Each `affected` row carries the category, SHA-512, length, representative source UUID and path, plan status (`planned` or `outside`) and archive status (`unknown`, `verified` or `uncovered`). The totals still cover the whole simulation. Every CLI invocation with `--verify` reads the archive again. For a single pass covering every row, use `--details 0 18446744073709551615` and redirect the result to a private report file outside the sources and target. Check the exit status before using any rows.

## Suggesting donors

The **planned** count divides into **available** through some currently bound source, **offline** with indexed alternatives but none online, and **unavailable** with no indexed match. **Sole** and **replaceable** split the matched portion into groups with one and multiple known suppliers. A binding indicates a candidate for a read. Execution verifies the actual bytes separately.

Each **donor** row lists the UUID, online flag, sole count and bytes, replaceable count and bytes, suggested rank, and additional count and bytes at that rank. For each step the heuristic favors online sources, then indispensable sources, then the most remaining bytes and groups. It removes all groups supplied at that step before calculating the next recommendation. A zero rank means no extra connection is needed if earlier reads succeed. Sum the additional bytes for a deduplicated workload. Repeat the command after changing bindings or refreshing catalogs.

Without an explicit live check both reports label archive coverage **unknown**. An archive UUID in a project cannot establish which payloads have been verified. Donor suggestions therefore cover the plan in full and may include work completed on a disconnected archive. Use the [archive audit](Archive.md) to check archived payloads.
