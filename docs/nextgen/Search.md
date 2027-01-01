# Global search

Search examines catalog entries across the project, even with every source disk disconnected. The folder filter in a source tab stays local to that directory. Save or recall the entire global query using **Saved** in the search tab. A query runs against the project's current catalog publications each time it opens.

Enter ordinary text to find a substring anywhere in a relative path. Spaces, quotes, backslashes and percent signs are literal. Use a question mark followed by a space for combined filters. Add another leading question mark to search for a literal prefix of that form. For example, `?? file` finds the characters `? file`.

## Missing catalog files

An offline disk can still have a complete local catalog. When a catalog file itself is missing, search can display the available matches. The CLI response carries `partial-coverage` and counts describe the available catalogs only. A source-qualified unpaged query can still inspect an available source. Project-wide unpaged search and exact `paths:` or `sources:` predicates require the missing catalogs. Reconnect them before using a partial result for a whole-project decision.

## Examples

```sh
ccurate search PROJECT 'Summer trip/' 0 100
ccurate search PROJECT '? ext:raw,cr2 size:10MiB.. year:2008..2015 sources:1 plan:out' 0 100
ccurate search PROJECT '? source:"Backup A" path:"Summer trip/" status:reviewed' 0 100
ccurate search PROJECT '? kind:file paths:3.. sources:2 status:verified plan:in' 0 100
ccurate search PROJECT '? format:jpeg,png ext:txt' -size 0 100
ccurate report PROJECT jsonl --search '? source:"Backup A" created:unknown kind:file'
```

All filters must match the same path. Use each field once. Double quotes keep spaces inside a value. A backslash quotes the following byte. Write `\\` for one literal backslash, `\"` for a double quote and `\xHH` for a nonzero byte in hexadecimal. These escapes apply only in combined queries.

| Field | Meaning |
| --- | --- |
| `source` | Exact project source UUID or unique, case-sensitive label. This limits the returned paths. Counts and plan membership still use the whole project. |
| `path`, `name` | Substring anywhere in the original relative path or the final component. Matching ignores ASCII case. |
| `ext` | One or more comma-separated filename extensions, without leading dots. Matching ignores ASCII case. This checks names and makes no claim about the media type. |
| `format` | One or more comma-separated, case-insensitive header signatures. Only verified nonempty files can match. |
| `kind` | `file`, `dir`, `link` or `special`. |
| `size` | Regular file length in bytes. Optional units are B, KiB, MiB, GiB, TiB and PiB. |
| `year`, `date` | Aliases for the modification date in UTC. Enter a four-digit year or a calendar date such as `2012-02-29`. |
| `created` | Recorded birth date in UTC. Use `unknown` when no date was recorded. |
| `status` | `verified`, `unverified` or `empty` for regular files. `reviewed`, `unreviewed` and `rejected` refer to project decisions. |
| `sources`, `paths` | Number of distinct catalog sources or original paths with the same verified file content. Empty files keep independent identities. Unverified entries never satisfy a count filter. |
| `plan` | `in` or `out`. Identical nonempty verified files share plan coverage even after a destination rename. |

Dates and numbers accept a single value or an inclusive range. Either endpoint may be omitted. For example, `size:..2MiB` includes exactly 2 MiB. `year:2008..2015` includes the whole of 2015. The CLI's offset counts matches after every filter has been applied. A missing catalog file stops the operation because project-wide counts would be incomplete.

## File signatures

Use `? format:jpeg,png` to find files with a JPEG or PNG signature even when the name has no extension. Adding `ext:txt` restricts the result to files named as text. The catalog records a header observation while hashing. This hint can identify a container without proving that the file is decodable. Equality still requires the complete SHA-512 and byte length.

- `format:unknown` selects observed headers without a recognized signature.
- `format:unobserved` selects verified nonempty entries without a recorded observation, such as entries from older catalogs until the next full rehash.
- Recognized names include `jpeg`, `png`, `gif`, `webp`, `tiff`, `cr2`, `cr3`, `pdf`, `wav`, `avi`, `flac`, `ogg`, `mp4`, `mov`, `avif`, `heif`, `zip`, `gzip`, `xz`, `zstd`, `7z`, `rar`, `ebml`, `bmp`, `psd`, `jxl`, `aiff`, `m4a` and `bzip2`.

