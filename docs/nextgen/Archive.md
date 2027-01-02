# Destination archive

Use a dedicated, quiescent target directory. Keep source catalogs and the project outside it. Run the following commands after approving a plan. The restore directory must already exist and be separate from the archive and all recorded source roots.

~~~sh
ccurate preflight PROJECT TARGET
ccurate execute PROJECT TARGET --interactive
ccurate job-status PROJECT TARGET
ccurate archive-verify TARGET
ccurate audit TARGET
ccurate archive-inspect TARGET 0 100
ccurate verify-migration PROJECT TARGET
ccurate export TARGET > origins.jsonl
ccurate export TARGET csv > origins.csv
ccurate export TARGET html > origins.html
ccurate restore-check TARGET SOURCE_UUID NEW_ROOT
ccurate restore TARGET SOURCE_UUID NEW_ROOT
~~~

## Confirm the first destination

The first command above is a read-only estimate. With `--interactive` the CLI repeats preflight, keeps the selected directory open, then asks for `COPY`. It rechecks both the directory and the project snapshot before writing. A changed target or revision requires another review.

For separate commands, run `ccurate preflight PROJECT TARGET` and review the result. If the last line contains `review` and a 64-digit hexadecimal value, pass it to `ccurate execute PROJECT TARGET --review TOKEN`. The token binds the canonical path, project snapshot, archive identity and current directory evidence. It is a change detector. It cannot authenticate media or distinguish perfect clones. An uninitialized target without a high-resolution creation time requires the in-process confirmation. Preflight never writes a marker to the target.

Once execution has bound a project to the archive UUID, resume with `ccurate execute PROJECT TARGET`. Inspect the pending work with `job-status`. Use `verify-migration` to reconcile the saved plan with recorded and actual files, including when source catalogs have been put away.

## What each operation establishes

- Preflight walks the target, hashes regular files including unindexed files, checks space for missing payload bytes and rejects links, special files, conflicting destinations and duplicate nonempty content. Preflight also checks the source tree implied by the recorded origins and rejects contradictory facts for the same original path. It creates no archive files. Execution repeats these checks under an exclusive advisory lock.
- Execution checks the pinned destination directory and expected archive UUID under the writer lock. For a new target it creates **.ccurate/archive.ccr** and saves the UUID in the project before creating any planned paths. A failed project save may leave an empty archive. An approved placement names every known origin. The first occurrence supplies the chosen metadata. A different eligible donor can supply the bytes only after a stable read matches the full SHA-512 and byte count. Changed donors are reported to the project. A change to mode, ownership, modification time or status-change time can trigger a targeted catalog correction even when the bytes still match. The approved output metadata stays frozen. A donor held under an exclusive advisory lock is skipped without treating it as changed. If no eligible readable donor remains, the placement waits in the plan. A new file intent enters the ledger only after staging and verification, or verification of an existing match. For a waiting job, release the lock or reconnect a source and rerun execution after exit code 2.
- Publication uses a private, independently reread staging file. The ledger records intent, verified donor or reuse, then completion after exclusive publication and directory synchronization. A recovery hard link lets a restarted job recognize an interrupted publication. A matching existing path can be reused after content and metadata checks. Empty files and directories retain individual placements.
- Database verification reads the checked roots, frame chain, source references and operation transitions without reading payload files. A valid pending operation can pass this check. Audit additionally reads committed payloads and checks the selected metadata for both regular files and explicit directories. It fails on unsettled ledger operations and stops at the first discrepancy. A clean archive audit cannot establish that every planned placement has been copied. Audits leave no new verification history.
- Export emits one row per origin. Group by operation before summing output bytes. The chosen and supplier fields distinguish planned metadata from the actual byte donor. Status distinguishes reuse, copying, directories and incomplete operations. JSON Lines preserves UTF-8 where valid. A row marked **posix-bytes-latin1** maps each codepoint back to one original byte. CSV and HTML reports use reversible backslash-x hexadecimal escapes for controls, backslashes and invalid byte strings. CSV also escapes leading formula characters.
- Restore checks original paths, space and archive payloads before writing. It recreates retained names for one source UUID, including accepted aliases, directories and empty files. It refuses to overwrite a path. Two placements of the same original empty marker or directory restore to one path only if their recorded facts agree. Distinct original names remain separate. Multiple original names can require more space than the archive. Restore can only reconstruct recorded entries. Interrupted restores can leave verified files in the working directory. Inspect these and use a separate empty directory for a fresh attempt.

## Investigating missing and untracked paths

Run `ccurate archive-inspect TARGET [OFFSET LIMIT]` with the destination connected. The project and source catalogs can be offline. Each invocation checks the ledger, walks the visible archive and hashes every regular file. It leaves the recovery links, ledger and payloads untouched. Keep the target idle throughout. A page limit reduces the report size but still requires the full walk.

The first tab-separated row contains `inventory`, the archive UUID and counts of verified, missing, changed, untracked, candidate, ambiguous and pending paths. Candidate and ambiguous counts are subsets of untracked. The expected path stays missing even when a candidate exists. Every subsequent row contains `finding`, the classification, path, possible original destination if applicable and logical bytes. Paths use percent escapes. Recorded rows use expected lengths. Untracked rows use observed lengths. Directories count as zero bytes.

