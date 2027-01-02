# Checking and refreshing folders

Explorer and source details warn when catalog roots coincide or one is nested under another. The check compares recorded paths and current bindings at directory boundaries. It does not prove that two different paths represent independent hardware.

Linux tries a shared advisory file lock and an open-file-description read lock across the file. Where the latter is unavailable it checks for conflicting record locks. A conflicting writer leaves the file unverified for a later retry. An application can write without cooperating with advisory locks. CCurate also checks identity and attributes around the read.

Open **Files** on a connected source, navigate to an indexed folder and choose **Refresh folder**. The first action is read-only. The other two replace the selected part of the shared inventory, including its descendants.

| Action | Live work | Catalog effect |
| --- | --- | --- |
| **Check direct children** | Compare names and basic attributes one level deep. Available at the source root too. | None |
| **Update folder** | Walk the selected tree. A verified digest can be reused at the same path on a recognized root when size, modification time and change time still agree. | Publish current observations in the selection |
| **Rehash folder** | Walk the same tree and try to read every included regular file in full. | Publish current observations in the selection |

The **Scan** tab also accepts a relative path for either recursive operation. Use **Incremental** or **Refresh** there to update the entire source. All operations respect the saved exclusions. A newly created directory is discovered by updating its indexed parent.

Turn on **Check every 30 seconds while visible** to repeat the read-only check in the background. The control highlights differences, unresolved items and uncertain source identity. Hover over **Refresh folder** for counts and the last check time. Checks pause while the view is hidden or the project is busy. Navigating away, rebuilding the view or a failed check ends the watch. Each check lists the immediate children and reads their attributes without changing the catalog.

## Reconnect a mounted source

An independent catalog can be read offline. Its source UUID identifies the inventory. To change the catalog file location use **Locate catalog**. To select a different physical path for reading the original files, open **Scan** and use **Locate source**.

1. Select the mounted folder. **Alt+S** opens the folder chooser.
2. Choose **Locate source** to compare the saved volume UUID and root creation time with the selected directory. A missing hint is inconclusive. An exact clone can share both hints.
3. Review the evidence and choose **Confirm binding** to save that path in the project. Editing the path invalidates the review. The engine rechecks the directory on confirmation. A known conflict still blocks live reads. Exceptional replacement requires a separate, explicit catalog review.

| State | Meaning and action |
| --- | --- |
| Online | The bound folder matches the available root evidence. Copying still verifies file content. |
| Reconnected | Linux found one matching directory under a different local mount. A whole-source refresh or explicit confirmation saves the new location. |
| Uncertain | The folder opens but root evidence is incomplete. Check the original before refreshing. Content checks protect existing records. |
| Root missing | The saved name is absent or no longer a directory. Remount the volume or locate the folder. |
| Inaccessible | Check permissions and directory access before trying again. |
| Offline | The filesystem or device did not respond. Restore connectivity. |
| Disconnected | No root is selected. An explicit **Disconnect** remains in effect until a new binding is saved. |
| Check mount | A known volume identifier or root creation time conflicts with the saved observation. |
| Ambiguous | More than one match, a shared live path or an unsafe destination prevents automatic selection. Inspect the mounts and select the intended root. |

For a missing or conflicting binding, Linux inspects local device mounts in `/proc/self/mounts`. macOS takes a private `getfsstat` snapshot of local device mounts and skips automounts. A candidate must match both the saved volume UUID and a root creation time with a subsecond component. The search checks only mount roots and complete suffixes of the original path. It reads no file contents. A changed catalog, unavailable identity evidence, inaccessible original or disconnected binding prevents automatic relocation. Other hosts and network shares can use **Locate source**. No source marker, device number or inode is stored in the project.

```sh
ccurate status PROJECT
ccurate check-binding PROJECT SOURCE_UUID /mnt/photos
ccurate bind PROJECT SOURCE_UUID /mnt/photos REVIEW_TOKEN
ccurate unbind PROJECT SOURCE_UUID
```

The check returns a tab-separated `binding` row with the review token, evidence state, saved and observed volume UUIDs and the two creation times in Unix nanoseconds. Zero means unavailable. Pass the token to reject a changed selection between commands. The explicit two-argument binding after the project name remains available for scripts. A binding neither starts a scan nor approves an output.

