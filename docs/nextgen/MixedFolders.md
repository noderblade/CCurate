# Mixed folders in Files

This optional Linux benchmark measures the engine work behind the first 100
rows of an unfiltered Files tab sorted by name. It also checks that fetching
another range or reversing the name order reuses the same index and keeps folders
first.

## Run a small check

Run from the repository root with the usual CLI dependencies and Python 3.

```sh
make cli
cc -std=c11 -O2 -pthread -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 -I. -Iinclude \
    tests/next_mixed_folders.c out/libccurate.a -lcrypto -lzstd -lm -o out/mixed-folders
python3 tests/mixed_folders.py out/mixed-folders --siblings 20000 --rounds 2
```

The [runner](../../tests/mixed_folders.py) uses a private temporary directory.
It accepts 5,000 to 1,000,000 siblings in multiples of 1,000. The defaults are
20,000 siblings and seven rounds. The [C fixture](../../tests/next_mixed_folders.c)
substitutes synthetic rows for filesystem enumeration and uses the production
catalog writer, verifier and directory query. Every round opens a new reader
process. Each process must build the directory index once and reuse it seven
times.

Python calculates the expected byte stream independently, including each
page header, name, kind, size, verification status, occurrence count, source
count, plan status, timestamp, digest and metadata column. A mismatch fails
the run even when both executables agree. Timings have no pass threshold.

## Reproduce the comparison

The following Bash commands compile the same fixture against two local Git
revisions without switching branches. Use revisions with compatible catalog
and directory output formats. Allow temporary space for both builds, the
shared catalog and the external sort runs.

```bash
(
    set -euo pipefail
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    for rev in 2075ed0 86224a5
    do
        tree="$work/$rev"
        mkdir "$tree"
        git archive "$rev" Makefile include engine | tar -xf - -C "$tree"
        make -C "$tree" cli
        cc -std=c11 -O2 -pthread -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 \
            -I"$tree" -I"$tree/include" tests/next_mixed_folders.c \
            "$tree/out/libccurate.a" -lcrypto -lzstd -lm -o "$tree/mixed-folders"
    done
    python3 tests/mixed_folders.py "$work/86224a5/mixed-folders" \
        --reference "$work/2075ed0/mixed-folders" --siblings 1000000 --rounds 7
)
```

The reference builds and verifies the publication once. Both versions read
that same file and alternate which runs first in each round. The million
siblings include 20,000 folders, 5,000 unverified files and 2,000 empty files.
Half the folders contain a single empty child, bringing the catalog to
1,010,000 rows. Verified nonempty files reuse payloads at intervals of 16,384
names. Each process reads offsets 0, 19,950, 500,000 and 999,900 in ascending
order and then repeats the offsets in descending order. The second page
straddles the boundary between folders and files.

## Observations

The initial seven-round run used a shared Linux host, optimized C builds
(`-O2`) and a 24,793,088-byte checked catalog. The operating system could
cache the publication. All 800 sampled rows matched across both revisions.
The expected 129,192-byte page stream has SHA-256
`18baad4ac0286c729a46469892d4dcf73471f399c1e2af7c2139b336a0d2e6b7`.

| Measurement | 2075ed0 | 86224a5 |
| --- | ---: | ---: |
| First page, median | 1,083.12 ms | 44.20 ms |
| First page, range | 799.59–1,797.36 ms | 21.44–105.07 ms |
| Seven cached pages per process, pooled median | 4.19 ms | 2.40 ms |
| Last ascending page, median | 5.31 ms | 1.97 ms |
| Peak reader RSS, median | 7,732 KiB | 3,952 KiB |

The compact index scans checked sibling references. A child count identifies
nonempty folders. When the marker for an empty folder is also a possible
file group ordinal, the reader decodes that entry to decide its kind. The
index stores one bit per sibling and one cumulative count per 512 siblings.
At this size its blocks occupy 132,872 bytes. The earlier order array occupied
4,000,000 bytes.

Times cover the directory call, including index construction on the first
page and row serialization. They exclude catalog creation, deep verification,
process startup, project setup, catalog opening and GTK rendering. Peak RSS
uses the Linux reader process high-water mark, including its libraries and
buffers. Host load varied substantially. These observations cannot predict
cold storage latency, scan throughput, filtered queries, other sort columns,
or layouts with a different mix of empty folders and distinct digests.
