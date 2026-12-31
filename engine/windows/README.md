# Source catalogs, offline projects and archive ledgers on Windows

`ccurate-reader.exe` opens an existing CCurate project, source catalog or portable archive ledger without mounted sources or an attached destination. It shares the project wire format, plan validation, catalog decoder, integrity checks, Zstandard decompression and OpenSSL digest routines with the Linux engine.

## Run the prebuilt reader

Extract both executables into one directory. Install the runtime dependencies in MSYS2 UCRT64, then start the application from that shell.

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-openssl mingw-w64-ucrt-x86_64-zstd mingw-w64-ucrt-x86_64-gtk4
./ccurate-gui.exe
./ccurate-reader.exe --help
```

The commands below assume a source build. When using the prebuilt archive, omit the `out/` component.

## Scan a Windows source

Open **Scan or refresh a source into a new catalog**. Choose an ordinary source folder and an unused catalog filename outside it. Give the source a name and optional comment. Select **Whole root**, or open **Browse scope**, expand individual folders and uncheck names to omit. Unchecked folders exclude their descendants. Mixed folders contain an explicit exclusion. The preview includes hidden items and pages through each requested folder. Review the paths and exclusions, then select **Confirm scan**. The resulting catalog opens for offline browsing.

The Windows command accepts the same scope choices.

~~~powershell
.\out\ccurate-reader.exe scope D:\Photos . 0
.\out\ccurate-reader.exe scan C:\Catalogs\photos.cci D:\Photos Camera "First trip" --exclude Private 2024/Skipped
.\out\ccurate-reader.exe scan C:\Catalogs\all.cci D:\Photos Camera "Full source" --whole
~~~

Use exact relative names with forward slashes. The source and catalog directory must support stable handle identity and directory observations. The writer refuses existing destinations, builds a private sibling, checks the complete catalog and publishes the verified handle without replacement. Failed or cancelled listings cannot replace an existing catalog. Keep sufficient free space on the catalog volume for the temporary index runs. A filesystem unable to support these operations requires another location.

The scanner checks the primary stream with SHA-512 under a read handle that excludes writers and deletion. It records Windows file attributes, available timestamps at 100 ns precision, projected Linux modes, local destination ownership and bounded embedded fields. Numeric POSIX owners are unavailable. Windows ACLs and alternate streams are excluded. Reparse points and devices are recorded as special entries without following them. A locked or unreadable file stays unverified and shows its last cause in Details. Reconnect or close writers, then refresh to retry these observations. Native in-place updates, individual retries, project editing and transfer writes are unavailable.

## Refresh a Windows catalog

Open the original Windows catalog. Expand **Scan or refresh a source into a new catalog**, check **Refresh open catalog**, select the current source folder and enter a different, unused catalog filename. The default rehashes every regular file. The optional incremental mode reuses verified hashes when the available volume evidence matches and the stable file observations agree. Unverified or incomplete files are retried. **Review refresh** checks the original publication and displays the saved and selected roots, source UUID, scope, exclusions and output path. Confirm only after checking those details.

Each refresh keeps the source UUID, name, comment and exact exclusions. It creates a new publication in a separate catalog. The original file and projects stay unchanged. Inspect the new file before using **Locate catalog** in each linked project on Linux. An invalid original catalog, mismatched root creation time or conflicting volume evidence prevents refresh. When a volume GUID is unavailable, the original path and full rehash are required. A previously populated root that now appears empty cannot be published using this operation.

For the CLI, read the publication from the first command. Substitute it for TOKEN in both following commands and use the exact review value from the second command for REVIEW. To request incremental processing, use <code>--incremental</code> in both commands.

~~~powershell
.\out\ccurate-reader.exe info C:\Catalogs\photos.cci
.\out\ccurate-reader.exe --publication TOKEN review-refresh C:\Catalogs\photos.cci D:\Photos C:\Catalogs\refreshed.cci --rehash
.\out\ccurate-reader.exe --publication TOKEN refresh C:\Catalogs\photos.cci D:\Photos C:\Catalogs\refreshed.cci --rehash REVIEW
~~~

The scan result lists file count, logical bytes, unverified files and reused hashes. The request and review must agree on the prior publication, observed root state, destination and hashing mode.

## Browse in GTK

Select **Browse** and choose a source catalog, then **Open catalog**. The first column shows source details, content totals and exclusions. Select **Open folder** to descend into a folder, **Up** to return or **Root** to start over. Pages contain up to 100 entries. Select a name to inspect metadata, permissions and a recorded SHA-512. **Known locations** lists occurrences within this catalog. **Verify catalog** checks the database offline. It cannot verify the current contents of a disconnected source.

Choose a saved project and select **Open project**. The first column shows the approval state saved in that file, notes, totals and recorded aliases. **Virtual output** opens the plan tree, including implicit parent directories. Select a planned file for its original, destination, hash and saved metadata. **Recorded originals** shows the preferred source name and alternate paths retained at approval. **Source contributions** compares the planned bytes, recorded origin counts, represented bytes and sole-source bytes. **Decisions** lists reviews, rejections, tags and collections. **Verify project** runs structural, checksum and plan validation entirely offline.

Choose a closed portable archive index with **Open ledger**. Browse the recorded archive tree and choose a placement for its executed and current paths, supplier, timestamp, metadata and original names. **Recorded sources** shows which original sources supplied the recorded copies. **Mapping history** lists moves and removals. **Verify ledger** reads and checks the ledger alone. Use an attached archive on Linux for payload verification and restoration. Use a detached export from a quiescent archive rather than copying a live database.

**Find paths** searches the complete catalog, archive index or virtual output for literal, case-sensitive text. A project search includes recorded alternate names and gives one result per matching placement. **Repeated files** returns one representative per repeated nonempty content group in a catalog, or placements with several recorded origins in a project. Empty markers stay separate. CLI equivalents are `find CATALOG TEXT`, `repeats CATALOG`, `project-find PROJECT TEXT` and `project-repeats PROJECT`. Append `OFFSET LIMIT` to page results. Catalog searches accept up to 10,000 rows per request.

The interface calls the adjacent reader executable asynchronously. Each operation requires the publication opened initially. Reopen the file if it was replaced while browsing. File names that GTK cannot display safely appear in the reader's escaped form.

### Example ledger commands

~~~powershell
.\out\ccurate-reader.exe archive-info offline.ccr
.\out\ccurate-reader.exe archive-verify offline.ccr
.\out\ccurate-reader.exe archive-list offline.ccr . 0 100
.\out\ccurate-reader.exe archive-origins offline.ccr 'Pictures/100%25.jpg' 0 100
.\out\ccurate-reader.exe archive-events offline.ccr 0 100
~~~

Path arguments use the escaped values printed by the reader. A literal percent sign is represented by <code>%25</code>. None of these commands opens a path from within the ledger.

## Build

In an MSYS2 UCRT64 terminal, from the repository root, run

```sh
pacman -S --needed make mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-openssl mingw-w64-ucrt-x86_64-zstd
make -j4 reader
out/ccurate-reader.exe --help
pacman -S --needed mingw-w64-ucrt-x86_64-gtk4 mingw-w64-ucrt-x86_64-pkgconf
make -j4 all
out/ccurate-gui.exe
```

The executables use the UCRT64 runtime and shared libraries. Run them in that environment or put the runtime dependencies on the process search path. The CLI alone requires neither GTK nor the media helper.

## Inspect a project

~~~powershell
.\out\ccurate-reader.exe project-info plan.ccp
.\out\ccurate-reader.exe project-verify plan.ccp
.\out\ccurate-reader.exe project-plan plan.ccp . 0 100
.\out\ccurate-reader.exe project-plan plan.ccp Photos
.\out\ccurate-reader.exe project-show plan.ccp 'Photos/beach.jpg'
.\out\ccurate-reader.exe project-origins plan.ccp 'Photos/beach.jpg' 0 100
.\out\ccurate-reader.exe project-sources plan.ccp 0 100
.\out\ccurate-reader.exe project-decisions plan.ccp 0 100
~~~

A project can be moved without its source catalogs. The reader opens only the selected project. Recorded catalog paths, mount bindings and placement names never trigger disk access. Pass `--publication TOKEN` before the verb using the digest from `project-info` to require the exact same saved image on every request.

- **project-plan** lists immediate children. Each row gives the type, escaped path, total bytes, placement count in that subtree and whether the name is an explicit placement. Implicit folders support browsing only.
- **project-show** describes a planned placement. **project-origins** lists the approved names, publication identifiers and selected metadata. A draft can have placements without recorded origins.
- **project-sources** reports source UUID, label, publication, catalog path, preferred placements, planned bytes, recorded names, represented bytes and sole-source bytes. Each payload counts once per source with a recorded origin, even if several paths on that source refer to it. Sole-source bytes count outputs with recorded names on only that source. This describes saved evidence, without asserting eligibility, availability or physical archive contents.
- **project-decisions** lists path-specific decisions by source UUID and path. Content labels carry SHA-512 and byte count. The same pagination and percent escaping as catalog commands apply.

## Inspect a catalog

The examples use a catalog called `archive.cci`, a catalog-relative path and, for the last command, a separate local file.

```powershell
.\out\ccurate-reader.exe info archive.cci
.\out\ccurate-reader.exe verify archive.cci
.\out\ccurate-reader.exe list archive.cci . 0 100
.\out\ccurate-reader.exe list archive.cci Photos 100 100
.\out\ccurate-reader.exe show archive.cci 'Photos/beach.jpg'
.\out\ccurate-reader.exe locations archive.cci 'Photos/beach.jpg'
.\out\ccurate-reader.exe check-file archive.cci 'Photos/beach.jpg' 'E:\Backup\2016.jpg'
```

- **info** reports the source UUID, publication, label, comment, recorded root, totals and exclusions.
- **verify** checks the complete catalog, including checked pages, decoded names, ranges, reciprocal group references and totals. No original files are needed.
- **list** and **locations** return a page header with the available row count and zero-based offset. The default page contains up to 100 rows. Locations include the selected entry. Empty files stay separate.
- **show** returns one row, additional timestamps, ownership policy and raw recorded attributes encoded as hexadecimal. Times use Unix nanoseconds. A zero birth time means unknown.
- **check-file** reads only the explicitly supplied regular file and compares its full SHA-512 and byte count with the selected verified catalog entry. The result says nothing about metadata equality.

Rows contain tab-separated kind, catalog path, size, content verification flag, SHA-512, octal mode, UID, GID and modification time. Non-ASCII bytes, controls and percent signs are escaped as `%HH`. Copy the printed path into a query to address arbitrary Linux names. UTF-8 input works directly. Escape a literal percent sign as `%25`. Catalog separators are forward slashes.

The reader never treats a stored root, name or symlink as a local filesystem instruction. The Windows adapter opens explicit inputs read-only, rejects final reparse points and alternate streams, and denies simultaneous writers during a read. Errors and mismatches return a nonzero exit status. Check it before relying on output, especially when streaming results.

## Interoperability test

Generate the fixture once on Linux using the real scanner, then copy only the resulting `fixture` directory to the test host.

```sh
make -j4 cli reader
python3 tests/windows_reader.py create out/ccurate fixture
python3 tests/windows_reader.py check out/ccurate-reader fixture
```

Run the check with native UCRT64 Python on Windows.

```sh
python tests/windows_reader.py check out/ccurate-reader.exe fixture
make check-reader-gui
```

The GTK test opens the same Linux fixture, checks metadata and locations, visits multiple pages and rejects an unexpected publication. A second fixture checks offline projects, placement details, source totals and decisions. The Windows job also creates fresh catalogs and tests exclusion previews, Unicode names, busy files, indexed hashes, empty files, no-replace publication and temporary-file cleanup.
