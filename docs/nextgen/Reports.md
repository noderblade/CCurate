# Offline project reports

Use **Report** on a [Statistics file list or Contribution summary](Statistics.md#source-contribution), in a Disk Usage chart, the comparison scope, an open group, an applied global search or a source directory with marked paths. Choose a new file outside source and archive trees. The desktop stages output before publishing a completed file and refuses to replace an existing file. Reports may contain private names, paths and SHA-512 digests. Source disks can stay offline. Every selected catalog file must be accessible.

Open **Report** to check the applied scope before choosing a file. The desktop samples up to five included paths and calculates totals for the full selection, including empty and unresolved files in Disk Usage and Statistics. The sample displays control bytes and invalid UTF-8 bytes as `\xHH` and doubles literal backslashes. For example, a tab appears as `\x09` and the four literal characters appear as `\\x09`. Exports use the original names with the report encoding described below.

A changed filter, selection or publication requires a new preview. The CLI `preview` accepts the same scope as any report format. For Disk Usage scopes, read the `empty` count from the final `total` row in the exported report.

## Export a grouped chart

1. Open **Usage** from Find with a query such as `? ext:raw,cr2 year:2008..2015 sources:1 plan:out`. Choose **Modified year (UTC)** and **Distinct bytes**, then press **Apply**.
2. Open **Report** on the chart for all buckets. To limit the report to one bucket, open that group first. The preview shows the applied filters, measure, count, byte totals, unresolved files, estimated growth and up to five example paths.
3. Choose CSV, JSONL or HTML. The report includes all matching paths, including rows you have yet to scroll to. Apply any pending chart edits before saving.

The folder tree also offers **Report**. Its export groups the entire current scope by containing folder, regardless of chart depth or the highlighted row. Zoom into a folder before exporting to restrict the result. Grouping and export also work for checked sources, marked paths, comparison results and the virtual output. Comparison results use the same representative per content group as Find. A marked directory contributes its descendants to a Disk Usage report. Direct Files reports keep the marked directory row itself.

Virtual output reports use the destination name for paths and extension groups. The UUID identifies the original source. Dates and detected formats come from the matching catalog entry. Locate and reconcile unavailable originals before exporting. A plan already counts each verified nonempty key once, so potential growth is zero.

Each `selection` row records the source, path, bucket, available scan time, verification and plan status. The `bucket` rows contain separate totals. The final `total` recomputes the union by length and full SHA-512. Identical bytes under two names can appear in both buckets and only once in the union. `potential_growth` estimates additional verified bytes outside the plan. `unverified_bytes` are unresolved and do not count as repeated or distinct. The scope row's source count describes the requested catalogs. The total counts contributing sources. A chart opened from a folder with a live **Unsecured only** check exports just the files visible at that check. The scope row records the filter. Recheck the folder to update it.

## Command line

```sh
ccurate report PROJECT jsonl
ccurate report PROJECT csv UUID_A UUID_B
ccurate report PROJECT html --groups min-sources 2 UUID_A UUID_B
ccurate report PROJECT jsonl --groups only UUID_A,UUID_B
ccurate report PROJECT csv --paths UUID_A photos/one.jpg photos/two.jpg
ccurate report PROJECT jsonl --mixed UUID_A photos/one.jpg UUID_B work/two.jpg
ccurate report PROJECT preview --matches directory UUID_A photos holiday all
ccurate report PROJECT jsonl --matches pair UUID_A UUID_B
ccurate report PROJECT csv --matches groups min-sources 2 UUID_A UUID_B
ccurate report PROJECT preview --usage --all "" year distinct all "? sources:1 plan:out" ""
ccurate report PROJECT csv --usage --all "" year distinct all "? sources:1 plan:out" "" 2015
ccurate report PROJECT html --usage UUID_A photos extension growth eligible "" ""
ccurate report PROJECT jsonl --usage-scope - "" folder files all "" sources UUID_A UUID_B
ccurate report PROJECT preview --usage-scope - "" source distinct all "" compared pair UUID_A UUID_B
ccurate report PROJECT csv --usage-scope - "" extension logical all .jpg selection UUID_A photos
ccurate report PROJECT html --usage-scope - sorted extension files all "" plan
```

All commands stream to standard output. Discard partial output on a nonzero exit. Each format accepts the same scope.

- With no UUIDs, include the project. Supplying UUIDs restricts the source inventory and planned locations to the specified sources. A plan row appears when its chosen source is in scope. Recorded aliases from the same scope may follow it.
- `--search` takes one [literal or combined query](Search.md) and exports every matching path. Source and path filters count verified locations in the project. Distinct content in the total counts only matching results.
- `--usage` takes a catalog UUID or `--all`, a directory, a grouping, a measure, `all` or `eligible`, a Find expression, an immediate child name filter and an optional bucket. Use empty strings for unused filters. `eligible` excludes rejected paths. Directory and child-name restrictions need a single source. The grouping and measure names appear in `ccurate help report` and `ccurate help usage-groups`. Source buckets use the catalog UUID. Folder buckets use the UUID followed by a slash and the relative directory.
- `--usage-scope` takes a focused UUID or `-`, directory, dimension, measure, eligibility, bucket and a Disk Usage tree scope. Use an empty bucket to include all groups. The scope can be `sources UUID ...`, `selection UUID PATH ...`, `plan`, `compared pair A B`, `compared single A`, `compared groups DIMENSION VALUE UUID ...` or `matches [--except COUNT UUID:PATH ...] SCOPE`. For `matches`, use the same result scope as `--matches`. The virtual output uses `-` and `all`. A `scope-argument` row records a scope parameter when applicable. Explicit selection lists, omitted paths and live destination tokens are withheld from those rows.
- `--groups` accepts the same dimensions and values as `groups`, including `sources`, `paths`, `min-sources`, `min-paths` and `only`. It walks the entire filtered result, independent of page size. Each group shows one representative location, a full SHA-512, file and source multiplicities, distinct bytes and logical bytes. Inventory rows provide context on the selected catalogs, including unresolved files that cannot be assigned to groups.
- `--matches` streams the paths marked by **Mark all matching results** without storing every path name. `directory UUID DIRECTORY CHILD_FILTER all|eligible|unsecured` exports immediate entries matching the name filter. Use an empty directory for the root and an empty filter for all names. `eligible` keeps candidates outside the plan. `unsecured` includes planned entries until their destination passes a fresh check. To match a live check, append the same archive root and the last field of the `directory ... --unsecured TARGET` page header. The report rechecks the selected folder and fails if the recorded evidence changed. `content`, `single UUID`, `pair UUID_A UUID_B` and `groups DIMENSION VALUE [UUID ...]` export one marked representative path per matching group. The logical byte count covers those paths only. Use `--groups` to include multiplicities instead. Use `--matches search QUERY` for a marked Find query or `--search QUERY` for all applied results.

  For a selection with exceptions, insert `--except COUNT UUID:PATH ...` immediately after `--matches`. Each argument identifies one exact source occurrence. The engine rejects duplicate or out-of-scope exceptions. Excluding one copy leaves other matching occurrences intact. Totals count only the remaining paths and their distinct content.
- `--paths` includes only exact, distinct path names from one source. Use `--mixed` for exact UUID and path pairs from different sources. The marked-results menu in Find uses this form. A marked directory represents its own entry. Selecting it does not implicitly include descendants. Duplicate content at several selected paths counts once in the distinct totals.

## Reading the result

The scope row records the project, UTC report time, filters and units. Source rows identify the selected catalogs. The final total describes the requested result. `files` and `logical_bytes` count every regular file occurrence. `groups` and `bytes` count distinct verified nonempty content by full SHA-512 and length. `unverified` counts unresolved regular files. Verified empty files have their own count. Directories and special entries contribute no file bytes.

The `units` field records bytes. `verification` distinguishes indexed SHA-512 evidence, unresolved reads, approval records and plan decisions. A project report makes no statement that a copy has been checked at its destination. Source rows include the observed binding state and last full scan time in UTC, or an explicit indication that a full scan is needed. The `metadata_partial` count on source inventory rows includes optional embedded header gaps. Exact selections and search results report the individual path's metadata state and suppress unrelated source totals. A group has one representative path and cannot establish the metadata coverage of its other occurrences.

Coverage measures how much verified content in scope matches a plan decision anywhere in the project. The chosen origin can be outside the report. Coverage does not establish that a transfer ran. Draft and approved rows describe intentions. Recorded aliases describe earlier approval evidence. Use `ccurate export TARGET` for the destination ledger and `verify-migration` to check the output against the approved plan. Project reports perform no source scans or optional media analyses. For a live, scoped comparison of the plan with actual files, run [Coverage with archive verification](Planning.md#coverage-for-a-project-source-or-folder). The resulting verification counters belong to that calculation and are not added implicitly to an offline report.

JSONL preserves ordinary UTF-8. In a row marked `bytes`, interpret code points as original bytes. CSV and HTML use the archive export's reversible `\xHH` escapes for control bytes, backslashes and invalid byte strings. CSV escapes leading spreadsheet formula triggers, including after spaces. HTML encodes markup in text cells.