| Classification | Evidence |
| --- | --- |
| `missing` | A completed destination path is absent |
| `type`, `content`, `metadata` | The path is occupied but its type, payload or selected metadata differs or cannot be confirmed. The first applicable finding wins |
| `pending` | The ledger operation has no completion record |
| `untracked` | An additional path has no exact match to a completed nonempty payload |
| `candidate` | One untracked path matches the full SHA-512 and byte count of a missing nonempty payload, with no competing match |
| `ambiguous` | More than one path matches missing bytes, or the recorded name is occupied by a conflicting object |
| `duplicate` | An untracked path holds bytes still present at the recorded destination |

An exact match cannot establish who moved a file or whether it was copied independently. Even a single candidate may carry different metadata. Empty files and directories never imply moves. Implicit parent folders are omitted. No finding authorizes moving, deleting, adopting or rewriting a path.

The default page contains up to 100 discrepancies. Recorded findings appear first, followed by untracked paths, each group in destination tree order. Use `0 0` for totals only. Exit 0 indicates agreement with the ledger, 2 reports findings, and 1 means inspection could not complete reliably. Unsafe links, special files, unstable reads and damaged ledger records stop inspection. A job that has yet to record some planned files still needs `verify-migration`.

## Comparing offline catalogs with archive evidence

Run this before editing or approving a plan. The project can have different sources from the original migration. Choose the root of a quiescent archive or a detached copy of its `.ccurate/archive.ccr` ledger. A detached ledger records original paths and metadata, so keep it private.

~~~sh
ccurate compare-archive PROJECT TARGET 0 100
ccurate compare-archive PROJECT detached.ccr 0 100
~~~

Both commands compare source catalogs with checked ledger records. They perform no live payload reads or writes. The first row contains the archive UUID, the evidence label `ledger-only` and the number of unavailable source catalogs. A recorded completion cannot prove an output is still intact. Use a live audit or migration verification for that purpose.

| Total | What one row represents |
| --- | --- |
| `covered` | One distinct nonempty source key with a matching recorded completion |
| `new-content` | One distinct nonempty source key with no matching completion |
| `archive-only` | One distinct nonempty completed key absent from complete source evidence |
| `new-name` | One source UUID and path for already covered content with no matching recorded origin |
| `metadata` | One matching origin with different recorded mode, owner, group, timestamps other than access time, or extended attribute bytes |
| `new-marker` | A source directory or empty-file path absent from completed origins |
| `archive-marker` | A recorded directory or empty-file path absent from complete source evidence |
| `unknown` | A missing catalog, unverified or special source entry, unresolved metadata or inconclusive evidence of archive-only data |
| `pending` | A ledger operation awaiting completion |

Each total includes a count and logical bytes. Never sum name, metadata and content bytes together. Two aliases can describe one key and each contributes its own length to the name total. Keys compare all SHA-512 bytes and length. A different payload at an old name remains a distinct key. A missing catalog or any unchecked regular file conservatively moves potential archive-only evidence into `unknown`. Detaching a disk while retaining its catalog does not have this effect.

Only differences have detail rows. The offset and limit select these rows across categories. Each contains `diff`, category, source UUID, percent-escaped original path, percent-escaped destination and logical bytes. A new key uses one representative path. A missing catalog uses empty paths. Limit zero returns totals only. Large comparisons retain decoded ledger evidence, an alias lookup index and a temporary map for each catalog with shared content.

### Compare against live archive outputs

Select **Compare with live check** in Archive or run **ccurate compare-archive PROJECT TARGET 0 100 --verify**. This optional read needs an active archive root. An exported ledger or an unchecked import is insufficient. Use **Stop archive job** to cancel. No source files are opened and no approval, project change or schedule update is needed.

This mode reads all recorded, completed outputs and checks their bytes, selected metadata and identity. The header reports **live**. Each result describes the observation during that pass. Source names and original metadata still come from the saved catalogs and ledger. Untracked files are outside this comparison. Use **Inspect archive** to include them.

| Total | Meaning during a live comparison |
| --- | --- |
| covered | Distinct matching source keys whose archived bytes were verified |
| archive-only | Distinct verified archive keys absent from complete source evidence |
| unconfirmed | Distinct source keys with matching records but no confirmed live bytes |
| live-ok | Completed outputs matching the selected checks |
| live-access | Missing or inaccessible outputs |
| live-bytes | Outputs whose type, bytes or length could not be verified |
| live-metadata | Stable content or directory type with a metadata discrepancy |
| live-unstable | An output lost its identity during the check |

A metadata discrepancy preserves evidence of successfully checked bytes. A damaged or missing copy remains a recorded key, so it does not inflate **new-content**. Its detail row identifies the affected output and original name. Live failures appear before catalog differences. An incomplete read of the archive itself, cancellation or a changed ledger invalidates the comparison. A completed comparison returns zero even if it reports differences.

The CLI checks every completed output on each explicit live invocation, including a totals-only request. The desktop retains the complete list of differences from one check. Scroll through this snapshot without reading payloads again. Start a new check to observe later changes.

## Inspecting a job after restart

