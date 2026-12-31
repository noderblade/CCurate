# Destination archive

Use a dedicated, quiescent target directory. Keep source catalogs and the project outside it. Run the following commands after approving a plan. The restore directory must already exist and be separate from the archive and all recorded source roots.

~~~sh
ccurate preflight PROJECT TARGET
ccurate execute PROJECT TARGET
ccurate archive-verify TARGET
ccurate audit TARGET
ccurate export TARGET > origins.jsonl
ccurate export TARGET csv > origins.csv
ccurate export TARGET html > origins.html
ccurate restore-check TARGET SOURCE_UUID NEW_ROOT
ccurate restore TARGET SOURCE_UUID NEW_ROOT
~~~

## What each operation establishes

- Preflight walks the target, hashes regular files including unindexed files, checks space for missing payload bytes and rejects links, special files, conflicting destinations and duplicate nonempty content. It creates no archive files. Execution repeats these checks under an exclusive advisory lock.
- Execution checks the pinned destination directory and expected archive UUID under the writer lock. For a new target it creates **.ccurate/archive.ccr** and saves the UUID in the project before creating any planned paths. A failed project save may leave an empty archive. An approved placement names every known origin. The first occurrence supplies the chosen metadata. A different eligible donor can supply the bytes only after a stable read matches the full SHA-512 and byte count. Changed donors are reported to the project. Missing donors leave the placement waiting in the plan. A new file intent enters the ledger only after staging and verification, or verification of an existing match. Exit code 2 means reconnect a source and rerun execution.
- Publication uses a private, independently reread staging file. The ledger records intent, verified donor or reuse, then completion after exclusive publication and directory synchronization. A recovery hard link lets a restarted job recognize an interrupted publication. A matching existing path can be reused after content and metadata checks. Empty files and directories retain individual placements.
- Database verification reads the checked roots, frame chain, source references and operation transitions without reading payload files. A valid pending operation can pass this check. Audit additionally reads committed payloads and checks regular-file metadata. It fails on unsettled ledger operations and stops at the first discrepancy. A clean archive audit cannot establish that every planned placement has been copied. Audits leave no new verification history.
- Export emits one row per origin. Group by operation before summing output bytes. The chosen and supplier fields distinguish planned metadata from the actual byte donor. Status distinguishes reuse, copying, directories and incomplete operations. JSON Lines preserves UTF-8 where valid. A row marked **posix-bytes-latin1** maps each codepoint back to one original byte. CSV and HTML reports use reversible backslash-x hexadecimal escapes for controls, backslashes and invalid byte strings. CSV also escapes leading formula characters.
- Restore checks original paths, space and archive payloads before writing. It recreates recorded names for one source UUID, including aliases, directories and empty files. It refuses to overwrite a path. Multiple original names can require more space than the archive. Restore can only reconstruct recorded entries. Interrupted restores can leave verified files in the working directory. Inspect these and use a separate empty directory for a fresh attempt.

## Checking or restoring just one folder

Suppose the archive stores a single output under **Photos/Summer**, with two original names under **Camera/2016** on one source. Audit uses the output path. Restore uses the original source UUID and original relative path.

~~~sh
ccurate audit TARGET Photos/Summer
ccurate restore-check TARGET SOURCE_UUID NEW_ROOT Camera/2016
ccurate restore TARGET SOURCE_UUID NEW_ROOT Camera/2016
~~~

Both original names reappear under **NEW_ROOT/Camera/2016**. To select a single file, pass its full relative path. The path must be nonempty and must match a recorded name or a complete directory prefix. Choosing **Camera/2016** excludes **Camera/2016-old**. An absent scope fails instead of producing an empty success.

The complete ledger is still validated. Only selected payloads are read. A scoped audit can succeed while an unrelated file has changed. Only a full audit covers all recorded outputs.

## Tested scope and limitations

The Linux integration suite in **tests/next_transfer.c** exercises missing and changed donors, selected metadata, empty entries, collision refusal, locking, target replacement, project binding failure, corruption detection, separately verified payloads, report escaping, scoped audits, original subtree and single-file restore without source files, and recovery on either side of final hard-link publication. These tests use disposable directories. They do not simulate actual power loss or every storage failure.

- The target must support hard links, advisory locking and synchronization of regular files and directories. Unsupported operations stop the job. A torn ledger write, unrecognized staging file, uncertain ownership or interrupted directory metadata operation can require manual review. There is no automatic repair. Do not remove control files or edit the archive during execution.
- Metadata includes the recorded POSIX mode, numeric owners, timestamps and captured extended attributes. Regular-file mode and modification time are checked. Access time can change on subsequent reads. Birth and status-change times remain evidence. Ownership changes, privileged bits and unsupported attributes require review. Linux applies user attributes. Link targets, special files, Windows streams and general ACL translation are outside the current copy engine.
- Directory timestamps can change when more children arrive later. Space estimates exclude allocation rounding, ledger growth and concurrent changes. Destination inventory, operations and origin lists currently occupy memory. One encoded operation is limited to 256 MiB. Large-target scalability still needs measurement.
- Native macOS has POSIX traversal, selected extended-attribute support and regular-file full synchronization paths. Those paths still require testing on macOS, including case and normalization conflicts. Windows transfer and restore are unavailable. Linux checks stay enabled.
- Archive relocation, guarded removal, recurring audits and report import remain outside this implementation. Checksums detect damaged bytes. They do not authenticate an archive.
