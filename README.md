# CCurate nextgen

CCurate helps you decide which files to keep across multiple mounted folders. Scan each source once, work with the catalogs offline, assemble a virtual output, then attach the destination and copy the approved result. The application is written in C11. The Linux build includes the GTK 4 desktop, the headless CLI and a separate media reader.

**Development build.** Use disposable test data first. Keep independent copies of your originals. This branch has a new file format and no legacy reader. The [implementation record](docs/nextgen/Status.md) distinguishes working features from the [approved UX and requirements](docs/nextgen/README.md).

![Linux GTK workspace with three sample sources](docs/nextgen/images/workspace-gtk.png)

## Build on Linux

GNU Make, a C11 compiler, pkg-config, OpenSSL libcrypto, libzstd, GTK 4, Fontconfig, GdkPixbuf, libjpeg, libpng, GLib/GIO, Poppler GLib, libarchive and FFmpeg development libraries are required for the full application. On Debian with GTK 4.12 or newer, install the following packages.

~~~sh
sudo apt install build-essential pkg-config libssl-dev libzstd-dev libgtk-4-dev libfontconfig1-dev \
    libgdk-pixbuf-2.0-dev libjpeg-dev libpng-dev libpoppler-glib-dev libarchive-dev libavcodec-dev \
    libavformat-dev libavutil-dev libswscale-dev
make -j4 all
./out/ccurate
~~~

