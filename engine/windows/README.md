# Offline source catalogs on Windows

`ccurate-reader.exe` opens an existing CCurate source catalog. Use it without a project, a mounted source or an attached destination. It shares the production decoder, integrity checks, Zstandard decompression and OpenSSL digest routines with the Linux engine.

## Run the prebuilt reader

Install the runtime dependencies in MSYS2 UCRT64, then run the extracted executable in the same shell.

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-openssl mingw-w64-ucrt-x86_64-zstd
./ccurate-reader.exe --help
```

The commands below assume a source build. When using the prebuilt archive, omit the `out/` component.

## Build

In an MSYS2 UCRT64 terminal, from the repository root, run

```sh
pacman -S --needed make mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-openssl mingw-w64-ucrt-x86_64-zstd
make -j4 reader
out/ccurate-reader.exe --help
```

The executable uses the UCRT64 runtime and shared libraries. Run it in that environment or put its runtime dependencies on the process search path. GTK and the media helper are unnecessary for these commands.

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
```

This milestone covers offline source inspection and explicit verification. Native scanning, project operations, destination writes and GUI integration on Windows remain separate work.