Connect the bound destination and open the saved, approved project. Both read-only commands below can run with all original drives disconnected and all source catalogs unavailable. Use the same destination root as the initial execution. A different archive UUID fails the check. Neither command starts copying, scanning or manual analysis.

~~~sh
ccurate job-status PROJECT TARGET 0 100
ccurate verify-migration PROJECT TARGET
~~~

**Job status** compares saved decisions with the checked operation ledger. It does not enumerate or hash the live outputs. A deleted file can therefore still appear as recorded. This command reports the following tab-separated rows.

| Row | Fields after the row name |
| --- | --- |
| `job` | Five count and byte pairs in order of expected placements, matching completions, pending placements, conflicting approvals and ledger entries outside this plan |
| `supplier` | Approved source UUID, number of pending files this source could supply, corresponding bytes |
| `pending` | Percent-escaped destination path, bytes, state and comma-separated potential source UUIDs |

The page offset and limit apply to pending and conflicting paths together in destination tree order. The defaults are 0 and 100. Use 0 and 0 for totals and suppliers only. Source counts overlap when multiple drives can supply the same content. Duplicate aliases on one drive contribute once. Supply is provisional until the donor is read and verified. A `new` file has no recorded operation yet. An `intent` awaits staging or reuse. A `ready` file already has a verified staging or reuse decision. Ready entries, directories and conflicting approvals list no requested suppliers. Resolve a `conflict` before continuing.

**Migration verification** reads the actual destination and checks it against both the approved plan and the validated ledger. It checks full SHA-512 and lengths for completed files, selected metadata, original paths and recorded approval facts. It reports one row per category with a placement count and logical payload bytes. Explicit directories and empty markers each count once with zero payload bytes. Implicit parent folders do not count as separate placements.

| Category | Meaning |
| --- | --- |
| `expected` | All approved placements |
| `verified` | Matching completion record, live object and approved facts |
| `pending` | No ledger entry yet or publication incomplete |
| `missing` | Matching completion record but no live object |
| `mismatch` | Different recorded approval, live type, content or selected metadata |
| `unexpected` | A path outside the plan found in the ledger or on disk, counted once |

The verified, pending, missing and mismatch rows partition the approved plan. Each uses the planned byte count. Unexpected paths use their live size when present and their recorded size otherwise. Up to 20 diagnostics identify example paths while the totals cover all checked paths. Exit code 0 means the three views agree. Exit code 2 reports discrepancies. Exit code 1 means the comparison could not finish reliably, for example after disconnection, a changing directory, an unsafe entry, a damaged ledger or cancellation. A completed plan covers only approved data. Rehearse a separate restore before retiring any originals.

## Resuming a directory tree

New explicit directories stay private while descendants are waiting. On supported targets each receives a temporary `user.ccurate.pending.<UUID>` extended attribute tied to its random READY token. The application removes this marker before applying final metadata in child-first order. Independent finished subtrees can close while another source is absent. Cancellation leaves incomplete directories pending, and a later execution rechecks their ownership. A replacement with the same path and mode alone cannot be claimed. Unknown ownership, unsupported attributes during recovery or interruption during the last metadata change may require manual review.

## Owner selection and complete issue lists

During plan validation, choose local ownership for newly approved outputs when the original account is unavailable. The CLI equivalent is `ccurate approve PROJECT --local-owner`. The selection uses the copying account and the group assigned by the destination. Original numeric owners remain available in the ledger. An already frozen decision retains its policy. Re-approving a saved project cannot silently change earlier outputs.

Use **Issues from this check** to scroll through findings, filter by path or reason, or save the complete TSV to a new file outside source and archive trees. Filtering searches the entire result and starts at the first match. Search for controls and non-UTF-8 bytes using the displayed escapes such as `\x09` or `\xFF`. Export includes every issue from that check, independent of filters. A plan edit makes old review controls obsolete. Check the revised plan again. The desktop keeps the stream privately for the lifetime of the result.

~~~sh
ccurate validate PROJECT --issues
ccurate preflight PROJECT TARGET --issues
ccurate verify-migration PROJECT TARGET --issues
~~~

These commands add `issue` rows with scope, escaped path and escaped reason to standard output. Validation also emits all `invalid` rows, including the source UUID and original path. Preflight emits all `blocked` rows and every eligible `propose-location` pair. An ambiguous match, incompatible metadata or a location occupied by another output has a reason and no suggested move. The four-field issue export and exit codes stay unchanged. Structural errors, inaccessible inventory or a failed identity check can end a check before all paths are inspected. Review its final status before treating the output as complete.

During one inspection, an existing nonempty file with a matching full digest can reuse the inventory read. The check reopens the exact name, holds a read lock where supported, and checks file identity, size, change and modification timestamps and selected metadata. A separate execution or resume performs a fresh inspection. Staged data still gets an independent verification read.

### Destination component limits

On Linux, preflight and restore check the destination filesystem's byte limit
for every new component. After the first absent directory the remaining names
use its nearest existing parent's limit. A different mount can have a different
limit. A failure identifies the path, the zero-based byte offset of the name in
the original path bytes, its byte length and the reported limit. An unknown
limit blocks authorization. Neither review creates a directory.

