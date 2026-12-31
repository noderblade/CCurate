# Project file, revision 3

The project is independent of every source inventory and destination ledger. Its current plan, approved facts, reversible edits, workspace and review decisions live in one file. This development format rejects earlier revisions. A catalog remains independently attachable.

## Physical representation

- The first eight bytes are `CCPROJ`, byte 3 and byte 0. Integers are unsigned little-endian values unless specified otherwise. Times are signed nanoseconds. A string is a 32-bit byte length followed by that many non-NUL bytes, capped at 16 MiB. Source and destination paths retain original case and bytes.
- The header stores name, layout, notes, two 37-byte NUL-terminated UUID fields for archive and revision, the approval flag, a 32-bit source count and 64-bit placement count. An empty archive UUID denotes an unbound project.
- Each source registry entry stores five strings for UUID, publication token, catalog path, mount binding and label. A one-byte length prefixes the optional volume hint and a signed 64-bit value carries root birth time. Live descriptor numbers and current device identifiers never enter this registry.
- The decision section stores a one-byte goal and a 64-bit count of sorted decisions. The following sections store approval stamps, active placements and the edit history. All source references point into the same project-local registry.
- The final 32 bytes are OpenSSL SHA-256 over all preceding bytes. The codec hashes 32 KiB blocks independently of field boundaries. A read validates the whole stream, exact end, dimensions, references, paths, metadata, reversible edit ranges and the current plan's content and destination constraints. File identity for deduplication remains the full SHA-512 plus length.

## Decisions

Goal values 0, 1 and 2 mean all distinct content, a selected subset and an explicit decision on every item. Each decision starts with a one-byte kind, followed by a 16-bit source index. The kinds in order are review, rejection, tag and collection. An ordinary index precedes an exact relative path string. Index 65535 is reserved for a content label. Its subject is a nonzero 64-bit length and a 64-byte SHA-512. Tags and collections also carry a nonempty name.

Entries are strictly ordered by kind, subject and label. Path subjects precede content subjects. Rejections form disjoint subtrees in component order. A review mark is independent of rejection and does not approve any placement. A rejection prevents a path from supplying bytes. Affected approvals must be reviewed again. Provenance can still identify a rejected alias as ineligible. A tag on a path stays with that path. A content tag can follow identical bytes across sources and cannot transfer to different bytes at the same path.

## Approved placements

A 32-bit count introduces a compact stamp registry. Each stamp has a 16-bit source reference, publication token, source label and original root. A placement records the 32-bit source index, one-byte kind, original and output paths, 64-bit length, full SHA-512 and a 32-bit count of origin facts. The first fact borrows the selected path. Other facts store an alias. Each fact carries a one-based stamp reference, metadata flags, Unix mode, numeric owners, four timestamps and length-prefixed captured metadata. Rewriting omits unreachable stamps.

## Undo and redo

Two bytes store depth and cursor with a maximum combined depth of 32. The file writes undo operations from the next undo to the oldest, then redo operations from the next redo to the newest. Both sequences start at the current row count. The decoder updates a separate running row count in each direction and checks every span against the plan as it would exist immediately before the action.

Each delta stores a one-byte operation and two 64-bit counts for rows and spans. Each span is a zero-based 64-bit first position and a positive 64-bit length. Spans are ordered, disjoint, coalesced and cover exactly the stated row count. Adding a contiguous folder tree needs one span for its inverse. A rename stores two path prefixes. A restore stores the removed placements, including their retained facts. A new edit discards redo. Removing a source or purging a directly referenced saved path clears dependent history. Reapplying an edit never restores approval automatically.

Operation 4 changes the preferred original. Its spans select one or more planned rows. The payload holds a 16-bit source registry index and one relative path per affected row in span order. Older readers limited to a single choice reject multi-row operations. Applying the change exchanges this address with the selected address, leaves length, SHA-512 and destination intact and discards the placement's frozen facts. Undo and redo must recheck the alias against the current catalog. A saved address never serves as evidence of identical content. Existing revision 3 projects remain readable. Earlier readers will reject histories containing this operation.

## Reader lifetime

Desktop queries can share a single immutable validated revision. A fresh file open compares transient identity, size, modification and change timestamps and the stored digest against the retained image. A miss requires a full decode. Explicit verification, writers, validation and impact previews use private full reads. The current plan and coverage index are shared among readers. Saved undo rows are discarded after checking the cached image.

Every query opens its own catalog handles and resolves live roots again. New exclusions from another project can hide approval facts in a private view without changing other readers. Atomic replacement leaves existing readers on their original image until they release it. This cache is an acceleration for display. It cannot authorize copying or prove that a project on disk remains intact. Use `ccurate verify PROJECT` for a fresh integrity check.

## User-created output directories

An explicit output folder uses the reserved 32-bit source value 4294967295, kind
directory, an empty source path, a zero length, an all-zero content field and zero
origin facts. No source entry or stamp is allocated. The destination path is
validated like any other placement. Existing projects retain the same encoding.
Earlier development readers reject a project containing the reserved value.

In CCARCH02 the corresponding directory intent has an origin count of zero.
The only permitted policy is local ownership and mode 0700. Creation and
modification times follow the destination filesystem. A zero-origin entry
cannot describe a file or carry a digest. It participates in job accounting,
migration verification and audit. Provenance exports identify the output
folder and leave source fields empty. Source restoration skips the folder.


Operation 5 exchanges a single pending file decision with a reviewed replacement.
Its one saved placement uses the same encoding as a restored row. Both choices
refer to the same source, path and destination. The history contains catalog facts
and content keys only. Replacing, undoing or redoing requires approval before
another execution. Readers that only understand operations 1 through 4 reject
this history.