## Adding several sources

Use **Add another source** while a new catalog is being built. Each Scan tab owns its progress and stop button. **Copy jobs** can reopen the running tabs. Closing a tab leaves its scan running. Successful scans register their catalog in the same project one at a time, in completion order. Private inventories can overlap, while one writer lock protects the project. You can keep browsing, searching and scrolling linked catalogs and checking direct children while a new source is scanned. One incremental update or full rehash of a linked source or subfolder can run alongside those new inventories. It holds the project update lock until its catalog and project changes finish. A completed new scan then reads the latest project before adding its own catalog. A second refresh, removal, retry, move or other conflicting edit must wait. An external writer cannot join a desktop scan batch. A running manual analysis yields through the existing scan priority check.

A failed desktop request can leave a local notice under the project's activity log directory. The private file records the requested operation, subject, start time, any sampled progress and the terminal error when available. It cannot certify completion or identify why an unobserved interruption occurred. Review **Past attempts** in Activity before retrying. An interrupted initial scan can reopen its original settings as a separate draft. Check the exclusions again. If a checked catalog already exists, use **Open catalog without scanning**. Dismissing a notice removes only that local notice.

### Follow a scan in Sources

Starting a scan immediately adds a row under **Sources** in Project Explorer. Each row has its own source name, root and live progress. Select the name to return to the running scan. Closing the Scan tab leaves the job running. **Copy jobs** can also reopen it.

The source count, Files, comparisons and reports use registered catalogs. A new scan stays separate until the verified catalog is published and the project reloads its UUID. A successful scan updates any open Scan tab in place. Closed tabs stay closed.

For an existing source, a refresh or retry shows its progress directly under the original source name, even when collapsed. Select the progress line to reopen the Scan tab. The last published catalog stays linked during the refresh. A stopped or failed refresh leaves an explanation under the source until the next attempt in that project session.

**Stop scan** requests a safe stop. Wait for the worker to finish before retrying. A stopped or failed row offers **Review scan setup**. **Dismiss** hides only the Explorer row. Saved recovery notices remain available in Activity.

### Resume an interrupted first scan

In **Activity → Past attempts**, choose **Review scan setup**. Recheck the original root, catalog file, name, comment and exclusions. Select **Resume interrupted scan**. The regular scan button explicitly starts fresh and replaces that catalog's checkpoint. Opening a notice, launching the program and attaching a drive never start work.

```sh
ccurate scan PROJECT CATALOG ROOT LABEL NOTE [EXCLUSION ...]
ccurate scan-resume PROJECT CATALOG ROOT LABEL NOTE [EXCLUSION ...]
```

On Linux and macOS, initial scans create a private `.ccurate-scan-…` journal beside the chosen catalog when storage supports private permissions, locking and stable root evidence. Its name is derived from the canonical catalog location. The catalog file itself stays unpublished until the traversal and independent verification succeed. The journal stores completed nonempty reads in scan order, using 133 bytes plus the raw relative path per file. It flushes the first record, then every 4,096 new records or 64 MiB of newly read data, and on an orderly stop. It is removed after successful catalog publication. On Linux filesystems with anonymous staging support, killing the process during enumeration leaves the journal alone. The verified catalog is linked directly to its unused final name on supporting volumes. On other filesystems an abrupt shutdown can leave a separate unfinished `.new.*` staging file. Never attach that file.

Resume verifies the scope, mounted root and chained record checksums, then lists the live tree again in order. Only a locked, readable, stable file with the same path, size, modification, change and birth times can reuse SHA-512. Metadata is collected again. New, changed and previously unreadable files require fresh observations. Missing names are never supplied by the journal. An incomplete final record can be retried. Corruption of a complete record stops reuse. The in-memory cursor keeps only one path and digest. An interruption within one file requires reading that file from the beginning. On a source without sufficient root evidence the scanner explains why a fresh read is necessary.

## Catalog links and relocation

Use **Review other linked projects** for the last known local project paths sharing the exact UUID and catalog file. The desktop stores path hints in its private state directory. A worker reopens each project file to count dependent placements, including recorded aliases. Detached links and independent copies of the same UUID are skipped. Unavailable projects show unknown impact. There may be other projects on another computer or outside the local history.