Use **Move or rename** in Virtual output to shorten the affected name, approve
the revised plan and repeat preflight. The archived original keeps its exact
bytes. For restoration use a compatible target or review an explicit subset
with **Restore only eligible paths**.

## Choosing the original names

The Linux and macOS restore default is the **retained tree**. A rejected alias
stays in archive provenance but is omitted from this restore. An accepted
origin remains in scope even when that source is offline. The archive records
the decision when the placement is created. Disconnecting a source or changing
the project later cannot rewrite that record.

Select **Restore all original names** for historical reconstruction. Both
policies still check the chosen source UUID, subtree, payload and destination.
Changing any policy clears confirmation. For the CLI, repeat the switch and
use the token from the new check.

~~~sh
ccurate restore-preview --all-originals TARGET SOURCE_UUID NEW_ROOT
ccurate restore --all-originals TARGET SOURCE_UUID NEW_ROOT --review TOKEN
~~~

`restore-retention` gives the policy (`retained` or `all`), selected files,
directories and bytes after any partial-restore exclusions, followed by
rejected names omitted and their logical bytes. `restore-omitted` uses the
same fields as `restore-path` to identify each omission. These rows remain
visible in the desktop mapping list. A selection containing only rejected
names has no writable paths under the default policy.

## Checking or restoring just one folder

Suppose the archive stores a single output under **Photos/Summer**, with two original names under **Camera/2016** on one source. Audit uses the output path. Restore uses the original source UUID and original relative path.

~~~sh
ccurate audit TARGET Photos/Summer
ccurate restore-check TARGET SOURCE_UUID NEW_ROOT Camera/2016
ccurate restore-preview TARGET SOURCE_UUID NEW_ROOT Camera/2016
ccurate restore TARGET SOURCE_UUID NEW_ROOT Camera/2016
~~~

Both accepted original names reappear under **NEW_ROOT/Camera/2016**. To select a single file, pass its full relative path. The path must be nonempty and must match a recorded name or a complete directory prefix. Choosing **Camera/2016** excludes **Camera/2016-old**. An absent scope fails instead of producing an empty success.

The complete ledger is still validated. Only selected payloads are read. A scoped audit can succeed while an unrelated file has changed. Only a full audit covers all recorded outputs.

The restore preview counts original files, folders, empty files, total payload bytes, unavailable archive items, destination conflicts, unsupported metadata, paths with recorded-only attributes or local ownership and the number of examples shown. The CLI reports those fields in order after `restore-summary`. Up to 32 `restore-issue` rows identify the reason, original path and archive path. A single missing archive file can affect several original names. An original can have several problems. By default, existing names, unavailable data or unsupported metadata block the entire selection before writing.

**Restore only eligible paths** allows a subset after review. A blocked explicit directory excludes its descendants. Existing files are never replaced. Structural or ledger errors still abort the review. The byte estimate covers eligible files. The extra `restore-policy` row reports eligible paths, skipped paths and the owner policy. Zero eligible paths is an error.

**Use my local account and destination group** applies local ownership to the new files, leaving recorded numeric IDs intact. It does not grant privileges, translate named ACL entries or waive unsupported metadata checks. In the CLI, repeat the same switches before the archive name and supply the review token.

~~~sh
ccurate restore-preview --available-only --local-owner TARGET SOURCE_UUID NEW_ROOT Camera
ccurate restore --available-only --local-owner TARGET SOURCE_UUID NEW_ROOT Camera --review TOKEN
~~~

All three switches are optional. A changed set of eligible paths invalidates the review even when the number of eligible files stays the same. A destination without a strong root identity requires the desktop's open-directory review for these switches. Copying rechecks the selection and archive. An interruption after publication may leave files in place.

Expand **Review restore paths and metadata** to inspect every mapping from the archive to the working folder, including originals whose content is filed elsewhere. Scrolling reads the checked paths from a private temporary file without starting another check. Each path includes logical bytes, mode, owner and group IDs, modification time, archive availability, name conflicts and metadata support. A blocked review can still show the full list. A failed read of the list invalidates confirmation.

The equivalent CLI command `restore-preview` adds a tab-separated `restore-path` row for each selected original. Fields after the tag are kind, escaped original path, escaped archive path, bytes, octal mode, numeric UID, numeric GID, Unix modification time in nanoseconds, archive availability, destination status and metadata status. Require the final `restore-summary` and check the exit code. The program can report paths before discovering a blocker. Neither review command restores any files.

**Cancel check** stops a pending destination or restore review and discards any confirmation. **Check restore** keeps the checked working directory open until confirmation or cancellation. Editing the source UUID, original scope or working directory discards a pending or completed review immediately. Returning to the earlier value requires another check. **Write original paths** verifies the directory, original source, scope and archive ledger again. For a CLI check that returns a `review` row, append `--review TOKEN` to the corresponding `restore` command for the same selection. The token requires a high-resolution creation time. Direct CLI restore remains available without a token and checks the current locations before writing. It cannot detect a change since a previous command.

After interruption, inspect all published files and private directories before trying again. A new restore refuses to overwrite a previously restored path. Select a fresh working folder for a complete retry or select individual missing names. A replacement directory cannot inherit the original folder's metadata during finalization.

## Opting into recurring integrity checks