## Output and scope

Literal queries retain the original four tab-separated columns, `match`, source UUID, escaped relative path and size. Combined queries append project path count, project source count, plan membership, verification, kind and signed modification time in nanoseconds. The two flags use 1 and 0. Unverified and non-file rows use zero in the count fields to indicate unavailable evidence. The CLI percent-escapes control bytes, bytes outside printable ASCII and percent signs in result paths.

Use `report PROJECT csv|jsonl|html --search QUERY` to export the complete result regardless of page size. Selection rows preserve matching paths, including aliases. The final row distinguishes file occurrences, logical bytes and distinct verified nonempty content. A source filter restricts the included source names and paths. Project-wide counts remain the basis of the query.

Literal search results need only metadata. Narrow compound queries look up individual SHA-512 and length pairs. After 4,096 nonempty candidates in a multiplicity filter, a sorted merge computes the requested counts. Each queried catalog uses two bytes per local content group for source counts and eight for path counts, only when requested. An export uses one extra bit per group on contributing catalogs to count the exact union. These arrays live for one request and never associate a group position on one disk with a position on another.

## Ordering complete results

Each command accepts an explicit order. The order applies before pagination, including for a search that spans several offline sources. Omitting the order keeps the original streaming output.

```sh
ccurate search PROJECT '? ext:raw,cr2' -size 0 100
ccurate content PROJECT -sources 100 100
ccurate groups PROJECT min-paths 2 0 100 --order -paths UUID_A UUID_B
ccurate pair PROJECT UUID_A UUID_B name 0 100
ccurate single PROJECT UUID_A -mtime 0 100
```

An optional leading `-` reverses the requested key. Ties keep their natural order in both directions. The original source label and path determine ordering even when the displayed text is escaped or abbreviated.

| Key | Ascending order |
| --- | --- |
| `natural` | Search follows project source order and then catalog row order. Content views use full digest order. |
| `name`, `source` | Relative path or source label, compared byte by byte. |
| `size`, `mtime` | Byte length or signed modification time in nanoseconds. |
| `paths`, `sources` | Number of occurrences or distinct sources in scope. |
| `plan` | Outside the plan first, then covered. |
| `status` | Unverified, special, link, empty file, verified nonempty file, directory. |

By default, search returns every matching path. The other views emit one representative per distinct verified nonempty content group. The first occurrence on the first participating source in scope supplies its name, source and time. `groups` uses only the supplied catalogs, or all catalogs when no list is given. `pair` requires both specified sources and includes all available project catalogs in its counts. If a third catalog is missing the header includes `partial-coverage` and counts can be lower bounds. `single` shows content found only on the selected source and still outside the plan. It requires all catalogs.

Ordered commands begin with a tab-separated `page` record. Its next fields give the exact result count twice, followed by the effective zero-based offset. Both counts describe the filtered result. With a positive page size an offset beyond the end selects the last page, or offset zero for an empty result. A zero limit returns only the header. Each `match` uses the full ten-field combined-search layout, including for literal queries.

The desktop loads rows as you scroll and can reuse one complete order while the query, order, scope and project snapshot stay unchanged. A stored result uses two 32-bit local references, about 130 MiB for 17 million matches. Natural content order on a lone catalog uses its existing digest index directly. Other orders may temporarily require additional memory for sort keys, work rows, count maps and the original matching path strings for a name sort. A failed allocation reports an error. Cached orders never authorize a copy.

On Linux, individual sort buffers of 16 MiB or more use reserved space in anonymous temporary files. This includes matching names, sort keys, merge buffers, dense group lookups and cached row references. The operating system can reclaim their memory pages. A large sort needs enough temporary disk space. Narrow the query or free space if allocation fails. Other platforms use memory for these buffers.

For a synthetic benchmark, build with `make out/catalog-scale`, then run `CC_BENCH_RESULTS=1 out/catalog-scale 17000000`. It times the first 100 rows and a cached middle page against a flat, single-source catalog. These timings exclude disk enumeration, GTK drawing and multi-source merging.

## Mark visible rows or the entire result

