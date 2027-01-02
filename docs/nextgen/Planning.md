# Planning a virtual output

The project saves the draft. You can work from the linked catalogs with the original drives disconnected. Editing the plan leaves the sources and the physical destination unchanged.

## Place a selection

1. Open **Virtual output** and use **Pin here** to choose where new selections go. A batch that is already marked keeps its previous destination.
2. In Files or Find, select a row or mark several paths. Review the output name. **F5** places a simple selection directly. For a marked batch, review the additions and explicitly confirm. Check the marks outside the current view.
3. For identical verified content, open **Review choices**. Keep the existing location, reveal the placement, inspect its [preferred original](Preferred.md), or explicitly move that one placement. Moving it leaves the other proposed additions pending. Two repeated names in the same batch share the first proposed output.
4. For competing names, compare both requests. Change the proposed relative path or untick a request. **Check destinations** runs the full check again before allowing additions. A request for a directory applies to its tree.
5. Focus a row in the output and use **F6** to review moving or renaming it. **F7** creates an explicit virtual folder, including an empty one. **Remove from plan** drops the selected placement and descendants. Review the affected folders and confirm the edit.

Undo and redo operate on the draft. A mixed batch is one edit. Empty files keep individual placements. A new virtual folder has no source or recorded original. Copying creates it with local ownership and mode `0700` where supported.

## Check the numbers

A directory with 60 GiB of distinct content may add only 40 GiB when the draft already represents 20 GiB. Logical bytes count every selected eligible occurrence. Distinct bytes count each selected nonempty content key once. Overlap counts keys already represented anywhere in the plan. A move can change two folder totals while leaving the total planned bytes unchanged.

The read-only commands below take source UUID, source-relative path and output-relative destination triples. Supply real values for the uppercase placeholders. Offsets start at zero.

~~~sh
ccurate impact-mixed PROJECT UUID_A folder Photos UUID_B notes.txt Notes/notes.txt
ccurate preview-mixed PROJECT 0 100 UUID_A folder Photos UUID_B notes.txt Notes/notes.txt
ccurate impact-eligible PROJECT UUID_A folder Photos
~~~

| Row | Fields after the row name |
| --- | --- |
| `impact` | Added placements, additional payload bytes, repeats, total bytes after the edit |
| `skipped` | Number of omissions. A rejected subtree counts once |
| `summary` | Logical bytes, distinct bytes, empty files, directories, overlap bytes |
| `repeat` | Source, original path, proposed destination, existing destination, `planned` or `batch` |
| `omitted` | Source, original path, proposed destination, reason |
| `conflict` | Two sets of status, source, original path and destination. The command fails |

The impact commands show up to 100 repeat and omission rows. Use `preview-mixed` or `preview-eligible` to page through those rows. The eligible variants omit rejected, unverified, special and incomplete-metadata entries. Review omissions before choosing that policy. CLI paths in reports use percent escapes for control bytes, non-ASCII bytes and literal percent signs. Pass the original paths to edit commands.

The following commands edit the project except for the impact and tree queries. Run only the edits you intend.

~~~sh
ccurate add-mixed PROJECT UUID_A folder Photos UUID_B notes.txt Notes/notes.txt
ccurate mkdir PROJECT Archive/Empty
ccurate impact-move PROJECT Photos Archive/Photos
ccurate move PROJECT Photos Archive/Photos
ccurate plan-tree PROJECT Archive 0 100 Archive/Photos
ccurate impact-remove PROJECT Archive/Empty
ccurate remove PROJECT Archive/Empty
ccurate undo PROJECT
ccurate redo PROJECT
~~~

## Validate and approve