Create a local schedule file outside the archive and all source trees. One schedule covers an archive UUID and an optional destination subtree. Use separate files for independent scopes. Choose an interval from 1 through 36,500 days. Configuring a schedule reads the checked ledger and leaves all new items due. It never initiates a payload read.

~~~sh
ccurate audit-plan monthly.checks TARGET 30
ccurate audit-plan photos.checks TARGET 7 Photos
ccurate audit-status monthly.checks 0 100
ccurate audit-run monthly.checks TARGET due
ccurate audit-run photos.checks TARGET all
ccurate audit-status monthly.checks 0 100 upcoming
ccurate audit-status monthly.checks 0 100 failed
ccurate audit-run monthly.checks TARGET path Photos/Summer/example.jpg
~~~

Use **Archive integrity** or invoke the CLI to start a run explicitly. **Upcoming** lists verified items in order of their next deadline. **Locate archive** selects a mounted root. **Defer check** dismisses the current view and leaves all deadlines, prior results and outstanding checks in place. No daemon is installed. There is no automatic check during scans, reconnects or startup. An external scheduler can invoke the same command if desired. Integrity checks never start the optional media analyses.

- `audit-status STATE [OFFSET LIMIT]` reads only the local file. It works offline and defaults to the first 100 rows. A zero limit shows totals only. The first tab-separated row contains `schedule`, archive UUID, interval in days, scope, total items, due, failed, skipped and verified counts. A blank scope covers all recorded outputs.
- Each `check` row contains the percent-escaped destination, outcome, last successful check, last attempt, next deadline and logical bytes. Times use Unix seconds. Zero means no timestamp or an immediately retryable check. A verified status is the last recorded observation within the interval. Use `all` to check for changes before the deadline.
- Pass a filter after the limit to see detailed results. Choose `attention` for due, skipped and failed items together, or `due`, `failed`, `skipped`, `verified` or `all`. Use `upcoming` for the verified items ordered by earliest deadline. These filters apply before pagination. Each detailed `check` adds the reason, the last stable successful file payload read and the archive operation number. The reason distinguishes pending copy, inaccessible output, content failure, metadata failure and unstable identity. A successful byte check can coexist with a metadata failure.
- The detailed `run` row reports mode, start, finish, requested, processed, failed, skipped, interruption flag, number matching the filter, next future deadline, number ever verified, oldest retained success in the scope, last successful check of the entire scope and last complete file payload read across that scope. The scope totals do not change with the filter. In the desktop, **Find in plan** looks up the recorded path in the current virtual output. **Inspect** fills the physical audit scope. Neither action edits the archive.
- `audit-run STATE TARGET [due|all|path RELATIVE_PATH]` defaults to due items and retries failed and skipped checks. A full run checks every item in scope. **Recheck item** or `path` checks a single exact recorded output. Checking a directory this way covers its own metadata only. Each completed ledger operation requires a stable read with matching file bytes and selected metadata. An unfinished operation is skipped. A discrepancy marks the item failed and retains the prior success timestamp. Checks never repair or remove files.
- Rerun `audit-plan` with the same scope to change the interval without losing results. The ledger can grow. New in-scope operations join on the next configuration or run. Moved outputs become due again. Removing a recorded mapping leaves observations for other items intact. The state file checks the archive UUID and previous chain digest before adopting a longer ledger. It cannot infer missing placements outside the ledger. Use `verify-migration` to test a complete approved plan.
- Exit 0 indicates a successful command. Exit 2 after a run indicates failed or skipped checks or a partial run with updated local results. An interruption retains completed checks only. Retry due work, or run all again to repeat an interrupted full check. Exit 1 indicates an incomplete operation such as an unavailable archive, invalid state, cancellation before any completed check or output failure. A disconnected archive leaves earlier deadlines in place.

A single pass must check every item to establish a full-scope timestamp. A metadata error can leave the file bytes fully checked. Checking only individual files in separate runs cannot produce a complete pass. Adding, removing or moving a scheduled placement clears the full-scope timestamps while preserving unaffected per-file observations. The date of the most recent full payload read stays unknown for a scope containing only directories.

The local `CCAUDIT3` file contains a checksummed snapshot of the latest run summary, last result, most recent full success and last verified payload read per output. Start a new schedule file for older development builds. It does not contain a full event log. Updates use a synchronized temporary file and atomic publication. Archive evidence, source catalogs and project decisions remain unchanged.

## Read a closed ledger on Windows or Linux

Copy the portable archive index to a local file, for example **offline.ccr**. Use **Open ledger** in the standalone Windows reader or run these commands against that file.

~~~sh
ccurate-reader archive-info offline.ccr
ccurate-reader archive-verify offline.ccr
ccurate-reader archive-list offline.ccr . 0 100
ccurate-reader archive-list offline.ccr Pictures 0 100
ccurate-reader archive-show offline.ccr Pictures/100%25.jpg
ccurate-reader archive-origins offline.ccr Pictures/100%25.jpg 0 100
ccurate-reader archive-find offline.ccr Summer 0 100
ccurate-reader archive-repeats offline.ccr 0 100
ccurate-reader archive-sources offline.ccr 0 100
ccurate-reader archive-events offline.ccr 0 100
~~~