Plain `make`, `make all` and `make -j all` build the same three programs. Keep them together. For a CLI-only installation use `make cli`, which needs pkg-config, GLib 2, libcrypto and libzstd beyond the compiler and system libraries. GLib supplies Unicode case folding and normalization for [portable target checks](docs/nextgen/Planning.md#portable-output-names). Media commands need the separate helper. Use `make install DESTDIR=/tmp/stage` for staged installation. `make package` uses Python 3 to assemble and verify the offline manuals, then archives them with the executables. Links to source files open the exact GitHub revision for CI packages and the nextgen branch for local packages. These binaries use the host's shared libraries. The Ubuntu 24.04 CI package expects the FFmpeg 6 libraries, including libavcodec.so.60. On systems with a different FFmpeg ABI, build with `make all` against the local libraries.

### Linux desktop integration

On Arch Linux, build against the GTK and FFmpeg versions installed on the machine. To install for the current user, run these commands from the source directory.

~~~sh
sudo pacman -S --needed base-devel pkgconf openssl zstd gtk4 gdk-pixbuf2 libjpeg-turbo libpng poppler-glib libarchive ffmpeg shared-mime-info desktop-file-utils
make -j4 all
make install PREFIX="$HOME/.local"
update-mime-database "$HOME/.local/share/mime"
update-desktop-database "$HOME/.local/share/applications"
~~~

The launcher expects the installation's bin directory on PATH. The application opens one local project at a time. The desktop entry registers CCurate as an available handler for project files. Use the project chooser in Home to attach an offline source or inspect an archive. Staged installs only write inside the requested staging tree. Desktop database updates belong to the installing user or package manager.

## Other platforms

On macOS, build with the Apple command line tools, Python 3 and the following Homebrew dependencies.

~~~sh
brew install make pkgconf gtk4 openssl@3 zstd jpeg-turbo libpng poppler libarchive ffmpeg
export PKG_CONFIG_PATH="$(brew --prefix openssl@3)/lib/pkgconfig:$(brew --prefix libarchive)/lib/pkgconfig"
export CFLAGS="-O2 -I$(brew --prefix openssl@3)/include -I$(brew --prefix zstd)/include"
export LDFLAGS="-L$(brew --prefix openssl@3)/lib -L$(brew --prefix zstd)/lib"
gmake all
gmake package
~~~

Extract CCurate.app before use. The CLI and media process live beside the GUI in Contents/MacOS. Packaging copies linked Homebrew libraries, GTK resources, image loaders and the fallback font into the application. The local ad hoc signature checks package integrity. It provides no publisher identity or notarization. See [macOS packaging](packaging/macos/README.md) for signing options and relocation checks.

On Windows, the [UCRT64 application](engine/windows/README.md) scans or refreshes a source into a new catalog, lists paths needing attention, and reads projects and portable archive ledgers. For a locked regular file on a source with Windows volume evidence, use **Needs attention → Retry this file** after releasing the lock. Review the path and choose a new catalog filename. The other observations and the full scan date are preserved. Compare catalogs in a graph or matrix, inspect shared files and open Disk Usage as rings or a treemap. Search for paths or distinct content in the checked catalogs. When a project is selected, search any subset of its linked catalog publications. The reader reports the selected scope and labels partial results.

Build a virtual output from selected catalogs or continue an existing draft in a separate project file. The original project stays untouched. Review the proposed paths and totals before saving. Choose a coverage goal, label files, review the metadata source, undo draft edits and approve a reviewed plan. To continue from updated observations, review one replacement catalog with the same UUID. Replacing changed file content requires a second decision. Opening a project, catalog or archive never opens its recorded source paths. An explicit check can compare local bytes with an entry or with the archive ledger. Keep the entire Windows bundle together, including the bin and share directories. For a native Windows source with volume evidence, choose **Copy approved plan** and save a separate project bound to the archive. Reopen that project to resume. Windows can verify primary streams, restore original paths and relocate individual verified files. Use Linux for complete metadata audits, directory relocation and the full project workspace. See the [Windows workflow and limits](engine/windows/README.md).

## First project

1. Choose **New project** and save a named project outside the source and destination trees. Use a location with space for independent catalogs and temporary work.
2. Select **Add source**. Choose a mounted folder, enter a label and comment, select a catalog path and choose **Scan entire source**. You can also add optional file and folder exclusions. Repeat for other drives. An existing catalog can be attached without connecting the original drive. Use **Bind root** to confirm where it can be read.
3. In **Overview**, check distinct bytes, unverified files and the size of each catalog. **Capacity Planner** compares a hypothetical drive with the current plan and the low and high estimates for all distinct content. Edit the reserve, archive and other allowances. **Compare** supports selected sources, a weighted graph with source focus and a minimum overlap filter, directional coverage, exact intersections and clickable source or path count buckets. **Analysis** includes source-loss and donor reports. Similarity and metadata quality require an explicit manual run.
4. Open **Files** and **Virtual output** in different groups. Pin an output folder. F5 adds a focused file or reviews a batch of marked entries. A duplicate with another name adds no bytes. The plan records the selected origin. Other known occurrences are resolved from the linked catalog publications. Ctrl+Alt+S saves the workspace. Use **Layout** to save, apply or delete named arrangements of tabs and panes. Applying one keeps the virtual result and pinned folder intact.
5. Validate the plan, inspect the result and approve the reviewed revision. Up to 32 reversible plan edits survive a restart. In **Copy jobs**, select an existing dedicated target directory, check it and explicitly start copying. **Release target** closes the checked directory if you decide to unmount it before copying. If a source is absent, reconnect it or bind a verified equivalent and resume. Copying never removes source files.
6. Inspect remaining work and supplier counts in **Copy jobs**. Enter the number of source slots and select [Order remaining reads](docs/nextgen/SourceOrder.md) to plan the next connections. Run **Verify migration** against the saved plan. A ledger audit alone cannot prove all planned files arrived. Use **Archive** to verify the provenance database, audit the copied files, export a report or restore original paths to another location. See [archive operation and recovery](docs/nextgen/Archive.md).

## Workspace and offline decisions

The project file now uses [CCPROJ revision 3](engine/project/FORMAT.md). Start a new project for this development revision. Attach existing CCC2 source catalogs to the new project. Keep the previous project file separately if it contains work you need. There is no conversion path for older drafts.

- **File** and the **CCurate** button open the same workspace tab. Return to any other tab to continue. Closing the project requires an explicit **Close project** action and confirmation.
- Drag the double grip between panels to resize them. The divider highlights when the pointer is over it. Use **Layout** or **Ctrl+Alt+Arrow** to split any docked view left, right, above or below. Move tabs between groups. Float a secondary group to a separate window. Closing that window docks its tabs again. **Ctrl+Shift+M** moves the main tab into a floating side group or toggles the current secondary group. Use [group locks](docs/nextgen/Workspace.md) to keep automatic tab placement out of a group. **Ctrl+Alt+Z** undoes a layout change. Saved arrangements retain window sizes. The desktop compositor controls placement.
- **Appearance** opens a [settings tab](docs/nextgen/Workspace.md#appearance). **Actions** or **F2** opens a searchable list with icons, shortcuts and availability hints. Use **Ctrl+plus**, **Ctrl+minus** and **Ctrl+0** for text zoom and reset. In Files, **Ctrl+G** opens the source-relative path entry. **Find → Filters** builds a [combined search](docs/nextgen/Search.md) across catalogs. Try `? ext:raw,cr2 sources:1 plan:out` for raw images with a single known source still outside the plan. **Saved** remembers the query and **Report** exports every matching row.
- In **Files**, **Ctrl+F** switches to unsecured entries, including eligible empty folders. Planned entries remain visible. Use **Verify destination before filtering** for a fresh check of the actual archive. **Ctrl+H** opens the original names in Archive and brings you back to the same Files tab.
- **Find** sorts the complete result. Click a heading to sort and click again to reverse. Scroll or drag the scrollbar to reach any match. The same controls work for distinct content, intersections, shared pairs and single-source results.
- To unlink a disk, right-click its name in **Project Explorer** or press **Shift+F10** and choose **Remove from project…**. Review affected decisions and plan history before confirming. The source files, catalog, other projects and archive stay intact. [Review dependencies](docs/nextgen/Refresh.md#catalog-links-and-relocation) before removing a source used in the plan.
- While a new source scans, you can browse and search linked catalogs, check a live folder or refresh one linked source. Project updates are serialized.
- **Files → Refresh folder** compares direct children without changing the catalog. In a subfolder, update or rehash just that subtree. The publication still needs room for a whole replacement catalog. See [verification and scope limits](docs/nextgen/Refresh.md).
- **Preview** shows the recorded metadata and all known locations offline. Hover over a repeated file name in Files or Find for up to six project locations without changing the selection. Click a location in Preview to pin that original. Find all 128 hexadecimal digits under **Indexed SHA-512** in Preview, Details or file Statistics. **Copy SHA-512** copies the recorded value even offline. Expand **Indexed metadata** for timestamps. A preview failure shows selectable diagnostic text in place of the image. On connected sources, **Show hex** or **Ctrl+X** displays 256 live bytes with a decimal or hexadecimal jump field. This view does not reverify content or change any catalog.
- **Files → Compare folders** ranks candidate folders on other sources by shared bytes. Inspect same-name conflicts, renamed matches, metadata changes, missing items and extras in a separate tab. See [folder comparisons](docs/nextgen/Folders.md).
- **Disk Usage** groups paths by extension, detected format, creation or modification year, size band, verified source count or status. Compare logical bytes, distinct bytes and path counts. A digest represented in several buckets counts once inside each bucket. Use the independent overall total for the whole scope.
- Open **Decisions** on a selected item. **Ctrl+P** toggles review, **F8** rejects a path or subtree in this project and **Shift+F8** restores eligibility. A rejection leaves the source and its catalog intact. Content labels follow all verified aliases. Path labels identify a specific location.
- Use **Project decisions** to choose a goal, calculate distinct-content coverage and reopen labeled items. Planned, intentionally omitted, reviewed and still unreviewed content are separate. Unverified paths and exclusion rules use different units. Only a migration check can confirm the result on a destination.
- In **Virtual output**, open **Originals** on a nonempty file. Rank aliases by source, metadata presence, name or path. Changing the selected metadata requires a separate confirmation. This leaves the output path intact and requires a fresh approval. Read [preferred originals](docs/nextgen/Preferred.md) before changing an approved plan.
- **Report** exports the current comparison scope, all matches in a filtered group or the explicitly marked source paths. CSV, HTML and JSONL exports include a scope description. See [report fields](docs/nextgen/Reports.md). The desktop writes a new file outside the known source and target folders.
- **Archive → Inspect physical archive** reads current files, checks recorded placements and lists untracked files. Unique matches to missing destinations are possible moves. This operation cannot change the archive. Scroll through the captured result stored in temporary local storage.
- **Archive → Original names and portable index** browses original trees and exports a checked binary ledger. Imported indexes stay inactive until a live audit succeeds. Read the [recovery and maintenance instructions](docs/nextgen/Archive.md) before accepting a moved path or removing a physical copy.
- **Archive → Compare archive** accepts an archive root or detached ledger. The comparison checks recorded evidence. **Integrity** stores a local schedule and per-file check results. **Run due** checks overdue, skipped and failed items when explicitly invoked. No service starts in the background.

**Detected format** and searches such as `? format:jpeg,png,heif plan:out` use a header hint recorded while hashing. An unknown signature is distinct from an older catalog entry with no observation. Rehash such files to populate their hints. New flags may prevent earlier development builds from opening newly written catalogs. Similarity and metadata quality remain separate, manual actions.

## Appearance and text

Open **Appearance** with **Ctrl+,**. Changes preview immediately. **Apply** saves local defaults for new workspaces from Home, or saves the open project's preferences. **Cancel**, Escape or closing the tab discards the preview.

- **General** sets [text and icon sizes](docs/nextgen/Workspace.md#text-sizes-and-icons). Set the interface, Explorer and file lists independently, then adjust text zoom (50–400%) and icon scale (50–250%). Toggle file type icons, panel borders, row stripes and compact spacing. **Browse fonts** or F5 loads installed monospace styles in the background.
- **Toolbar** controls the [integrated title bar](docs/nextgen/Workspace.md#toolbar-and-title-bar), button labels and command order. Unpinned commands stay available under **More**.
- **Shortcuts** lets you [record or clear key combinations](docs/nextgen/Actions.md#customize-keyboard-shortcuts) and identifies conflicts.
- **Scrollbars** sets independent widths and vertical visibility for file lists and other panels, including Project Explorer. Both start in automatic mode, with 16 px for files and 12 px for panels.
- **Theme editor** builds a custom palette from one of fourteen presets and checks contrast. **Import & export** [moves preferences between workspaces](docs/nextgen/Themes.md) without copying project data.

## Working in Files

Click a source in **Project Explorer** or focus it and press **Enter** to open its root in **Files**. Browse folders in the tab. The chart button beside a source toggles statistics in place.

Files, Find and Virtual output have one continuous scrollbar per list. The desktop reads rows around the viewport as you scroll. Column headings stay above the rows and follow them horizontally. In **Appearance → Scrollbars**, choose a width and vertical visibility separately for file lists and other panels. In Disk Usage the chart and percentages refer to the current location and filters throughout the list. Open a folder to change scope. Go back to return to the previous position.

Use **Ctrl+S** or click a header to sort the entire current folder, including rows outside the viewport. Click again or press **Ctrl+Shift+S** to reverse the direction. Folders stay first. Press **/** to focus the case-sensitive name filter, **Enter** to apply and **Esc** in the field to clear it. **Ctrl+T** switches between modification and creation time. Unknown creation times sort last. Use **Alt+Left** and **Alt+Right** to pan Files or Find. Use **Alt+Shift+Left** and **Alt+Shift+Right** for folder history. These defaults can be changed in Appearance. A long sort can be cancelled inside the tab. **Ctrl+R** starts an incremental scan on a connected source. **Ctrl+Shift+R** requests a rehash.

Use **Enter** to open a folder or focus Preview on a selected file. **Ctrl+Enter** and double-click open the original in its associated application. That application can change the original. **Ctrl+PgUp** and **Ctrl+PgDn** scroll one screen. Reordering follows the focused source and path. If the selection is no longer visible, choose another row before opening, reviewing or rejecting an individual item.

Each Files tab keeps its own last order in memory. Marks survive scrolling, reordering and filtering. Use **\*** to invert visible rows. Review the count of marked paths outside the loaded rows before pressing **F5**. The first F5 on a marked batch shows its impact. Press it again to apply the batch. **Ctrl+Alt+S** saves the filter, date choice and pending marks in the active workspace. A replaced or missing catalog invalidates its own marks. Applying a named layout preserves live pending marks, pinned tabs and unfinished source forms.

**Plan** shows coverage in the virtual output. **Status** reports the scan result in the current catalog. An asterisk flags incomplete metadata, even on a verified or planned file. **Mode** shows the recorded Unix permission bits in octal. Hover there for owner, group, dates and checksum.

The CLI command `directory PROJECT UUID FOLDER ORDER FILTER OFFSET LIMIT` performs the same query. Supply an empty folder for the root and an empty filter for all names. Orders are `name`, `size`, `mtime`, `btime`, `paths`, `sources`, `plan`, `status` and `mode`. Prefix with a minus for descending order. The page header gives the match count, total number of entries and effective offset. Counts reflect the catalogs available to the project. Offline drives remain included when their catalogs are accessible.

### Offline comparisons

Use `groups PROJECT sources|paths COUNT OFFSET LIMIT [UUID ...]` for exact multiplicity or `min-sources` and `min-paths` for cumulative buckets. Use `groups PROJECT only UUID[,UUID...] OFFSET LIMIT [UUID ...]` for an exact set of source catalogs. The optional trailing UUIDs fix the analysis scope. A content group on A, B and C belongs to the A+B pair. It appears under **Only these two** only when C is outside the chosen scope. Empty files remain individual markers.

Unplugged drives still contribute their saved catalogs. A missing catalog file instead makes global search, location counts and whole-project comparisons incomplete. A pair still works when both selected catalogs are available. Folder listings mark partial coverage and show available counts as lower bounds.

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
"$cc" directory "$p" "$a" Photos -size .jpg 0 100
"$cc" locations "$p" "$a" Photos/beach.jpg 0 100
"$cc" groups "$p" min-sources 2 0 100
"$cc" groups "$p" only "$a,$b" 0 100
"$cc" impact "$p" "$a" Photos/beach.jpg Family/2016.jpg
"$cc" add "$p" "$a" Photos/beach.jpg Family/2016.jpg
"$cc" plan "$p"
"$cc" plan-tree "$p" "" 0 100
"$cc" originals "$p" Family/2016.jpg metadata 0 100
"$cc" coverage "$p"
"$cc" donors "$p"
"$cc" validate "$p"
"$cc" approve "$p"
"$cc" preflight "$p" /mnt/result
~~~

After reviewing the destination, run these steps separately.

~~~sh
"$cc" execute "$p" /mnt/result --interactive
"$cc" job-status "$p" /mnt/result
"$cc" verify-migration "$p" /mnt/result
"$cc" archive-verify /mnt/result
"$cc" audit /mnt/result
"$cc" export /mnt/result
~~~

Use `ccurate --help` for additional operations. Commands report success with exit code 0, failure with 1 and either a waiting transfer or completed verification with discrepancies with 2. Listing commands use tab-separated fields. Names use percent escapes for control bytes, non-ASCII bytes and the percent sign. Decode once to recover the original bytes. Archive reports have their own documented encodings.

If multiple drives use the same mount path in one project, scanning or explicitly binding one of them releases that exact path from other sources. Their catalogs, original root paths and plan entries remain available offline. Use **Bind root** after swapping a drive. A populated path alone cannot establish physical identity.

A source UUID belongs to a catalog. Neither its local mount path nor a device number identifies it. Source files are read through ordinary OS calls. A pair of verified nonempty files matches by full SHA-512 and byte count. One approved location receives the content, including when another occurrence supplies the bytes. Zero-length files and empty folders remain separate.

### Capacity and uncertainty

The last line of `ccurate capacity PROJECT [UUID ...]` prints `range`, distinct verified bytes, unresolved bytes and the number of unverified files. Add the first two byte values for the high estimate. Both assume the indexed listing and lengths are still current. Each unreadable regular file could be another occurrence of verified content or an entirely new file. Excluded subtrees remain outside the scope. Locate missing catalogs before sizing the whole project.

The desktop planner defaults to an illustrative 500 GB drive, 20% free space, 2 GB for archive records and 10 GB of other overhead. Replace these assumptions with your own figures. The size of an index is unrelated to the free space needed for a physical copy. The final target check still evaluates actual files and available storage.

### Source changes

An ordinary refresh stops if there is no evidence for the original source or if at least two previously indexed file paths disappear and they represent at least half the eligible set. Check the physical mount first. In **Scan and details**, expand the exceptional replacement section and confirm the exact bound root. In the CLI, only use `ccurate refresh-confirmed PROJECT SOURCE_UUID` after independently confirming the correct source and the expected removals. This command replaces the current index and bypasses both coverage checks. It does not keep a previous version.

A missing file during transfer never deletes a catalog row. A changed donor triggers a targeted reread under the pinned root. CCurate saves a confirmed correction before trying another approved path. That path must still pass full verification. In the desktop app the checked target is pinned across the two buttons. For the first CLI write use `execute PROJECT TARGET --interactive` or pass the review token from preflight with `--review TOKEN`. An unconfirmed first write stops. Once bound, resume with `execute PROJECT TARGET`. Every resume checks the archive UUID.

During a copy, **Pause copy** and **Cancel copy** stop at a safe boundary and keep verified outputs. Both require explicit resumption. The [local progress record](docs/nextgen/Planning.md) distinguishes a deliberate stop from an interrupted run. After an abrupt shutdown it can lag behind the archive.

### What stays fixed after approval

The project records the expected bytes, exact destination name, source labels, original paths and metadata at approval. **Virtual output** and `ccurate plan-details PROJECT [OFFSET LIMIT]` show the chosen origin, its mode and whether the selected or an alternate source is available. Availability is based on the catalogs and the current bindings. A live SHA-512 check still decides which bytes can be published. New aliases require an explicit new decision. An exclusion affecting an approved path requires review. A new scan replaces current catalog facts without creating a source timeline.

The optional volume UUID and root creation time are saved once per source binding in the project. The source's application UUID remains stable. **Check mount** means the observed volume or directory conflicts with the stored hints. Reconnect the original before continuing. Use the exceptional replacement workflow only for an intentional replacement. Without strong evidence the scanner checks for retained content and the copy worker defers uncertain corrections. No marker is written to a source.

Use a case-sensitive destination that supports UTF-8 names, Linux-style permissions, hard links and the required metadata and synchronization operations. Windows alternate data streams are excluded. Original IDs from macOS remain visible in the provenance report, while the copy uses local ownership. See [metadata and validation](docs/nextgen/Archive.md).

**Format change.** This development build uses [project revision 3](engine/project/FORMAT.md) and `CCARCH02`. It cannot open older projects or destination ledgers. Use a fresh project and a separate empty test destination. Independent source catalogs can be attached without the earlier project. Rescan catalogs created before alternate streams were excluded.

## Engineering references

- [Catalog layout, bounds and publication](engine/catalog/FORMAT.md)
- [Measured lookup, scan and merge costs](docs/nextgen/CatalogMeasurements.md)
- [Planning, conflict review and offline job records](docs/nextgen/Planning.md)
- [Source loss and donor ranking](docs/nextgen/Exposure.md)
- [Test results, limitations and platform coverage](docs/nextgen/Status.md)
- [Third-party notices](THIRD_PARTY.md)