Clicking a path changes focus. **Ctrl+click** and **Space** toggle an individual mark. **Insert** toggles the focused row and advances. Use **Selection → Mark visible rows** for the current view or **Mark all matching results** for the complete applied filter. Clear any previous selection first.

The review strip counts marks, hidden marks and current matches. Individual marks stay with their tab when you scroll, sort or filter results. After navigation choose **Include hidden** to recover marks outside the current view for an action or **Keep visible only** to discard them. Statistics and Disk Usage follow the visible subset until you include hidden marks. Marked reports, plan edits, bulk review and manual analysis require an explicit choice when some marks are hidden.

For up to 512 matching paths and 4 MiB of raw names, **Mark all matching results** stores individual marks. Larger sets store the applied filter, the project snapshot and any individual paths you uncheck. You can scroll to any row to change its mark, choose **Invert visible rows**, or mark the visible rows again. The review strip shows the marked count, the number excluded and how many marks lie outside the current view. Sorting keeps these exceptions. Each tab has its own selection. **Mark reviewed** and **Mark unreviewed** offer a separate confirmation before changing the project flags for every selected row. These flags apply to the exact paths, without recursively changing descendant flags.

The active workspace restores this selection only if the catalog publications, project snapshot and applied filter still match. A live destination check must be repeated after reopening. Saved layout presets do not restore batch selections. A changed query, folder, eligibility filter or project revision clears a whole selection. After an edit, review the new selection before confirming any placements.

**F5** shows the effect before a whole-scope edit. Large Files selections include the matching immediate children and their subtrees under the selected output folder. Large Find selections place matching regular files under separate source UUIDs. Comparison lists choose the same original paths as their displayed representatives. Review skipped entries and duplicate counts before confirming. The engine evaluates the entire predicate before the first placement. After 65,536 results it uses a private temporary stream of catalog and row numbers.

~~~sh
ccurate scope PROJECT --mark directory UUID Photos .raw all
ccurate review PROJECT --matches on --except 1 UUID:Photos/skip.raw directory UUID Photos .raw all
ccurate impact-results PROJECT --from Incoming directory UUID Photos .raw eligible
ccurate impact-results PROJECT --from Incoming groups sources 2 UUID_A UUID_B
ccurate impact-results PROJECT --from Incoming --except 1 UUID:Photos/skip.raw directory UUID Photos .raw all
~~~

## Filter aliases before selecting one per content group

Add `distinct:yes` to a compound query to retain a single representative of each matching, verified, nonempty content group. The path conditions run before choosing the representative. A matching alias remains visible even when the first known path does not match. Bare All Content uses this view. A normal search can also include empty files and unresolved rows.

~~~sh
ccurate impact-results PROJECT '? distinct:yes plan:out' Incoming
ccurate add-results PROJECT '? distinct:yes plan:out' Incoming
ccurate report PROJECT jsonl --mixed UUID_A PATH_A UUID_B PATH_B
~~~

The two results commands process the whole query across pages. Regular files are placed below `Incoming/<source UUID>/<relative path>` to keep different source trees separate. Independent verified empty files can participate when the query allows them. Review skips, conflicts and repeated content before applying the batch. One undo reverses the batch. A mixed report keeps its explicit source and path pairs. See [planning and conflicts](Planning.md).


## Searching a subset on Windows

The [Windows reader](../../engine/windows/README.md#search-original-paths-and-distinct-files) can apply a saved project's placement and review decisions to a checked subset of its linked catalogs. The result marks a partial project and shows how many catalogs participated. Path counts, source counts, distinct groups and locations cover those checked catalogs. A source filter inside the query narrows which rows appear without shrinking the set used to count matches. A missing catalog provides no evidence of absence.


### Ordering known locations

**Preview** and **File Details** order the paths of a single content group independently of the group list. The equivalent command is `ccurate locations PROJECT UUID RELATIVE_PATH OFFSET LIMIT [--details|--embedded|--inspect] [ORDER]`. Use `natural` for catalog order, `name` for the relative path, `source` for the source label or `mtime` for modification time. Prefix the last three with `-` for descending order. Filtering to a page happens after comparison of all known occurrences.