**Locate catalog** follows an existing file after checking the UUID. **Move or rename catalog** requires an unused destination outside source roots. The original remains in place until the new name and the updated project are durable. The command can stage a copy across filesystems and requires room for one complete catalog there. A failed operation may leave two complete names. Check both locations and reopen the project before removing an extra copy. Other projects keep their old link and can use Locate.

**Remove from project…** is available in the source menu in Project Explorer, source Details and Scan. Review the project, UUID and catalog path. CCurate checks which decisions will be lost, how many undo and redo entries will be cleared and which placements need approval again. A directly dependent output blocks removal. Use **Show in Virtual output** to find it and change its chosen original or remove the placement first. The review starts with **Cancel** focused.

**Confirm removal** changes only the open project. Original files, the catalog itself, other projects and completed archive records are preserved. You can unlink a disconnected drive or a missing catalog and attach the catalog again later. Reattaching cannot recover removed decisions or undo history. Disconnect the root instead if you only want to stop live access.

The CLI command `ccurate impact-detach PROJECT SOURCE_UUID` prints a read-only review. The tab-separated fields are `removal`, the blocking placement count, affected approval count, decisions removed, history entries cleared and the escaped first blocking output. When blocked, only the blocking count and first path are meaningful. Use `ccurate detach PROJECT SOURCE_UUID` to apply the change after review.

```sh
ccurate move-catalog PROJECT SOURCE_UUID /storage/catalogs/photos.cci
ccurate locate OTHER_PROJECT SOURCE_UUID /storage/catalogs/photos.cci
ccurate exclusion-impact PROJECT SOURCE_UUID 'Photos/private' --projects OTHER_PROJECT
```

## Embedded fields and retry

File Details and Preview display selected structural fields offline. The scanner samples up to 1 MiB while hashing. The catalog stores up to 256 fields with names of at most 64 bytes, within a 65,535-byte block per file. A value too large to fit can leave a named unavailable field instead. Coverage distinguishes missing or unsupported observations, unreadable headers and exhausted limits. Files with no supported fields in the sample may still have other metadata.

| Header | Sampled observations |
| --- | --- |
| JPEG, TIFF, CR2 | Supported EXIF and GPS fields including camera, lens, exposure and date tags, JFIF density, JPEG APP13 payloads and XMP |
| PNG, GIF, WebP | Dimensions, PNG pixel density, color and text fields, GIF comments, WebP canvas attributes and supported EXIF or XMP blocks |
| BMP, PSD and PSB | Bitmap dimensions and bit depth, Photoshop image header and selected EXIF, IPTC and XMP image resources |
| WAV, AVI, AIFF | RIFF information, WAVE audio format fields and AIFF attributes |
| FLAC, Ogg | FLAC stream information and comments. The first Ogg stream can supply Opus or Vorbis identification and comments, including packets split across pages |
| MP4, MOV, M4A | Selected movie and iTunes text fields from a movie box before or after a large media payload |

For recognized MP4, MOV and M4A containers, the scanner follows the top-level box lengths and counts only structural data towards the sample. In other formats fields beyond the sampled prefix can be absent. The SHA-512 pass reads all bytes. Header inspection does not decode media, validate the entire container or start manual analysis. Previously indexed observations can be reused for unchanged files. A fresh full read captures the newer fields.

```sh
ccurate locations PROJECT SOURCE_UUID photos/one.jpg 0 100 --embedded
ccurate unverified PROJECT SOURCE_UUID 0 --details
```

The enhanced locations response appends coverage and typed fields after the location rows. It includes readable values and the stored field bytes as hex. The detailed pending response separates file-read and metadata reasons. Retry individual pending files or refresh the affected parent to recheck optional observations, including failed embedded fields. A stable unchanged file can retain its SHA-512. Optional header failures leave content identity usable. The approval and archive records preserve the indexed observations separately from physical extended attributes. JSONL archive exports put the embedded bytes and issue in `embedded_hex` and `embedded_issue`.

## Command line

```sh
ccurate check-folder PROJECT SOURCE_UUID
ccurate check-folder PROJECT SOURCE_UUID 'Photos/2024'
ccurate incremental PROJECT SOURCE_UUID 'Photos/2024'
ccurate refresh PROJECT SOURCE_UUID 'Photos/2024'
```

