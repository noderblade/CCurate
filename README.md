# CCurate nextgen

CCurate helps you decide which files to keep across multiple mounted folders. Scan each source once, work with the catalogs offline, assemble a virtual output, then attach the destination and copy the approved result. The application is written in C11. The Linux build includes the GTK 4 desktop, the headless CLI and a separate media reader.

**Development build.** Use disposable test data first. Keep independent copies of your originals. This branch has a new file format and no legacy reader. The [implementation record](docs/nextgen/Status.md) distinguishes working features from the [approved UX and requirements](docs/nextgen/README.md).

## Build on Linux

GNU Make, a C11 compiler, pkg-config, OpenSSL libcrypto, libzstd, GTK 4, GdkPixbuf, GLib/GIO, Poppler GLib, libarchive and FFmpeg development libraries are required for the full application. On Debian with GTK 4.12 or newer, install the following packages.

~~~sh
sudo apt install build-essential pkg-config libssl-dev libzstd-dev libgtk-4-dev \
    libgdk-pixbuf-2.0-dev libpoppler-glib-dev libarchive-dev libavcodec-dev \
    libavformat-dev libavutil-dev libswscale-dev
make -j4 all
./out/ccurate
~~~

Plain `make`, `make all` and `make -j all` build the same three programs. Keep them together. For a CLI-only installation use `make cli`, which needs only libcrypto and libzstd beyond the compiler and system libraries. Media commands need the separate helper. Use `make install DESTDIR=/tmp/stage` for staged installation. `make package` archives the executables and documentation. These binaries use the host's shared libraries. A packaged binary may require rebuilding from source when library versions differ.

## First project

1. Choose **New project** and save a named project outside the source and destination trees. Use a location with space for independent catalogs and temporary work.
2. Select **Add source**. Choose a mounted folder, enter a label and comment, select a catalog path and review exclusions before scanning. Repeat for other drives. An existing catalog can be attached without connecting the original drive. Use **Bind root** to confirm where it can be read.
3. In **Overview**, check distinct bytes, unverified files and the size of each catalog. **Capacity Planner** compares a hypothetical drive with the current plan and the low and high estimates for all distinct content. Edit the reserve, archive and other allowances. **Compare** supports selected sources, a weighted graph and pair drill-down. **Analysis** includes source-loss and donor reports. Similarity and metadata quality require an explicit manual run.
4. Open **Files** and **Virtual output** in different groups. Pin an output folder. F5 adds a focused file or reviews a batch of marked entries. A duplicate with another name adds no bytes. The plan records the selected origin. Other known occurrences are resolved from the linked catalog publications. Ctrl+S saves the workspace. Use **Layout** to save, apply or delete named arrangements of tabs and panes. Applying one keeps the virtual result and pinned folder intact.
5. Validate and approve the result. In **Copy jobs**, select an existing dedicated target directory, check it and explicitly start copying. **Release target** closes the checked directory if you decide to unmount it before copying. If a source is absent, reconnect it or bind a verified equivalent and resume. Copying never removes source files.
6. Use **Archive** to verify the provenance database, audit the copied files, export a report or restore original paths to another location. See [archive operation and recovery](docs/nextgen/Archive.md).

## CLI example

Use a fresh project path, two existing source directories and a separate, empty destination. All scan paths after the comment argument are exclusions relative to the selected root. The empty string denotes the root for directory queries. The example assumes a file named `Photos/beach.jpg` exists on A.

~~~sh
cc=./out/ccurate
p="$HOME/collection.ccp"
"$cc" init "$p" "Home archive"
a=$("$cc" scan "$p" "$HOME/a.cci" /mnt/a "Camera" "Field drive" cache)
b=$("$cc" scan "$p" "$HOME/b.cci" /mnt/b "Studio" "")
"$cc" status "$p"
"$cc" compare "$p" "$a" "$b"
"$cc" capacity "$p" "$a" "$b"
"$cc" list "$p" "$a" Photos 0 100
"$cc" locations "$p" "$a" Photos/beach.jpg
"$cc" impact "$p" "$a" Photos/beach.jpg Family/2016.jpg
"$cc" add "$p" "$a" Photos/beach.jpg Family/2016.jpg
"$cc" plan "$p"
"$cc" donors "$p"
"$cc" approve "$p"
"$cc" preflight "$p" /mnt/result
~~~

After reviewing the destination, run these steps separately.

~~~sh
"$cc" execute "$p" /mnt/result
"$cc" archive-verify /mnt/result
"$cc" audit /mnt/result
"$cc" export /mnt/result
~~~

Use `ccurate --help` for additional operations. Commands report success with exit code 0, failure with 1 and a waiting transfer with 2. Listing commands use tab-separated fields. Names use percent escapes for control bytes, non-ASCII bytes and the percent sign. Decode once to recover the original bytes. Archive reports have their own documented encodings.

If multiple drives use the same mount path in one project, scanning or explicitly binding one of them releases that exact path from other sources. Their catalogs, original root paths and plan entries remain available offline. Use **Bind root** after swapping a drive. A populated path alone cannot establish physical identity.

A source UUID belongs to a catalog. Neither its local mount path nor a device number identifies it. Source files are read through ordinary OS calls. A pair of verified nonempty files matches by full SHA-512 and byte count. One approved location receives the content, including when another occurrence supplies the bytes. Zero-length files and empty folders remain separate.

### Capacity and uncertainty

The last line of `ccurate capacity PROJECT [UUID ...]` prints `range`, distinct verified bytes, unresolved bytes and the number of unverified files. Add the first two byte values for the high estimate. Both assume the indexed listing and lengths are still current. Each unreadable regular file could be another occurrence of verified content or an entirely new file. Excluded subtrees remain outside the scope. Locate missing catalogs before sizing the whole project.

The desktop planner defaults to an illustrative 500 GB drive, 20% free space, 2 GB for archive records and 10 GB of other overhead. Replace these assumptions with your own figures. The size of an index is unrelated to the free space needed for a physical copy. The final target check still evaluates actual files and available storage.

### Source changes

An ordinary refresh stops if there is no evidence for the original source or if at least two previously indexed file paths disappear and they represent at least half the eligible set. Check the physical mount first. In **Scan and details**, expand the exceptional replacement section and confirm the exact bound root. In the CLI, only use `ccurate refresh-confirmed PROJECT SOURCE_UUID` after independently confirming the correct source and the expected removals. This command replaces the current index and bypasses both coverage checks. It does not keep a previous version.

A missing file during transfer does not remove any catalog row. If a donor has changed, CCurate rechecks just the observed paths, retains unrelated entries and publishes a verified replacement. Review the draft against the new catalog before continuing. In the desktop app the checked target is pinned across the two buttons. Separate CLI calls cannot keep a directory handle open across processes. Check the mount again before the first `execute`. Later runs also check the archive UUID.

## Engineering references

- [Catalog layout, bounds and publication](engine/catalog/FORMAT.md)
- [Measured lookup, scan and merge costs](docs/nextgen/CatalogMeasurements.md)
- [Source loss and donor ranking](docs/nextgen/Exposure.md)
- [Test results, limitations and platform coverage](docs/nextgen/Status.md)
- [Third-party notices](THIRD_PARTY.md)