The reader validates the complete ledger, including publication slots, block checksums, operation sequences and mapping changes. All commands are read-only. These browsing commands open only the ledger you selected. They never follow saved source, staging or destination paths. A complete placement describes a recorded result. To confirm the physical data, audit the mounted archive separately.

Use the publication value from **archive-info** with **ccurate-reader --publication TOKEN archive-list offline.ccr** to reject a changed publication. Paths use forward slashes and percent-escaped bytes. Use **%25** for a literal percent sign. Search accepts literal case-sensitive text and checks current outputs, originally executed names and all original paths. A page reports the total matches and zero-based offset. The default limit is 100.

- **archive-list** includes implicit parents and the logical bytes and number of placements under each entry.
- **archive-show** distinguishes the current output, original execution path, preferred metadata and supplier. Reused content has no original byte supplier.
- **archive-origins** marks the preferred original, aliases and the actual supplier for this placement. **archive-repeats** selects nonempty payloads with multiple recorded originals.
- **archive-sources** reports registered original roots, name counts and the number and logical bytes of completed placements supplied by each source. **archive-events** shows mapping changes and removals, with the original path, new path when present and Unix time.

## Compare live file bytes in the portable reader

Open a portable index, enter an absolute path under **Optional live check** and select **Check all file bytes**. Inside a recorded folder, select **Check folder bytes** for its entire subtree, including files outside the visible rows. This excludes siblings with a similar name. For one file, open its recorded placement and select **Check this file's bytes**. The first failing name links back to its ledger details. **Cancel** stops the read. A changed root clears the displayed results.

~~~powershell
ccurate-reader archive-payload offline.ccr 'Pictures/100%25.jpg' E:\Archive
ccurate-reader archive-payloads offline.ccr E:\Archive
ccurate-reader archive-payloads offline.ccr E:\Archive --folder Pictures/Chosen --details
~~~

The folder argument takes the escaped archive path. Add **--details** to the multi-file command to list each outcome, expected bytes and escaped current path as a tab-separated **file** row.

Both commands first compare the active <code>.ccurate/archive.ccr</code> with the open publication byte for byte. An unchecked import, a different revision or a missing ledger cannot authorize the read. The check uses each current destination relative to the selected root. A file must be complete, regular, unlinked to other names and on the same volume. A link, reparse point or inaccessible name fails the check. Windows requires a local drive-letter path and exact long names.

Results identify the archive, selected root, matched and failed counts, and first failing path when available. Any failure returns a nonzero exit status. A match means the primary file bytes passed a length and SHA-512 comparison during this read. Empty markers are checked for zero length. No source path, recorded metadata, directory contents or untracked file is checked. These commands do not update a schedule, activate an index, mark a migration complete or restore files.

## Browse, export and reactivate a portable index

In **Archive → Original names and portable index**, choose **Browse original names**. The top level lists source identifiers and recorded labels. Scroll to load more names. Open a source and its folders to see which physical path holds each original. A date beside an entry is the copy completion time. A detached index can be browsed with all drives disconnected. On an active archive, choose **Select for restore** beside a source, folder or file. The restore form keeps the exact source identity and original bytes. An escaped path is read-only until cleared. Choose a separate folder and review the restore before writing.

~~~sh
ccurate archive-names TARGET_OR_INDEX
ccurate archive-names TARGET_OR_INDEX UUID FOLDER 0 100
ccurate archive-names TARGET UUID FOLDER 0 100 --verify ARCHIVE_UUID
ccurate archive-index TARGET NEW_FILE
ccurate archive-import OTHER_TARGET NEW_FILE
ccurate archive-activate OTHER_TARGET
~~~

**Open archived copy** or `Ctrl+Enter` rechecks the selected file before
passing it to the external application. The preview returns to the current
page or frame, including when the external viewer fails to launch.
An external application can change the archived file.

Pass an empty folder string for the root of a source. Each **Verify names** button checks its labeled range of up to 100 names against the selected archive. Scrolling loads recorded mappings without starting a live check. It reads each distinct output once, even when several original names refer to it. Missing copies, incomplete publication, changed bytes, metadata mismatches and unstable reads appear next to the original names. Folders listed only as parents have no destination of their own. They and entries outside the selected range remain unchecked.

For a CLI page check, pass the archive UUID from the previous page report and request 1 to 100 names. Each mapped file or directory row includes its output path and appends the live result after the copy completion time. A directory with several recorded placements has one row for each destination. The final page row adds the number of distinct outputs checked and the number needing attention. Exit 2 reports findings. A missing final page row means the check was incomplete. A detached ledger has no payload root. An unchecked import stays inactive even when the visible files match. Only a separate full audit can activate it.

The portable index is an exact binary copy of a checked, completed ledger. Save it outside all sources and archives under a new name. It contains paths and metadata, so protect it as carefully as the archive. CSV, HTML and JSONL exports are reports. They cannot be activated as indexes.

Import requires a separate target with no existing `.ccurate` directory. CCurate first creates `.ccurate/unchecked.ccr`. An unchecked index is available for inspection only. Supply the corresponding physical tree, then choose **Audit and activate**. Activation verifies each recorded path, file and selected metadata before publishing the active ledger without overwrite. If a check fails, keep the index inactive, correct the underlying issue and rerun the audit. Activation preserves the archive UUID. Avoid operating independent writable clones under the same identity.

