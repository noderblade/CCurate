# Checking and refreshing folders

Open **Files** on a connected source, navigate to an indexed folder and choose **Refresh folder**. The first action is read-only. The other two replace the selected part of the shared inventory, including its descendants.

| Action | Live work | Catalog effect |
| --- | --- | --- |
| **Check direct children** | Compare names and basic attributes one level deep. Available at the source root too. | None |
| **Update folder** | Walk the selected tree. A verified digest can be reused at the same path on a recognized root when size, modification time and change time still agree. | Publish current observations in the selection |
| **Rehash folder** | Walk the same tree and try to read every included regular file in full. | Publish current observations in the selection |

The **Scan** tab also accepts a relative path for either recursive operation. Use **Incremental** or **Refresh** there to update the entire source. All operations respect the saved exclusions. A newly created directory is discovered by updating its indexed parent.

Turn on **Check every 30 seconds while visible** to repeat the read-only check in the background. The control highlights differences, unresolved items and uncertain source identity. Hover over **Refresh folder** for counts and the last check time. Checks pause while the view is hidden or the project is busy. Navigating away, rebuilding the view or a failed check ends the watch. Each check lists the immediate children and reads their attributes without changing the catalog.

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

Use **Scan and details** for the selected source. The catalog retains every unverified regular file across restarts. A retry reads the selected files again, checks for stable content and republishes only successful corrections. If identity is uncertain, the application can check a separate file for evidence of the original root. A missing path stays unresolved until a successful listing confirms its absence.

```sh
ccurate unverified PROJECT SOURCE_UUID 0
ccurate retry PROJECT SOURCE_UUID 'Photos/2024/one.jpg' 'Photos/2024/two.jpg'
```

The first command returns up to 64 pending files and inspects up to 65,536 catalog rows per page. Pass the row number in a `next` record to continue. Retry accepts up to 64 unresolved files. Its result gives the number resolved and the number still pending in the source. An entirely unsuccessful retry reports an error.

## Change exclusions offline

```sh
ccurate exclusion-impact PROJECT SOURCE_UUID 'Photos/private'
ccurate exclude PROJECT SOURCE_UUID 'Photos/private'
ccurate include PROJECT SOURCE_UUID 'Photos/private'
```

Review counts of affected paths, regular files, logical bytes, distinct content groups and placements in the current project. Other projects may share this catalog and are affected on reopening. An exclusion leaves the physical originals and completed archive copies intact.

Removing a rule keeps the existing inventory and marks the expanded scope **Scan required**. The last full scan time is cleared because the old scan covered a smaller scope. A successful whole-source incremental scan or rehash restores it. A folder update leaves the warning in place. Other rules still apply, including parent folders.

## Progress and stability

During a scan the status line reports enumerated rows, observed file bytes, verified and unverified files, reused hashes, incomplete metadata reads, retries and elapsed time. Throughput measures newly hashed stable content. A large file has its own progress and throughput. An estimate appears for that file after a second of reading when its observed length still exceeds the bytes read. The full traversal has no assumed end time.

If a regular file changes during a read, the scanner discards the first observation and attempts one fresh read with new attributes. A second unstable observation stays unverified. A failed directory listing or detected source replacement still blocks publication of the scan.
