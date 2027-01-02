# Preferred originals

Open **Originals** on a nonempty planned file. The selected origin provides metadata for its destination. The read-only list uses all attached catalog files and works with the source disks disconnected. Only verified regular files with the same length and full SHA-512 appear. Empty files keep their own identity.

Open **Priorities** and choose up to eight distinct rules, highest priority first. Choose **Rank originals** to refresh the list. The second rule resolves ties in the first, the third resolves remaining ties and so on. Changing priorities leaves the approved placements untouched.

- **Metadata** gives one point for recorded extended attributes and one for recorded birth time. More points rank first. The list also shows permissions, modification time and attribute bytes.
- **Name** prefers the exact, case-sensitive destination basename.
- **Path** prefers the exact destination path, followed by shorter source paths in bytes.
- **Source** prefers a particular source UUID regardless of its mount point.

Ties are marked and ordered by UUID then original path. Rejected paths and incomplete metadata appear last and cannot be selected. Ranking examines one content group per matching catalog. As you scroll, the engine keeps the requested prefix plus one candidate to check ties across successive batches.

Review a choice, then explicitly apply it. This keeps the output path and content, withdraws approval and records one undoable edit. Check the revised plan and approve again to capture the metadata and the other known origins. An eligible alternate disk may still supply the bytes after verification. The ledger records the selected origin and actual supplier separately. Frozen metadata on an archive-bound placement cannot be replaced with this operation. If an exclusion purges an address, history cannot restore that address.

## Review several placements

Choose **Review plan** to examine placements in output path order. Scrolling loads another 100 placements at a time and keeps earlier choices checked. Empty files and directories count towards the total but have no replacement proposals. Each file shows its current original, the top candidate, the reason and the proposed metadata.

Only unambiguous replacements have an enabled checkbox. Every checkbox starts clear. Choose **Inspect** to examine ties or manually prefer another original. Leaving the review discards unconfirmed proposals. **Use checked originals** changes all checked rows in one reversible edit. If any selection has become invalid, the whole edit fails. **Cancel** returns to the individual file with no batch edit.

If the selected original now has different content, follow [the source change workflow](Planning.md#when-source-bytes-change).

## Command line

```sh
ccurate originals PROJECT DEST metadata 0 100
ccurate originals PROJECT DEST name 0 100
ccurate originals PROJECT DEST path 0 100
ccurate originals PROJECT DEST UUID 0 100
ccurate originals PROJECT DEST UUID_A,UUID_B,metadata,name,path 0 100
ccurate review-originals PROJECT UUID_A,metadata,name,path 0 100
ccurate prefer PROJECT DEST UUID PATH
ccurate prefer-many PROJECT DEST_A UUID_A PATH_A DEST_B UUID_B PATH_B
```

For `originals`, the first row contains the total candidate count, currently selected UUID, original path and file size. Each subsequent row contains the candidate UUID, path, state, octal mode, modification time in nanoseconds, attribute byte count and reason. The first field of each tab-separated line is the row type, either `originals` or `origin`. Paths use the usual CLI escaping.


CLI ranking accepts up to eight distinct comma-separated rules. Replace the UUID placeholders with actual source UUIDs. In `UUID_A,UUID_B,metadata,name,path`, any eligible candidate on A ranks ahead of B. Metadata, name and path then resolve ties on each source.

The `review-originals` header gives the total number of planned placements. Each `choice` row gives the output path, state, selected UUID and path, ranked UUID and path, proposed mode, modification time, attribute bytes and reason. A state of `offer` indicates an unambiguous alternative. The other states are `keep`, `tie`, `blocked` and `frozen`. Review the actual row before passing its destination, UUID and original path to `prefer-many`. A ranking never applies a preference by itself.