Omit the folder from either update command to scan the entire source. An explicitly empty path is rejected for updates. Relative paths preserve case and names. Absolute paths, empty components, dot components and paths through symbolic links are rejected.

The check prints a tab-separated row containing `children`, binding evidence (`matched` or `uncertain`), then counts of added, missing, changed, matching and unresolved names. The comparison uses file type and permissions, owner and group, modification and change time, and regular file length. It does not open child files or inspect their descendants. A change to a directory's own attributes counts once. An inaccessible name, or a match against a previously incomplete observation, is unresolved. A match says nothing conclusive about content. Use **Rehash folder** for full SHA-512 reads.

## Scope and safeguards

- Only the selected directory and its descendants are enumerated during an update. Components leading to the selected folder are opened from a pinned root. Changes under similarly named folders, hidden exclusions and offline siblings are left alone.
- The binding must still identify the catalog's original path. If the mount moved, perform a whole-source refresh first. A known conflict blocks access. When root evidence is uncertain, a check labels its counts accordingly. An update forces fresh reads and requires at least one non-empty file with the same relative path, length and SHA-512 in the selected tree.
- A newer shared publication may have come from a different drive at the same mount path. Until a whole-source refresh reconciles it, direct checks show uncertain identity, folder updates are blocked and copy-time corrections of individual donor paths are deferred. Even a whole-source incremental refresh reads all included files in this case. Saving a layout, rebinding a path, approving a plan, renaming a catalog or changing exclusions cannot establish continuity with a different publication.
- The loss guard is local to the selection. If at least two previously indexed file names disappear and represent at least half the old file names in that tree, publication stops. An update of a previously populated tree also needs evidence of the original source. A missing folder, incomplete directory listing, disconnection, cancellation or detected path replacement aborts the scan. Verify the mount before retrying. Exceptional replacement is available only for the whole source.
- Unreadable or unstable regular files can be recorded as unverified. Such observations cannot stand in for verified content. A live filesystem can change during any walk. This operation does not create a filesystem snapshot.
- Publishing keeps the source UUID, readable name, comment, exclusions and **Last full scan** date. The new catalog token invalidates dependent views in linked projects. An approved output retains its frozen requirements. A newly observed file is never silently added to it. Neither optional media analysis runs.

## Cost and verification

The selected tree bounds live source access. An incremental folder update that retains every encoded observation and digest mapping keeps the verified catalog file in place. A repeated whole-source update still advances the scan date and publication token. It can clone an identical checked body on Linux filesystems with reflink support, otherwise it copies that body without rebuilding the indexes. Changed publications retain byte-identical compressed frame runs where possible and rebuild the affected inventory into a verified sibling. Plan for space for both files and temporary sort data. Progress counts describe the selected tree.

A transient four-byte map per old row translates retained parent references and occurrence IDs. Its size at 17 million rows is about 65 MiB, in addition to the normal builder, verification and directory buffers. The old sorted SHA-512 index is merged sequentially with the new digest runs. Unchanged paths outside the selection require neither random digest lookups nor individual sort records. No older file observations are appended to the new catalog.

The same merge handles offline exclusions and donor corrections. The tests in `tests/refresh_folder.py` compare the resulting hierarchy and digest groups against an independent inventory, including a posting list longer than one merge batch. The root tests in `tests/root.c` exercise an uncertain identity, a matching digest at the wrong path, cancellation and an intermediate directory swap while scanning.

## Retry unresolved files

Use **Scan and details** for the selected source. The catalog retains every unverified regular file across restarts. Retry a single unresolved file or a file with incomplete metadata. For a batch, select the files and choose **Retry selected**. The count on the button covers the entire selection. The list loads more issues as you scroll and recycles offscreen rows. Each check follows the original path when you scroll back. Scrolling alone never selects or retries a file. Each retry reads the selected files again and checks for stable content. A new lock or missing file replaces an earlier verified observation with an unresolved one, so an outdated digest cannot be offered as a verified copy. If identity is uncertain, the application can check a separate file for evidence of the original root. A missing path stays unresolved until a successful listing confirms its absence.

