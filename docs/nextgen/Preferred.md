# Preferred originals

Open **Originals** on a nonempty planned file. The selected origin provides metadata for its destination. The read-only list uses all attached catalog files and works with the source disks disconnected. Only verified regular files with the same length and full SHA-512 appear. Empty files keep their own identity.

Choose a rule and rank the list. This leaves approval and the project file untouched.

- **Metadata** gives one point for recorded extended attributes and one for recorded birth time. More points rank first. The list also shows permissions, modification time and attribute bytes.
- **Name** prefers the exact, case-sensitive destination basename.
- **Path** prefers the exact destination path, followed by shorter source paths in bytes.
- **Source** prefers a particular source UUID regardless of its mount point.

Ties are marked and ordered by UUID then original path. Rejected paths and incomplete metadata appear last and cannot be selected. Ranking examines one content group per matching catalog. It keeps only the requested prefix plus one candidate to check ties at a page boundary.

Review a choice, then explicitly apply it. This keeps the output path and content, withdraws approval and records one undoable edit. Check the revised plan and approve again to capture the metadata and the other known origins. An eligible alternate disk may still supply the bytes after verification. The ledger records the selected origin and actual supplier separately. Frozen metadata on an archive-bound placement cannot be replaced with this operation. If an exclusion purges an address, history cannot restore that address.

## Command line

```sh
ccurate originals PROJECT DEST metadata 0 100
ccurate originals PROJECT DEST name 0 100
ccurate originals PROJECT DEST path 0 100
ccurate originals PROJECT DEST UUID 0 100
ccurate prefer PROJECT DEST UUID PATH
```

The first row contains the total candidate count, currently selected UUID, original path and file size. Each subsequent row contains the candidate UUID, path, state, octal mode, modification time in nanoseconds, attribute byte count and reason. The first field of each tab-separated line is the row type, either `originals` or `origin`. Paths use the usual CLI escaping.
