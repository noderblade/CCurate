# Checking and refreshing folders

Open **Files** on a connected source, navigate to an indexed folder and choose **Refresh folder**. The first action is read-only. The other two replace the selected part of the shared inventory, including its descendants.

| Action | Live work | Catalog effect |
| --- | --- | --- |
| **Check direct children** | Compare names and basic attributes one level deep. Available at the source root too. | None |
| **Update folder** | Walk the selected tree. A verified digest can be reused at the same path on a recognized root when size, modification time and change time still agree. | Publish current observations in the selection |
| **Rehash folder** | Walk the same tree and try to read every included regular file in full. | Publish current observations in the selection |

The **Scan** tab also accepts a relative path for either recursive operation. Use **Incremental** or **Refresh** there to update the entire source. All operations respect the saved exclusions. A newly created directory is discovered by updating its indexed parent.

Turn on **Check every 30 seconds while visible** to repeat the read-only check in the background. The control highlights differences, unresolved items and uncertain source identity. Hover over **Refresh folder** for counts and the last check time. Checks pause while the view is hidden or the project is busy. Navigating away, rebuilding the view or a failed check ends the watch. Each check lists the immediate children and reads their attributes without changing the catalog.

## Adding several sources

Use **Add another source** while a new catalog is being built. Each Scan tab owns its progress and stop button. **Copy jobs** can reopen the running tabs. Closing a tab leaves its scan running. Successful scans register their catalog in the same project one at a time, in completion order. Private inventories can overlap, while one writer lock protects the project. Refreshes, retries, moves and other project changes still require exclusive access. An external writer cannot join a desktop scan batch. A running manual analysis yields through the existing scan priority check.

A failed desktop request can leave a local notice under the project's activity log directory. The private file records the requested operation, subject, start time, any sampled progress and the terminal error when available. It cannot certify completion or identify why an unobserved interruption occurred. Review **Past attempts** in Activity before retrying. An interrupted initial scan can reopen its original settings as a separate draft. Check the exclusions again. If a checked catalog already exists, use **Open catalog without scanning**. Dismissing a notice removes only that local notice.

## Catalog links and relocation

Use **Review other linked projects** for the last known local project paths sharing the exact UUID and catalog file. The desktop stores path hints in its private state directory. A worker reopens each project file to count dependent placements, including recorded aliases. Detached links and independent copies of the same UUID are skipped. Unavailable projects show unknown impact. There may be other projects on another computer or outside the local history.

**Locate catalog** follows an existing file after checking the UUID. **Move or rename catalog** requires an unused destination outside source roots. The original remains in place until the new name and the updated project are durable. The command can stage a copy across filesystems and requires room for one complete catalog there. A failed operation may leave two complete names. Check both locations and reopen the project before removing an extra copy. Other projects keep their old link and can use Locate. **Unlink source** changes only the open project and refuses to discard dependent placements.

```sh
ccurate move-catalog PROJECT SOURCE_UUID /storage/catalogs/photos.cci
ccurate locate OTHER_PROJECT SOURCE_UUID /storage/catalogs/photos.cci
ccurate exclusion-impact PROJECT SOURCE_UUID 'Photos/private' --projects OTHER_PROJECT
```

## Embedded fields and retry

File Details and Preview display bounded header observations offline. During hashing the scanner samples up to 256 KiB for JPEG, TIFF, CR2, PNG, WebP, WAV and FLAC signatures. It reads supported EXIF fields, JPEG APP13 payloads, XMP packets, PNG text, RIFF information and FLAC comments when present. Header inspection does not run either manual analysis. The indexed fields are a subset of the original file. Unsupported containers, larger headers, compressed fields and malformed metadata may require separate inspection.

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

The selected tree bounds live source access. The catalog is still an immutable publication, so the operation verifies the prior catalog and builds and checks a complete replacement alongside it. Plan for space for both files and temporary sort data. Progress counts describe the selected tree.

A transient four-byte map per old row translates retained parent references and occurrence IDs. Its size at 17 million rows is about 65 MiB, in addition to the normal builder, verification and directory buffers. The old sorted SHA-512 index is merged sequentially with the new digest runs. Unchanged paths outside the selection require neither random digest lookups nor individual sort records. No older file observations are appended to the new catalog.

The same merge handles offline exclusions and donor corrections. The tests in `tests/refresh_folder.py` compare the resulting hierarchy and digest groups against an independent inventory, including a posting list longer than one merge batch. The root tests in `tests/root.c` exercise an uncertain identity, a matching digest at the wrong path, cancellation and an intermediate directory swap while scanning.

## Retry unresolved files

Use **Scan and details** for the selected source. The catalog retains every unverified regular file across restarts. Retry a single unresolved file, a file with incomplete metadata, or the files on the current page. Each retry reads the selected files again and checks for stable content. A new lock or missing file replaces an earlier verified observation with an unresolved one, so an outdated digest cannot be offered as a verified copy. If identity is uncertain, the application can check a separate file for evidence of the original root. A missing path stays unresolved until a successful listing confirms its absence.

```sh
ccurate unverified PROJECT SOURCE_UUID 0
ccurate unverified PROJECT SOURCE_UUID 0 --details
ccurate retry PROJECT SOURCE_UUID 'Photos/2024/one.jpg' 'Photos/2024/two.jpg'
```

The first command returns up to 64 pending files and inspects up to 65,536 catalog rows per page. Pass the row number in a `next` record to continue. With `--details`, the result also includes incomplete metadata and the reasons observed during scanning. Retry accepts up to 64 unresolved files. Its result counts newly verified files and remaining unverified files, or resolved issues and remaining issues if only metadata changed. When no issue clears the command reports an error. Reopen Scan to see any new reasons.

## Change exclusions offline

```sh
ccurate exclusion-impact PROJECT SOURCE_UUID 'Photos/private'
ccurate exclude PROJECT SOURCE_UUID 'Photos/private'
ccurate include PROJECT SOURCE_UUID 'Photos/private'
```

Review counts of affected paths, regular files, logical bytes, distinct content groups and placements in the current project. The desktop also checks known project links. The command accepts extra project files after `--projects` for an explicit review. Other projects can share this catalog and check dependencies again on reopening. An exclusion leaves the physical originals and completed archive copies intact.

Removing a rule keeps the existing inventory and marks the expanded scope **Scan required**. The last full scan time is cleared because the old scan covered a smaller scope. A successful whole-source incremental scan or rehash restores it. A folder update leaves the warning in place. Other rules still apply, including parent folders.

## Progress and stability

Directory enumeration can take time before a folder is sorted. The status line samples an included path with the label **Pending** and the number of names seen so far in that directory. The directory count includes names before filtering. The sampled path does not enter any coverage calculation. Progress messages escape control bytes, backslashes and invalid UTF-8 bytes. The view can abbreviate a very long path while the catalog preserves every original byte.

During a scan the status line reports enumerated rows, observed file bytes, verified and unverified files, reused hashes, incomplete metadata reads, retries and elapsed time. Throughput measures newly hashed stable content. A large file has its own progress and throughput. An estimate appears for that file after a second of reading when its observed length still exceeds the bytes read. The full traversal has no assumed end time.

If a regular file changes during a read, the scanner discards the first observation and attempts one fresh read with new attributes. A second unstable observation stays unverified. A failed directory listing or detected source replacement still blocks publication of the scan.