## Correct a moved path or remove a physical copy

Open the project's bound archive. Start with **Inspect physical archive**. These operations apply to physical storage. Editing the virtual plan is a separate action. Keep the target and the sources quiescent throughout the operation.

Management and restore reviews are tied to the mounted archive root, control directory and ledger publication. Moving a review token to a byte-identical copy at the same path cannot authorize it. A management review also checks the selected item and its open parent directories. Recheck after swapping an archive or replacing a file.

From **Original names**, choose **Select in Manage files** beside a recorded file. This selects the current physical location even when several original names share it. A name with control bytes or invalid UTF-8 is shown escaped and held separately. Choose **Clear selection** to type another path. Selection alone never starts a review or a write.

Focus a command in **Manage files** and press **Ctrl+Delete** to review removal. Text entry fields retain their editing keys. In a review, Cancel starts focused. The worker saves affected original paths in a private temporary file. Scroll through the affected originals in either direction without repeating physical checks. The review recycles rows as the list moves. An interrupted or unreadable list cancels the review. **Left**, **Right**, **Tab** and **Shift+Tab** move between the choices. **Space** or **Enter** activates the focused choice and **Esc** cancels. Editing the paths or closing the management section discards the review. Target and restore checks also focus the non-writing choice first.

~~~sh
ccurate archive-folder PROJECT TARGET RELATIVE_PATH
ccurate archive-folder PROJECT TARGET RELATIVE_PATH TOKEN
ccurate archive-manage PROJECT TARGET review-relocate FROM TO --links
ccurate archive-manage PROJECT TARGET relocate FROM TO TOKEN
ccurate archive-manage PROJECT TARGET review-interrupted-move --links
ccurate archive-manage PROJECT TARGET finish-move TOKEN
ccurate archive-manage PROJECT TARGET review-move FROM TO --links
ccurate archive-manage PROJECT TARGET accept-move FROM TO TOKEN
ccurate archive-manage PROJECT TARGET review-remove PATH --links
ccurate archive-manage PROJECT TARGET remove PATH TOKEN
ccurate archive-manage PROJECT TARGET review-recover PATH --links
ccurate archive-manage PROJECT TARGET recover PATH TOKEN
~~~

- **New folder.** Enter the new relative path under **Manage files**. Press **F7** to review creating one real folder with mode `0700` under an existing parent. Confirm separately. An interrupted creation can be reviewed again if the archive has a matching ownership marker. An ambiguous existing path blocks creation.
- **Physical move.** Use **F6** in the expanded management panel for an indexed file or folder, including an empty file, an empty directory or a tree containing only empty entries. Both parents must exist. Untracked descendants, unfinished transfers, unsafe links and name collisions block the operation. The review shows affected original names. Confirmation checks the subtree again and uses an exclusive rename within the archive. For a tree with verified nonempty content, reconcile an interruption after rename with **Check moved file or folder**.
- **Interrupted empty move.** Choose **Review interrupted move** in **Manage files**. Enter only the bound archive root. The review identifies both paths, the affected mappings and the exact recovery action. Before rename, **Keep original path** cancels the intent. After rename, **Finish mapping update** commits the new paths. Once the ledger update has landed, **Finish cleanup** removes the remaining markers. These recovery choices never rename the item again. Cancel leaves the record in place. The command line returns a `review` token and a `relocation` line with `cancel`, `mapping` or `cleanup` followed by both escaped paths. Pass this fresh token to `finish-move` only after review.
- **Empty move requirements.** The archive control directory and the selected item must support writable user attributes. During a confirmed move, CCurate first synchronizes a temporary `user.ccurate.relocation` record on the control directory. A random `user.ccurate.moving.<UUID>` attribute on the item binds it to this transaction. Both markers are temporary. Ownership is checked again after rename and before recovery. If both paths exist, neither exists, a required marker is missing, or a descendant fails verification, stop and inspect the archive. Keep the markers intact. Copy and archive edits are blocked while a move awaits resolution.
- **Externally moved path.** Supply the missing recorded path and the existing new path, both relative to the archive. Review checks the entire recorded subtree at the new location and requires nonempty content evidence. Acceptance rechecks the proposal and records the change. It never moves the physical files. Update the virtual plan separately if intended.
- **Physical removal.** Review one completed, nonempty regular file with one hard link. A connected, eligible recorded original must independently pass a fresh read. An exclusively locked file cannot authorize removal. The confirmation token is returned in the second field of the review. The GTK confirmation starts on Cancel. Confirming repeats the checks, moves the file into a private recovery location, publishes the mapping change and checks the staged file and original again before unlinking. An unchanged approved plan can later place the file again.
- **Interrupted removal.** Preserve any `.ccurate/recover-<archive UUID>-<serial>` file. Inspect the ledger and use **Review staged recovery without overwrite** with the exact previous relative path. Confirm with **Recover staged file**. Both steps check the staged bytes, metadata, link count, parent identity and absence of an existing name. Recovery never continues a deletion. A CLI recovery with no token remains available and performs all current checks without binding to a prior review. If the mapping was already retired, the restored file is untracked. Inspect and reconcile it before continuing. Never discard the recovery file merely because the old mapping disappeared.

