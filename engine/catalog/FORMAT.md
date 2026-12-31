# Source catalog wire format

This document describes the current implementation, including its limits. A catalog
contains one current publication. Local indices are zero-based and valid only with
the source UUID and publication token that supplied them. All persisted integers
are little endian. Digest bytes are in standard lexical order.

## Ordering and integrity

1. A 4096-byte manifest page contains the UUID, token, counts, scan time,
   lengths and SHA-256 checksum of the following text.
2. Consecutive NUL-terminated strings store the root, label, note and relative
   exclusion paths. Names and relative paths retain raw POSIX bytes.
3. Directory rows are breadth-first, ordered by unsigned basename bytes within
   each directory. Independent Zstandard frames contain up to 128 consecutive
   rows. The last frame ends before zero padding to a 4096-byte boundary.
4. Descriptor, digest, fence, posting and reference sections follow, in that
   order, each containing a whole number of 4096-byte pages.

Each page starts with its SHA-256 over bytes 32 through 4095, followed by
`CCC2`, a 32-bit type, a 64-bit section-local page ordinal and the first 16
bytes of the publication token. Readers check the type, ordinal, token and
checksum before following page references. Checksums detect corruption.
They do not authenticate the publisher.

Manifest offsets are 64 and 101 for the two 37-byte UUID strings. Nine
64-bit values at 144 record rows, files, directories, groups, logical bytes,
unique bytes, unverified regular files, verified empty files and scan time
in signed Unix seconds. Two 32-bit counts at 216 give exclusions and root
children. Two 64-bit values at 224 give text length and absolute frame end.
Five 64-bit section counts begin at 248. The text checksum begins at 288.

A 64-byte descriptor records absolute frame offset, 32-bit decoded and
stored lengths, the stored bytes' SHA-256, and the first 16 bytes of the
first basename in the frame, padded with zeroes. Equal lengths indicate raw
bytes. Load these prefixes into a small routing table when opening. Binary
search only frame starts strictly inside a directory's direct child range.
An equal 16-byte prefix requires comparison of the full boundary name.
Always compare the actual name in the selected frame before returning a row.
The integrity pass compares every prefix to its decoded first basename.

Decoded frames begin with 128 32-bit row offsets. Each row begins
with parent ID, flags, mode, UID, GID and attribute length, all 32-bit,
followed by 64-bit size, modification, access, change and birth timestamps
in signed Unix nanoseconds. Timestamps outside the range saturate, and
unknown birth time is zero. The low flag byte encodes kind and bit 8
marks verified regular files. Bit 9 indicates an incomplete extended attribute
read. Bit 10 selects local owner mapping on output, while keeping observed
UID and GID in the row. Root children use parent 0xffffffff.
Bits 11 through 15 of the existing flags word encode the detected container
hint. Higher bits remain zero. Zero means no observation and is required for
unverified, non-regular and empty entries. One means that no signature matched.
Codes 2 through 30 are defined in order by the [format table](../base/format.c).
Code 31 is reserved and rejected. These flags consume no additional decoded
row bytes. Compressed sizes can change. Older readers can reject populated
hints. An older CCC2 entry reads as unobserved until a fresh content read.

The scanner retains at most 32 prefix bytes in memory while computing the full
SHA-512 and discards the prefix after checking signatures. Reused observations
keep their existing hint. Only the code is stored. Names, file extensions,
quality assessments and similarity scores do not participate. Format hints
cannot establish identity, integrity, donor eligibility or approval.

The remaining bytes contain the basename followed by attributes, each
with 32-bit key and value lengths and then the raw key and value. Symbolic
link text uses an empty key. Symbolic links are never traversed.

## Content index

Each digest page has 56 full SHA-512 digests, then 56 length low words,
then 56 tagged 32-bit references. Only verified nonempty regular files
contribute. The high two reference bits select the following encoding.

| Tag | Low 30 bits | Following 32-bit posting words |
| --- | --- | --- |
| 0 | Inline row ID | None |
| 1 | Posting offset | Two row IDs |
| 2 | Posting offset | Count and ascending row IDs |
| 3 | Posting offset | Length low word, high word, count and ascending row IDs |

The first eight digest bytes on each page form an in-memory routing fence.
A search includes neighboring pages for equal prefixes and checks all
64 digest bytes and the complete length. Matching digests with conflicting
lengths invalidate the operation. Directory references are pairs of 32-bit
first-child row and count. Verified nonempty regular files use their
group ordinal and zero. Other nondirectories use 0xffffffff and zero.

## Publication and limits

A writer builds a sibling, flushes it, verifies all frames and reciprocal
references, checks the old file identity, renames and syncs the directory.
Readers pin an open descriptor. Abrupt termination before rename can leave
an unreferenced sibling. The previous publication stays readable. Offline
exclusion rewrites retained rows and index references into a clean sibling.
It does not change the original source files. Offline label and note edits
copy existing compressed frames, adjust their absolute offsets and renew
checked page tags without sorting or reading the source again. A new
catalog named with a canonical lower-case version 4 UUID and `.cci` suffix
adopts that UUID. A later rename cannot change the embedded UUID.

The current implementation refuses catalogs with 2^30 or more rows or
posting words, frames above 16 MiB decoded, and manifest text above 64 MiB.
Digest sorting spills runs of 262144 records to scratch and merges in
batches of 256 per run. Memory also includes 8 bytes per row during build,
the current directory listing, queued directories and up to one group of
row IDs. Full verification uses 4 bytes per row and 8 bytes per group.
The staging file and scratch need independent space from the old publication.
A refresh rewrites all rows. There is no incremental on-disk overlay.
Incremental scan may reuse a prior digest for an unchanged path, length,
modification and change time. Full refresh reads all accessible regular
files, and a changed mount binding forces this mode. A missing or unrelated
source triggers an error when no retained path or matching content can
be established. Matching evidence cannot establish physical disk identity. The caller must
confirm the mount binding.

Correction during copying rehashes only requested regular files through
a pinned root and no-follow component traversal. Missing, unreadable and
unstable observations cannot replace a row. A correction reuses the full
index rewrite and verification path but retains unrelated source observations
and the prior scan time. A different canonical binding requires a refresh.
Until publication, the scan keeps its source root open. Before replacement
the writer checks that the current root still matches this open directory,
and reopens each corrected path to validate its observed object and times.
These checks cannot establish whether a medium was swapped before the scan
began or create an atomic snapshot of all files on the source.

A normal refresh compares regular-file names within each directory.
Disappearance of at least two paths constituting at least half the eligible
old paths requires owner confirmation, even when total file counts remain
similar. New explicit exclusions are removed from the denominator.