```sh
ccurate unverified PROJECT SOURCE_UUID 0
ccurate unverified PROJECT SOURCE_UUID 0 --details
ccurate retry PROJECT SOURCE_UUID 'Photos/2024/one.jpg' 'Photos/2024/two.jpg'
printf '%s\0' 'Photos/2024/one.jpg' 'Photos/2024/two.jpg' |
    ccurate retry --stdin0 PROJECT SOURCE_UUID
```

The first command returns up to 64 pending files and inspects up to 65,536 catalog rows per page. Pass the row number in a `next` record to continue. With `--details`, the result also includes incomplete metadata and the reasons observed during scanning. The lookup batch size does not limit the retry selection.

Use either retry command above. For long lists, `--stdin0` takes one NUL-terminated relative path per file, preserving the original bytes. Decode the CLI's escaped path field first. Empty input, repeated paths, missing terminators and entries outside the current unresolved files fail before publication. The result counts newly verified files and remaining unverified files, or resolved issues and remaining issues if only metadata changed. When no issue clears the command reports an error. Reopen Scan to see any new reasons.

## Change exclusions offline

```sh
ccurate exclusion-impact PROJECT SOURCE_UUID 'Photos/private'
ccurate exclude PROJECT SOURCE_UUID 'Photos/private'
ccurate include PROJECT SOURCE_UUID 'Photos/private'
```

Review counts of affected paths, regular files, logical bytes, distinct content groups and placements in the current project. The desktop also checks known project links. The command accepts extra project files after `--projects` for an explicit review. Other projects can share this catalog and check dependencies again on reopening. An exclusion leaves the physical originals and completed archive copies intact.

Removing a rule keeps the existing inventory and marks the expanded scope **Scan required**. The last full scan time is cleared because the old scan covered a smaller scope. A successful whole-source incremental scan or rehash restores it. A folder update leaves the warning in place. Other rules still apply, including parent folders.

## Progress and stability

Set **Appearance → General → Scan updates (ms)** between 100 and 5000 milliseconds. The default is 250 ms. Apply the setting before starting a scan or refresh. Each job keeps its interval until it finishes. In the CLI, set `CC_SCAN_PROGRESS_MS` to an integer in the same range. Invalid values use the default. Sampling limits intermediate messages during enumeration, verification and file reads. The final traversal summary and errors are delivered independently.

Directory enumeration can take time before a folder is sorted. The CLI samples an included path with the label **Pending** and the number of names seen so far in that directory. The directory count includes names before filtering. The sampled path does not enter any coverage calculation. Progress messages escape control bytes, backslashes and invalid UTF-8 bytes. The view can abbreviate a very long path while the catalog preserves every original byte.

Each POSIX desktop **Scan** tab shows the current path relative to the selected root. Size and bytes read appear below the path, followed by a row for speed and file ETA. Hover over an amount for its exact byte count. File ETA uses the measured rate after one second of reading. Reused hashes do not count as new data reads.

The desktop looks ahead through nested folders during the first directory listing. It asks for regular file sizes without reading contents. Linux requests cached metadata where available. This step can take time on large or remote trees. The scanner checks each entry independently. During discovery the meter leaves totals, percentages and scan ETA blank. A failed size estimate can still leave a usable file count. If the scanner discovers a conflict with an estimate, it removes the affected total until the traversal supplies final counts.

Three progress bars track different work.

1. **Files scanned** counts regular paths in the selected root or refreshed folder, including empty files and files pending verification. Exclusions, symbolic links, special files and directories do not count.
2. **Logical bytes covered** counts the size of each processed path, including reused and unverified files, plus the current read. Hard links count once per path. A retry replaces the first attempt. The byte percentage can reach 100% while empty files remain.
3. **Data read** tracks the current file only.

**Scan ETA** estimates time left to traverse the files. It uses time spent reading per logical byte covered and other scan time per file. It appears after at least one second of traversal with enough progress to estimate remaining work. File sizes, lock contention and digest reuse can change the estimate. Inventory checks and publication follow the traversal and have no predicted duration. The command line keeps its streaming row, verification, retry, throughput and elapsed-time diagnostics and performs no additional discovery pass.

If a regular file changes during a read, the scanner discards the first observation and attempts one fresh read with new attributes. A second unstable observation stays unverified. A failed directory listing or detected source replacement still blocks publication of the scan.
