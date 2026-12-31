# Global search

Search examines catalog entries across the project, even with every source disk disconnected. The folder filter in a source tab stays local to that directory. Save or recall the entire global query using **Saved** in the search tab. A query runs against the project's current catalog publications each time it opens.

Enter ordinary text to find a substring anywhere in a relative path. Spaces, quotes, backslashes and percent signs are literal. Use a question mark followed by a space for combined filters. Add another leading question mark to search for a literal prefix of that form. For example, `?? file` finds the characters `? file`.

## Examples

```sh
ccurate search PROJECT 'Summer trip/' 0 100
ccurate search PROJECT '? ext:raw,cr2 size:10MiB.. year:2008..2015 sources:1 plan:out' 0 100
ccurate search PROJECT '? source:"Backup A" path:"Summer trip/" status:reviewed' 0 100
ccurate search PROJECT '? kind:file paths:3.. sources:2 status:verified plan:in' 0 100
ccurate report PROJECT jsonl --search '? source:"Backup A" created:unknown kind:file'
```

All filters must match the same path. Use each field once. Double quotes keep spaces inside a value. A backslash quotes the following byte. Write `\\` for one literal backslash, `\"` for a double quote and `\xHH` for a nonzero byte in hexadecimal. These escapes apply only in combined queries.

| Field | Meaning |
| --- | --- |
| `source` | Exact project source UUID or unique, case-sensitive label. This limits the returned paths. Counts and plan membership still use the whole project. |
| `path`, `name` | Substring anywhere in the original relative path or the final component. Matching ignores ASCII case. |
| `ext` | One or more comma-separated filename extensions, without leading dots. Matching ignores ASCII case. This checks names and makes no claim about the media type. |
| `kind` | `file`, `dir`, `link` or `special`. |
| `size` | Regular file length in bytes. Optional units are B, KiB, MiB, GiB, TiB and PiB. |
| `year`, `date` | Aliases for the modification date in UTC. Enter a four-digit year or a calendar date such as `2012-02-29`. |
| `created` | Recorded birth date in UTC. Use `unknown` when no date was recorded. |
| `status` | `verified`, `unverified` or `empty` for regular files. `reviewed`, `unreviewed` and `rejected` refer to project decisions. |
| `sources`, `paths` | Number of distinct catalog sources or original paths with the same verified file content. Empty files keep independent identities. Unverified entries never satisfy a count filter. |
| `plan` | `in` or `out`. Identical nonempty verified files share plan coverage even after a destination rename. |

Dates and numbers accept a single value or an inclusive range. Either endpoint may be omitted. For example, `size:..2MiB` includes exactly 2 MiB. `year:2008..2015` includes the whole of 2015. The CLI's offset counts matches after every filter has been applied. A missing catalog file stops the operation because project-wide counts would be incomplete.

## Output and scope

Literal queries retain the original four tab-separated columns, `match`, source UUID, escaped relative path and size. Combined queries append project path count, project source count, plan membership, verification, kind and signed modification time in nanoseconds. The two flags use 1 and 0. Unverified and non-file rows use zero in the count fields to indicate unavailable evidence. The CLI percent-escapes control bytes, bytes outside printable ASCII and percent signs in result paths.

Use `report PROJECT csv|jsonl|html --search QUERY` to export the complete result regardless of page size. Selection rows preserve matching paths, including aliases. The final row distinguishes file occurrences, logical bytes and distinct verified nonempty content. A source filter restricts the included source names and paths. Project-wide counts remain the basis of the query.

Literal pages need only metadata. Narrow compound queries look up individual SHA-512 and length pairs. After 4,096 nonempty candidates in a multiplicity filter, a sorted merge computes the requested counts. Each queried catalog uses two bytes per local content group for source counts and eight for path counts, only when requested. An export uses one extra bit per group on contributing catalogs to count the exact union. These arrays live for one request and never associate a group position on one disk with a position on another.