Mapping events preserve the original executed destination. JSONL includes the execution evidence, retired placements and mapping changes. The new record kind is 4. A previous reader that does not understand it will reject the ledger. Publishing a change needs room for a second ledger image. Recheck affected audit scopes after maintenance.

## Tested scope and limitations

The Linux integration suite in **tests/next_transfer.c** exercises missing and changed donors, selected metadata, empty entries, collision refusal, locking, target replacement, project binding failure, corruption detection, separately verified payloads, report escaping, scoped audits, original subtree and single-file restore without source files, waiting and cancelled directory trees, paged status by supplier, plan-to-archive discrepancies, and recovery on either side of final hard-link publication. These tests use disposable directories.

On Linux, `make check-fault` also runs `tests/interruption.py`. Empty-move tests interrupt before rename, immediately after rename and after the ledger commit. They check cancellation, marker validation, refusal of conflicting paths, one-time mapping publication and cleanup. The test links the production objects into a separate temporary executable with linker wrappers. One terminates only the test process with SIGKILL immediately after its output hard link succeeds. Another injects ENOSPC during final directory permissions. Restore checks include cancellation and a directory replacement after publication of a verified child. A separate child uses the unmodified CLI with a kernel file-size limit that interrupts staging. For each case the test checks the pending ledger, resumes, verifies every placement, checks for leftover staging links and restores the original file and its user attribute. The linked-output cases must resume without the original disk or a second publication.

A reported failure while finalizing metadata can leave an unfinished directory. When the same marked directory is still pinned, CCurate attempts to reestablish its private mode and synchronize its ownership marker for a retry. If access or storage conditions prevent this, it stops for manual review. These process and syscall tests do not simulate a physical power cut, a controller cache loss or every storage failure.

- The target must support hard links, advisory locking and synchronization of regular files and directories. Unsupported operations stop the job. A torn ledger write, unrecognized staging file, uncertain ownership or interrupted directory metadata operation can require manual review. There is no automatic repair. Do not remove control files or edit the archive during execution.
- The plan keeps the POSIX mode, original numeric owners, timestamps and captured extended attributes per occurrence. Mode and modification time are checked on files and explicit directories. Linux requests no-atime reads where permitted. Later reads can still change access time. Birth and status-change times remain evidence. On Linux, supported POSIX access ACLs and default directory ACLs retain their numeric IDs. CCurate checks them against the approved bytes after applying permissions. An extra access list also fails the audit, even if the mode still matches. Unsupported ACLs, privileged bits and foreign numeric Linux ownership require review. The macOS scanner requests local ownership for the destination while retaining the original numbers. The export fields `owner_policy` and `metadata_partial` describe each original. A partial metadata read can still supply verified bytes for an independent, complete metadata choice.
- Linux applies supported `user.*` attributes. DOS attributes, SELinux labels and Apple annotations on Linux are retained for inspection. Standard Samba `user.DosStream.` and `user.DosStreamExt.` aliases are skipped during collection. A server using private attribute conventions may expose opaque values. CCurate does not enumerate Windows alternate streams. Colons in ordinary names are preserved. A source may need a fresh scan after a metadata error.
- Changes to an already finalized directory can alter its timestamp and cause a later metadata check to fail. Space estimates include rounded payload allocation and archive records. They cannot predict concurrent changes or all filesystem overhead. On Linux, large destination tables and path storage can use anonymous temporary files. Reserve space on the temporary filesystem. Operations, decoded origin lists and sorting overhead still occupy memory. See the format and scale test below.
- Native macOS has POSIX traversal, selected extended-attribute support and regular-file full synchronization. Use case-sensitive storage for distinct letter cases. The [Windows workflow](../../engine/windows/README.md) supports reviewed copy and resume, payload and file time checks, relocation of individual verified files and restore. Use Linux for directory relocation and complete Linux metadata verification. Windows does not reproduce POSIX permissions, native ACLs or alternate streams.
- Checksums detect damaged bytes. They do not authenticate an archive. Use only trusted portable indexes and rehearse a restore on disposable media.

## Operation format and large alias sets

`CCARCH02` stores a 64-bit remaining payload length followed by a 32-bit kind, a 64-bit operation number, the preceding digest, up to 65,536 bytes of payload and a SHA-256 checksum. One reusable 65,620-byte buffer encodes or decodes blocks. The reader checks length, continuation identity, predecessor and checksum before consuming a block. Only the complete logical operation advances the committed root. In a directory READY record the stage field can contain its temporary ownership token. A file READY record uses this field for its private recovery link. The earlier 256 MiB single-record restriction has been removed. The number of origins and supplier ordinal use 32-bit fields. Individual strings, metadata and real memory remain bounded.

Run `make check` and then `CC_TEST_LARGE_ARCHIVE=1 out/transfer-test` for the large case. The Linux fixture exercised 2,097,152 distinct alias paths in one operation, including a metadata field crossing a block boundary and the last alias as supplier. Recovery, full audit, truncation and corruption detection passed. Peak process RSS for the complete transfer suite was 1,314,688 KiB with both the fixture and decoded evidence in memory. This test exceeds the old single-operation limit. The separate 17-million-row benchmark measures catalog access.
