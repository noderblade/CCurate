# Source loss and connection order

Both reports work from linked catalogs while all source disks are disconnected. The commands leave the project, catalogs, plan and physical files unchanged. They count each verified, nonempty SHA-512 and byte-length pair once, regardless of aliases. Empty entries, directories and excluded paths are outside these byte totals. A missing catalog prevents a complete report.

~~~sh
ccurate exposure PROJECT UUID_A UUID_B
ccurate exposure PROJECT --verify TARGET UUID_A UUID_B
ccurate donors PROJECT
~~~

## Checking the archive

The default simulation uses only the source catalogs. In Analysis, choose **Read archived files and simulate loss** or use the second command to re-read every completed nonempty payload in the project’s bound archive. The ledger identity, current bytes and digest must agree. Missing or changed bytes stop the report. Pending records are excluded. This can take as long as a full content audit.

The extra rows give the archive UUID, check time in Unix seconds and number of pending records. The row `verified-lost` counts source losses covered by verified archive data. The row `lost-after-verified` gives the remaining exposure. The current draft can differ from the archive. This is a measurement during the run, without a metadata or restore guarantee.

## Simulating loss

Supply the UUIDs that would disappear together. The report merges all source catalogs before counting. A photo on A and B alone becomes one loss when both go away. Removing only A reduces its redundancy. If that photo is planned, its bytes still count as lost from sources.

The tab-separated rows below give a content count followed by bytes.

| Row | Meaning |
| --- | --- |
| total | Distinct verified contents across all linked sources |
| lost | No known remaining source |
| reduced | At least one lost source and one remaining source |
| unaffected | All known sources remain |
| planned-lost | Subset of losses included in the plan |
| lost-after-plan | Losses left if all planned content had been copied successfully |

The **unverified** row counts unresolved files on removed and remaining sources, respectively. Their contents are unknown. Up to 32 **example** rows per affected category identify an original occurrence on a removed disk. Columns give the category, full SHA-512, byte length, source UUID and percent-escaped relative path. The limit affects examples only.

## Suggesting donors

The **planned** count divides into **available** through some currently bound source, **offline** with indexed alternatives but none online, and **unavailable** with no indexed match. **Sole** and **replaceable** split the matched portion into groups with one and multiple known suppliers. A binding indicates a candidate for a read. Execution verifies the actual bytes separately.

Each **donor** row lists the UUID, online flag, sole count and bytes, replaceable count and bytes, suggested rank, and additional count and bytes at that rank. For each step the heuristic favors online sources, then indispensable sources, then the most remaining bytes and groups. It removes all groups supplied at that step before calculating the next recommendation. A zero rank means no extra connection is needed if earlier reads succeed. Sum the additional bytes for a deduplicated workload. Repeat the command after changing bindings or refreshing catalogs.

Without an explicit live check both reports label archive coverage **unknown**. An archive UUID in a project cannot establish which payloads have been verified. Donor suggestions therefore cover the plan in full and may include work completed on a disconnected archive. Use the [archive audit](Archive.md) to check archived payloads.