**Validate plan** checks the catalogs and the selected decisions. It reports dependencies, alternate suppliers, empty entries, stored metadata and files without a bound reader. **Issues from this check** lets you scroll through, filter and export the [complete list](Archive.md#owner-selection-and-complete-issue-lists). Use **Find in plan** to focus the exact entry, even if it is outside the current view. **Preview original** opens the recorded source and path. For a changed file, use **Changed file** to compare the catalog evidence and review a replacement or omission. Resolve issues and validate again. **Approve this plan** freezes the current decision. A changed project or catalog requires a fresh review.

~~~sh
ccurate validate PROJECT
ccurate approve PROJECT
ccurate preflight PROJECT TARGET
~~~

Preflight reads the target. It reports file reuse, payload bytes, allocation rounding, estimated ledger growth and available space. Actual filesystem metadata costs can vary. Resolve conflicting names and permissions before continuing. For a single verified match under a different name, **Review planned move** proposes that location in the virtual output. Compare the move preview, explicitly confirm the plan edit, renew approval and check the target again. The existing physical file stays in place. A conflict with different metadata or a duplicate group requires separate resolution or another destination. The CLI preview shows up to 100 conflicts with their available `propose-location` rows and up to 100 `reuse` rows for existing matches at agreed locations. Add `--issues` to see every conflict and verified proposal. A proposal that uses a tab or non-UTF-8 byte has an escaped, read-only display in the desktop. Confirming that proposal uses the original bytes. If a recorded archive output still matches a plan entry, its issue links to that entry and its original for inspection. Recovery of a missing recorded file requires archive review. A new preflight supersedes an earlier check. Only start copying after confirming the intended target. See [Destination archive](Archive.md) for copy and recovery commands.

### Target capabilities

**Jobs → Check target** and `ccurate preflight PROJECT TARGET` report the archive lock, the filesystem's reported hard-link limit and whether its extended attribute read interface responds. This inspection creates no temporary files, directories or attributes. CCurate blocks publication when the target reports a hard-link limit below two, the native filesystem is recognized as FAT or exFAT, a missing output would cross a filesystem boundary from staging, or a required attribute cannot be supported. Mapping a mount or share can conceal its native filesystem. An unknown limit or a successful read does not prove that the share permits writing. The copy operation checks actual link creation, selected metadata writes and synchronization.

## Portable output names

In **Jobs**, choose the destination of an approved plan. Enable **Check portable
names for Windows and case-insensitive volumes** before **Check target** to
review an archive that may later move to a more restrictive filesystem. The
setting belongs to this tab. Changing it releases the reviewed target.

Linux normally preserves the exact bytes of POSIX names. The portable check
also runs automatically on recognized NTFS and SMB filesystem types.
Native FAT and exFAT fail the earlier hard-link check. A compatible
staging target can still be checked for names intended for those systems. Each existing directory supplies the rules for names immediately below
it. This covers nested Linux case-folded directories and mounted volumes.
New subdirectories inherit the nearest existing parent's rules. On macOS,
case-insensitive volumes receive folded-name checks. Case-sensitive APFS
and HFS volumes receive normalization checks that preserve case distinctions.
A FUSE mount or a server can hide its naming rules. Select the portable option
explicitly in that case. These checks do not establish support for all file
metadata or predict every volume's Unicode rules.

The checker compares each output component against the other planned paths,
recorded outputs and existing names. It includes implicit parent folders.
For example, `Photos/A` and `photos/B` would merge folders on some volumes.
Folded comparisons use NFD, Unicode case folding and NFC, in that order.
Only the comparison key changes. An existing alias for the top-level
`.ccurate` directory blocks a portable or folded review.
The portable profile additionally checks Windows device names, forbidden
characters, trailing dots or spaces and the component length in UTF-16 units.
The physical target's byte limits still apply.

1. Filter the reported paths or reasons. Review the original and the proposed
   output. A non-UTF-8 byte is displayed as `\xNN`. A literal backslash is doubled.
2. Choose **Resolve name**. Edit the relative path if needed. The proposed suffix
   distinguishes spellings and does not guarantee availability. A conflict
   between two spellings can often be resolved by moving just one of them.
3. Review the affected placements before confirming the move. Moving a folder
   includes its descendants. Recorded archive entries are inspection-only.
4. Approve the revised plan and check the target again. The copy operation
   repeats the check. It cannot apply an unconfirmed suggestion. The original
   names remain in the archive's restore map. Restoring those originals may
   require a different filesystem.

For the CLI, pass the same option to both commands. Use the existing
`impact-move` and `move` commands to edit a placement. A `target-name` row
contains the planned path, original, suggestion and reason, in order. Percent
escapes preserve raw bytes. The separate `issue` records retain their four
public columns. Interactive execution repeats preflight before asking for
confirmation. A cross-process review token also binds the naming option.

~~~sh
ccurate preflight --portable-names PROJECT TARGET --issues
ccurate execute --portable-names PROJECT TARGET --interactive
~~~

## Temporary space for large plans

Linux uses unnamed temporary files for arrays of placements, content lookup slots, destination ordering pointers, decisions, saved undo rows and edit ranges once each array reaches 16 MiB. The same mechanism supports large search and comparison tables. Space for each extension is reserved before mapping. A full or unsupported temporary filesystem can prevent opening, editing or validating the plan. Temporary paths stay out of the project format.

The project groups the fixed fields of approved originals into blocks. Active placements and saved undo rows can share a block. Moving a placement into or out of history keeps its original facts intact. Each block at least 16 MiB in size also uses reserved temporary storage on Linux. An unusually large group of aliases gets a contiguous allocation. The project releases its blocks when the last reader closes the project image. Path strings, alternate names, extended metadata and small blocks still require memory. Mapped pages can contribute to the resident set.

Read-only project views validate saved edits one row at a time. Editing commands load the reversible history. Removing or restoring the whole plan transfers the placement array between the draft and the undo record. Renaming a destination preserves the content index and validates the new destination order. A batch review merges only new decisions into the sorted table. See [the Linux decision and undo measurements](CatalogMeasurements.md#linux-decision-and-undo-measurements).

## When source bytes change

During copying, a discrepancy triggers a fresh read of that path against the pinned source. When the source identity and a stable change are confirmed, CCurate publishes the corrected catalog and saves its new token in the project before reading another supplier or publishing the staged output. This can require a catalog rewrite for each changed path. It leaves the approved names, metadata and original locations intact. A failed correction stops the transfer for review. A disconnected root or [unreconciled shared catalog](Refresh.md) cannot authorize an individual correction.

An eligible original with the approved content can supply the bytes. If the chosen path has changed and no approved equivalent remains, open **Changed file** in Placements or the validation results. Review the new size, hash, metadata, deduplication effect and resulting total. **Use current file** changes one draft row. **Omit from plan** removes it. Both choices require a new approval.

~~~sh
ccurate replacement PROJECT DEST BOUND_TARGET
ccurate replace-current PROJECT DEST TOKEN BOUND_TARGET
~~~

The first command returns a review token as the second field. Use it only after inspecting the proposal. Leave off the last argument before a project has bound an archive. Once bound, reconnect the correct archive. An existing ledger entry, an occupied destination or a changed review token prevents replacement. If the content is already represented elsewhere, review removing the obsolete placement. This workflow never saves an earlier payload as a separate version.

## Read the last job state

| Command | Evidence |
| --- | --- |
| `ccurate job-progress PROJECT [OFFSET LIMIT] [--states] [--if-present]` | Last local copy record with timestamp, revision status, copied, reused and directory counts. Supply both paging arguments for the outstanding paths and their original suppliers at that checkpoint. For the same approved revision, `--states` adds placement and byte totals for finished, waiting for a source or child, pending verification and uncertain work, across all pages. Older revisions show historical totals only. `--if-present` returns an empty result if no archive is bound or the local record is missing. A damaged or incompatible record still reports an error. |
| `ccurate job-status PROJECT TARGET` | Connected archive ledger compared with the approved plan, including unfinished work and potential suppliers |
| `ccurate verify-migration PROJECT TARGET` | Live check of the approved result, recorded operations and physical files |

In **Inspect queue**, use **Affected outputs** next to one potential supplier to see every remaining read it can provide, including shared alternatives. **Locate** opens that source's Scan page so one reviewed binding applies to all its files. **Retry** recomputes demand from current source bindings and the archive ledger. **Pause** stops following connection changes and releases the checked target. Retry preserves the selected source. **Work on available files** checks the destination for the entire approved plan. Confirm **Start or resume copy** to allow writes. A source filter never restricts the copy to those rows.

During a copy, **Pause copy** (also Escape in the job tab) requests a safe stop for later resumption. **Cancel copy** ends this run and records the cancellation. Both preserve verified outputs, the archive ledger and any pending operations. Neither rolls back published files or automatically restarts a copy. Check the target and confirm **Start or resume copy** before continuing. During a migration check use **Stop check**. In the CLI, SIGINT pauses a running copy and SIGTERM cancels it. A request received after completion does not change the result.

Opening **Copy jobs** for an approved project checks for a local checkpoint in the background. It shows the date, phase and counts for finished, waiting, pending verification and uncertain placements of the same revision. Opening the page does not probe a saved destination or start a copy. Dismiss the summary or cancel the local check without affecting any operation.

**Offline progress** reads a private local record under `$XDG_STATE_HOME/ccurate/jobs` or `$HOME/.local/state/ccurate/jobs`. Its lookup depends on the project location and it checks the archive UUID. Moving the project or changing machines can make the record unavailable. An earlier revision supplies historical totals only. Rejected aliases are excluded from the list of approved sources. Recheck current source eligibility after reconnecting.

| Local phase | Meaning at the checkpoint |
| --- | --- |
| `copying` | A writer holds the active record. Counts may change as it verifies outputs. |
| `waiting` | A verified supplier is missing for at least one output. Dependent folders can also be waiting. |
| `paused`, `cancelled` | The run stopped after a pause or cancellation request. The record distinguishes the two. |
| `attention` | A blocking operation failed. Inspect the affected path and the archive before retrying. |
| `incomplete` | The active record has no final checkpoint and no current writer. Counts may lag behind the archive. |
| `recorded` | Copy completed. Use **Verify migration** to check the current files. |

Open **Copy jobs → Offline progress** and scroll through the outstanding paths. In the CLI, run `ccurate job-progress PROJECT 0 100 --states` for the first 100 rows. Each `unfinished` row contains the destination, byte count, reason with a suggested action, comma-separated eligible source IDs, affected supplier UUID and supplier-relative path. Both paths use percent-escaped bytes. The last two fields are empty for folders and rows without a supplier wait. **Review originals** opens the exact placement. **Inspect** or **Locate** opens the source. After resolving the issue, check the target and confirm **Start or resume copy**.

| Observation | Recovery |
| --- | --- |
| Source offline | Reconnect the original disk or an approved alternate. |
| Source locked | Release the lock and retry. |
| Source access denied | Restore permission to traverse parent folders and read the file. |
| Source I/O failure | Check the drive or use an approved alternate. |
| Source changed or no longer confirmed by its catalog | Review the original and the current catalog. Only a verified exact match can supply the approved bytes. A different payload requires a new decision. |

For multiple failed candidates the row shows the first at the highest priority, from confirmed change through lock, denied access, I/O failure, catalog discrepancy and offline. Rejected aliases cannot supply bytes. A successful alternate supersedes the earlier wait.

A private two-bit map per approved placement records completion, waiting, unsettled or outstanding work. Each waiting file adds a checksummed five-byte record with a reason and the index into its frozen origins. The local checkpoint format changed. Recheck the archive and resume to replace an older checkpoint. When a blocking operation stops the job, the affected row distinguishes incomplete staging, failed payload verification, a metadata failure after a successful byte check, incomplete directory attributes and uncertain publication. A successful staged byte check does not imply a completed output.

Each new completion or deferral appends a checksummed 64-byte update. A new snapshot replaces the file when another append would exceed the larger of 64 KiB and the snapshot map with its wait records. The writer flushes updates when an append enters a new second and synchronizes a compact snapshot on completion, waiting, failure, pause or cancellation. A short last append after an interruption cannot advance the count. An invalid complete update causes a read error. A failed local write triggers a fresh snapshot attempt, with further retries limited to once per second and another attempt at the final checkpoint. A process killed between archive publication and the local update, a power loss or unavailable local storage can leave older evidence. The record can never authorize a write, skip verification or establish that a file is still present. Reconnect and inspect the queue before resuming.

## Coverage for a project, source or folder

Open **Project decisions** in the sidebar and select the whole project or a source. A relative folder restricts that source to the named folder and its descendants. Select **Calculate coverage**. Open a nonzero total and scroll through the examples. The list loads up to 100 more rows at a time. Content examples represent distinct verified nonempty keys. Path examples identify individual source names. Exclusions count rules with unknown sizes. Empty files and directories count separately.

The default calculation uses the saved plan. A key placed under another name can cover the source bytes. Enable **Verify archive** and choose a live archive root to test the actual outputs and their recorded original names. The check reads each relevant output once. Scrolling through the results reuses the same observations while the project, scope and ledger remain current. Recalculate to observe external file changes. A detached ledger alone cannot prove live coverage.

The three goal indicators concern distinct content in the selected scope. The first requires verified bytes for all known keys. The second requires verified bytes for every planned key in scope. The third requires a placement or deliberate omission for each group. Reviewing a file alone leaves a decision open. Rejection settles a group only when it covers every occurrence in scope. Missing catalogs, unresolved reads and exclusions limit conclusions about the whole collection. A completed copy and a met content goal can still leave original name, empty entry or metadata gaps. No indicator authorizes deletion.

```sh
ccurate coverage project.ccp
ccurate coverage project.ccp --source "$id" --folder Photos --list outside 0
ccurate coverage project.ccp --archive /mnt/archive --list path-gaps 100
```

The CLI reports the three goals in order as `goals` followed by all content, planned subset and decisions. Each total includes a count and byte count. The byte field for a rule or unknown scope is a placeholder of zero. CLI invocations with `--archive` perform fresh checks. Use any returned total name with `--list` and a zero-based offset.
