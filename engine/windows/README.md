# Source catalogs, offline projects and archive ledgers on Windows

`ccurate-reader.exe` opens an existing CCurate project, source catalog or portable archive ledger without mounted sources or an attached destination. It shares the project wire format, plan validation, catalog decoder, integrity checks, Zstandard decompression and OpenSSL digest routines with the Linux engine.

## Run the prebuilt reader

Extract the complete **windows-catalog-reader** artifact. Keep the **bin** and **share** directories together. Start **bin/ccurate-gui.exe** or use **bin/ccurate-reader.exe --help** in a terminal. The Windows GUI requests Cairo by default to support virtual graphics adapters. An explicit GSK_RENDERER environment setting takes precedence.

The commands below assume a source build. When using the prebuilt archive, substitute the bin directory for out. A Windows source build can create the same application directory with **make package** from a UCRT64 shell. Packaging uses Python 3 to verify the offline manuals. The build refuses to merge a previous runtime with the new one. The native CI check opens the bundled reader and starts GTK without the UCRT64 binary directory on the search path.

## Scan a Windows source

Open **Scan or refresh a source into a new catalog**. Choose an ordinary source folder and an unused catalog filename outside it. Give the source a name and optional comment. Select **Whole root**, or open **Browse scope**, expand individual folders and uncheck names to omit. Unchecked folders exclude their descendants. Mixed folders contain an explicit exclusion. The preview includes hidden items and loads more entries as you scroll through an expanded folder. Review the paths and exclusions, then select **Confirm scan**. The resulting catalog opens for offline browsing.

The Windows command accepts the same scope choices.

~~~powershell
.\out\ccurate-reader.exe scope D:\Photos . 0
.\out\ccurate-reader.exe scan C:\Catalogs\photos.cci D:\Photos Camera "First trip" --exclude Private 2024/Skipped
.\out\ccurate-reader.exe scan C:\Catalogs\all.cci D:\Photos Camera "Full source" --whole
~~~

Use exact relative names with forward slashes. The source and catalog directory must support stable handle identity and directory observations. The writer refuses existing destinations, builds a private sibling, checks the complete catalog and publishes the verified handle without replacement. Failed or cancelled listings cannot replace an existing catalog. Keep sufficient free space on the catalog volume for the temporary index runs. A filesystem unable to support these operations requires another location.

The scanner checks the primary stream with SHA-512 under a read handle that excludes writers and deletion. It records Windows file attributes, available timestamps at 100 ns precision, projected Linux modes, local destination ownership and bounded embedded fields. Numeric POSIX owners are unavailable. Windows ACLs and alternate streams are excluded. Reparse points and devices are recorded as special entries without following them. A locked or unreadable file stays unverified and shows its last cause in Details. Reconnect or close writers, then use **Needs attention** to retry. Catalog refresh and project edits create separate files. The reviewed copy and restore actions below write to local folders.

## Refresh a Windows catalog

Open the original Windows catalog. Expand **Scan or refresh a source into a new catalog**, check **Refresh open catalog**, select the current source folder and enter a different, unused catalog filename. The default rehashes every regular file. The optional incremental mode reuses verified hashes when the available volume evidence matches and the stable file observations agree. Unverified or incomplete files are retried. **Review refresh** checks the original publication and displays the saved and selected roots, source UUID, scope, exclusions and output path. Confirm only after checking those details.

Each refresh keeps the source UUID, name, comment and exact exclusions. It creates a new publication in a separate catalog. The original file and projects stay unchanged. Inspect the new file before using **Locate catalog** in each linked project on Linux. The source must match the saved path on the volume and the root creation time. A matching volume GUID permits a different drive letter. When a volume GUID is unavailable, the original path and full rehash are required. A previously populated root that now appears empty cannot be published using this operation.

For the CLI, read the publication from the first command. Substitute it for TOKEN in both following commands and use the exact review value from the second command for REVIEW. To request incremental processing, use <code>--incremental</code> in both commands.

~~~powershell
.\out\ccurate-reader.exe info C:\Catalogs\photos.cci
.\out\ccurate-reader.exe --publication TOKEN review-refresh C:\Catalogs\photos.cci D:\Photos C:\Catalogs\refreshed.cci --rehash
.\out\ccurate-reader.exe --publication TOKEN refresh C:\Catalogs\photos.cci D:\Photos C:\Catalogs\refreshed.cci --rehash REVIEW
~~~

The scan result lists file count, logical bytes, unverified files and reused hashes. The request and review must agree on the prior publication, observed root state, destination and hashing mode.

## Review incomplete observations

**Needs attention** lists each affected path once. Read the separate content, attribute and embedded-field reasons, then select the path to inspect all recorded details. A malformed optional header can coexist with a verified primary file hash. **Prepare retry by refresh** opens the reviewed refresh form for a Windows catalog with recorded root evidence. It rechecks the saved scope and enables reuse when supported. Review the current root and a new filename before confirming. For other catalogs use the platform that made the scan.

For a Windows catalog with volume evidence, choose **Retry this file** beside an unverified regular file. Select the original source root and an unused catalog filename. **Review file retry** shows the exact relative path, recorded problem, size and binding. **Confirm file retry** reads only that file and rebuilds the catalog index from the saved entries. The old catalog and projects stay unchanged. The new catalog preserves the full scan date and all other entries, including unrelated unresolved files. Use **Check full scope instead** to discover other changes or retry incomplete metadata.

```powershell
.\out\ccurate-reader.exe --publication TOKEN review-refresh C:\Catalogs\photos.cci D:\Photos C:\Catalogs\retry.cci --retry Album/100%25.jpg
.\out\ccurate-reader.exe --publication TOKEN refresh C:\Catalogs\photos.cci D:\Photos C:\Catalogs\retry.cci --retry Album/100%25.jpg REVIEW
```

Pass the escaped path from **issues**. Both steps check the volume, root creation time, exact path components, size, creation time and modification time. The review also binds the current file number and change time. A locked, changed, missing or redirected file prevents publication. A successful retry establishes the current primary stream hash. It cannot establish the previous bytes of an unverified file.

~~~powershell
.\out\ccurate-reader.exe issues C:\Catalogs\photos.cci 0 100
~~~

The response includes the path, observed bytes and separate content, attribute and header reasons. The issue total counts affected paths once, even when multiple fields were unavailable.

## Prepare an offline project draft

Open **New project and virtual output**. Choose a title and an unused absolute .ccp path outside all source folders. Use **Attach open catalog** to include the catalog you are inspecting. To select a file or a complete folder, click its name and choose **Add to new draft** in Recorded details. This also attaches its catalog. Open another catalog to continue selecting across sources. The draft keeps each explicit publication and its selections as you browse.

Use **Add virtual folder** to retain an empty output folder. Enter project notes if needed. A blank notes field keeps the existing notes when continuing a draft. The CLI accepts <code>--notes TEXT</code> and repeated <code>--folder PATH</code> before the catalog groups. A quoted empty notes argument clears existing notes.

Edit the destination beside each selection. These are virtual paths with forward slashes and the reader's percent escapes. Use **Remove choice** or **Detach from draft** to undo selections before saving. Neither operation changes files on disk. **Review draft** validates the catalogs, rejects conflicting names and reports planned files, folders, empty files, total bytes, omissions and repeated placements. One nonempty payload appears only once. The first selection keeps its name and metadata preference. Empty files remain individual. **Create draft** verifies the newly encoded project before publishing it without replacement, then opens it for inspection.

The CLI supports the same operation. Use the publication shown by <code>info</code> in place of TOKEN. Repeat the catalog group to add sources, or omit all groups for an empty project.

~~~powershell
.\out\ccurate-reader.exe info C:\Catalogs\photos.cci
.\out\ccurate-reader.exe preview-draft C:\Plans\trip.ccp "Trips" --catalog C:\Catalogs\photos.cci TOKEN --place Family Photos/Family
.\out\ccurate-reader.exe new-draft C:\Plans\trip.ccp "Trips" --catalog C:\Catalogs\photos.cci TOKEN --place Family Photos/Family
~~~

Both commands verify only the explicitly chosen catalogs. Neither opens original files or reconnects a stored binding. The application rejects unverified files and special objects in a placement. Limit very large selections to complete folders where possible, because Windows limits the length of a command line. The draft records portable catalog paths such as <code>/C:/Catalogs/photos.cci</code> with empty source bindings. On Linux, use **Locate catalog** for each source and explicitly bind the live roots before copying. The Linux workspace can undo the selection as one edit. Windows can continue or approve an unbound draft as a separate version. Use the approved version for a reviewed copy on Windows.

### Continue a draft

Choose **Open project**, then **Continue open draft**. Select **Use this catalog path** for each source you want to confirm under **Source contributions**. Review the displayed paths before doing this, especially on network shares. If a link is missing or has moved, use **Open catalog** and **Attach open catalog** for that publication instead. All saved sources require explicit confirmation. No catalog path is opened merely by loading a project.

Select a placement under **Virtual output**. Queue **Move in new draft** with a relative output path, or choose **Omit from new draft**. These edits also cover descendants of a selected folder. **Undo choice** removes one proposed change before saving. To add files, open a confirmed or additional catalog and select **Add to new draft**. Enter a new project filename and use **Review draft**, then **Create draft**. The original project stays untouched. The new revision keeps the existing notes, layout, decisions, undo history, bindings and stored metadata. New edits follow the same undo and redo rules as on Linux.

For example, use the publication from <code>project-info</code> as BASE and the confirmed catalog publication as TOKEN. State virtual changes before the catalog groups.

~~~powershell
.\out\ccurate-reader.exe preview-draft C:\Plans\next.ccp "Trips" --from C:\Plans\trip.ccp BASE --move Photos/Family Family --catalog C:\Catalogs\photos.cci TOKEN
.\out\ccurate-reader.exe new-draft C:\Plans\next.ccp "Trips" --from C:\Plans\trip.ccp BASE --move Photos/Family Family --catalog C:\Catalogs\photos.cci TOKEN
~~~

Use <code>--remove DESTINATION</code> to omit a placement from the new version. A different project publication or catalog token prevents the edit. Use the separate catalog change review for a different publication. Approved projects and projects with a bound archive remain read-only in this view.

### Undo, redo and project decisions

When continuing a saved draft, use **Undo saved edit** or **Redo saved edit** to select a point in its placement history. **Review draft** lists the steps, affected placement counts and the first path in each batch. Saving the result to a new file leaves the original edit history intact. New placement edits follow the selected step and cut off the redo branch in the new version. **Undo choice** only cancels a pending change.

Choose a project goal beside the draft fields. **Keep goal** retains the saved choice or uses all content in a new project. In a catalog, select an entry and expand **Project decisions** in Recorded details. Choose reviewed, rejected, tag or collection. For a tag or collection, enter a name and choose the exact path or matching content. Content choices require verified, nonempty files with the same SHA-512 and byte count. **Apply to draft** adds a decision and **Clear in draft** removes it. These controls also attach this catalog if needed. Use **Remove decision** to cancel a pending decision. Rejecting a folder affects its descendants and can block approval of a planned file. Inspect saved choices under **Decisions** in the project.

In the CLI, put <code>--undo COUNT</code> or <code>--redo COUNT</code> immediately after the base publication. Give the goal before attaching catalogs. Place each decision after its catalog. Use <code>on</code> or <code>off</code>. Path choices use the reader's percent escapes. Tag and collection names are literal text.

~~~powershell
.\out\ccurate-reader.exe preview-draft C:\Plans\review.ccp "Trips" --from C:\Plans\trip.ccp BASE --undo 1 --goal subset --catalog C:\Catalogs\photos.cci TOKEN --review Family on --reject Family off --tag Family/river.jpg content Summer on --collection Family path Trips on
~~~

Change the command to <code>new-draft</code> to save the reviewed choices. For a decision about a folder or file, choose a path present in the confirmed catalog.

### Review a new catalog publication

Continue a saved draft. Under **Source contributions** confirm each unchanged catalog. For the source that changed, open its new catalog and choose **Attach open catalog**. Select a new project filename and choose **Review catalog change**. The catalogs must have the expected source UUIDs and exactly one must carry a different publication. Review its label, paths, recorded source root, lost decisions and undo history, totals and up to 100 affected placements. Choose **Save new catalog link** only if these are the changes you want.

The new project keeps the planned byte hashes and destinations. It clears that source's live binding and mount hints. Exclusions remove affected saved origins and invalid history. Existing approved metadata on unaffected placements stays frozen. This review cannot confirm the identity of a mounted drive. Check the source before binding a root in the main workspace.

~~~powershell
.\out\ccurate-reader.exe review-catalog-change C:\Plans\trip.ccp BASE C:\Plans\updated.ccp --catalog C:\Catalogs\photos-new.cci NEW_TOKEN
.\out\ccurate-reader.exe change-draft-catalog C:\Plans\trip.ccp BASE C:\Plans\updated.ccp REVIEW --catalog C:\Catalogs\photos-new.cci NEW_TOKEN
~~~

### Review a changed file

Continue the updated draft, confirm the saved publications, and choose a new project filename. Select the affected placement under **Virtual output** and choose **Review changed file**. Compare the old and new SHA-512, file size, metadata and effect on total planned bytes. **Replace in new draft** explicitly adopts the verified current content for this placement. The resulting draft can be undone and needs fresh approval. The operation is blocked if another approved donor still supplies the original, the new content already has a placement, or the chosen path is unavailable, unverified, rejected or missing required metadata.

~~~powershell
.\out\ccurate-reader.exe review-replacement C:\Plans\updated.ccp BASE C:\Plans\changed.ccp Photos/Family/river.jpg --catalog C:\Catalogs\photos-new.cci NEW_TOKEN
.\out\ccurate-reader.exe replace-draft C:\Plans\updated.ccp BASE C:\Plans\changed.ccp Photos/Family/river.jpg REVIEW --catalog C:\Catalogs\photos-new.cci NEW_TOKEN
~~~

For each review, use BASE from that draft's **project-info** and REVIEW from the corresponding review command. Repeat <code>--catalog</code> for every source, including unchanged ones. The old draft, source files and existing catalogs remain untouched. Replace a placement in a bound archive only through the main workspace, which also checks its execution history.

### Choose a metadata source

Continue the saved draft and confirm its original catalogs. Open a nonempty file under **Virtual output** and choose **Compare metadata origins**. The list compares verified occurrences of the same bytes across the confirmed catalogs. It identifies the saved choice, rejected paths and entries missing required attributes. **Use this metadata** queues a preference for the new version. Review the draft, then save it to an unused filename. The output path and planned size stay the same. Approval is separate.

~~~powershell
.\out\ccurate-reader.exe draft-origins C:\Plans\trip.ccp BASE Photos/Family/river.jpg 0 100 --catalog C:\Catalogs\photos.cci TOKEN
.\out\ccurate-reader.exe preview-draft C:\Plans\choice.ccp "Trips" --from C:\Plans\trip.ccp BASE --prefer Photos/Family/river.jpg UUID Family/river.jpg --catalog C:\Catalogs\photos.cci TOKEN
~~~

Use the source UUID and exact reader path from an eligible row. Repeat <code>--prefer</code> for other placements as needed. The saved batch can be undone as one action.

### Approve a saved draft

Save any pending edits first. Open the saved draft and choose **Continue open draft**. Confirm every catalog as described above, choose another unused project filename, then select **Validate for approval**. Review the placements, empty files, source dependencies, alternate paths, metadata counts and any blocked entries. **Approve as new file** repeats validation and saves a verified project with a new revision. Opening either project leaves the other file unchanged.

For the CLI, take BASE from the draft's **project-info** output. Repeat the catalog group for each source. Inspect the validation report and copy its final review value into REVIEW for the same draft, catalogs and project filename.

~~~powershell
.\out\ccurate-reader.exe review-approval C:\Plans\next.ccp BASE C:\Plans\ready.ccp --catalog C:\Catalogs\photos.cci TOKEN
.\out\ccurate-reader.exe approve-draft C:\Plans\next.ccp BASE C:\Plans\ready.ccp REVIEW --catalog C:\Catalogs\photos.cci TOKEN
~~~

Approval records the planned paths, chosen metadata and eligible source occurrences. The same rules apply as in the main workspace. A different project publication, catalog publication, confirmed catalog location or output filename invalidates the review. Offline validation cannot confirm live files, free space or destination compatibility. Check the current source roots and target with **Review copy** before starting a physical copy. A changed catalog cannot add donors to an approved placement. If the last eligible copy disappears from the current catalogs, review and approve the plan again.

## Copy or resume an approved plan

Open each linked catalog and select **Attach open catalog** in the draft panel. Reopen the approved project after attaching the full set. Expand **Copy approved plan** and choose an existing local archive folder outside the sources. Enter an unused **New bound project (.ccp)** filename outside both the sources and archive. Keep this file for future rounds. The approved input stays unchanged.

For each attached catalog, choose its current root or leave it blank for an offline source. Live roots must match their Windows volume, creation time and exact path on that volume. A drive letter may change. The review also checks that the same live directories remain selected until execution. Review the selected inputs, remaining bytes and ledger allowance with **Review copy**. **Start copy** repeats the checks and starts writing. Changes to the target, inputs or archive state require a fresh review.

Each new regular file uses temporary storage in the destination folder. The writer checks the input, reads back the staged bytes, applies the preferred original's file times and publishes without overwriting an existing name. It verifies the final path before recording completion. A missing supplier can leave files waiting while other placements complete. Reopen the new bound project, reconnect the available sources and use **Resume approved copy** with a fresh review.

For CLI use, take PROJECT_TOKEN from **project-info**, TOKEN from **info** and REVIEW from the corresponding review. Repeat the source group for each linked catalog. An offline source still needs its catalog and token. Use a dash for its root. The first pair below creates the archive and bound project. The second pair illustrates a separate resume round with the bound project's own BOUND_TOKEN and a new REVIEW.

~~~powershell
.\out\ccurate-reader.exe review-copy C:\Plans\ready.ccp PROJECT_TOKEN E:\Archive C:\Plans\bound.ccp --source C:\Catalogs\photos.cci TOKEN D:\Photos
.\out\ccurate-reader.exe execute-copy C:\Plans\ready.ccp PROJECT_TOKEN E:\Archive C:\Plans\bound.ccp REVIEW --source C:\Catalogs\photos.cci TOKEN D:\Photos
.\out\ccurate-reader.exe review-copy C:\Plans\bound.ccp BOUND_TOKEN E:\Archive - --source C:\Catalogs\photos.cci TOKEN D:\Photos
.\out\ccurate-reader.exe execute-copy C:\Plans\bound.ccp BOUND_TOKEN E:\Archive - REVIEW --source C:\Catalogs\photos.cci TOKEN D:\Photos
~~~

A nonzero exit can mean some placements are waiting. Inspect the reported **bound_project**, **completed** and **waiting** fields and the active ledger before retrying. The archive uses the shared ledger format under **.ccurate/archive.ccr**.

### Windows output limits

Choose local fixed or removable drives and use exact component spelling. Reparse points, stream names, aliases, reserved names and conflicting files block these writes. Review checks for conflicting case spellings even under folders that have yet to be created. File modification and known creation times are verified at Windows 100 ns precision. A lower-precision target may reject a copy. Reading can change access times. Directory times, permissions, ownership and extended attributes are outside this check. Windows ACLs and alternate streams are excluded. Use Linux for original POSIX names or metadata that Windows cannot reproduce.

## Preview and manual review

Select a file under **Open catalog**. The Windows desktop starts a separate reader process for each named action. A scan, refresh or manual analysis in the same Windows session blocks a competing scan or analysis. Nothing is queued. Use **Cancel** to stop the active operation. **Dismiss results** removes the current finding from the panel. These actions change no placement, source data or catalog records.

- **Preview image or text** reads one explicitly chosen local file. It requires the catalog's full SHA-512 and byte count. JPEG and PNG previews fit within 640 pixels per side. Text previews show up to 16 KiB of valid UTF-8. Each local input must be nonempty and no larger than 64 MiB. Image limits are 16,384 pixels per side and 64 million pixels.
- **Run metadata quality** checks one selected catalog entry offline. Choose recorded dates, unavailable or empty fields and filename extension compatibility. The signature rules cover JPEG, PNG, GIF, PDF, BMP and WebP. An unknown signature or unsupported container is reported separately. This check uses existing observations and never opens a recorded source root.
- To compare two JPEG or PNG images, select a local copy for one catalog item and choose **Use as reference image**. Open a different item in the same or another catalog and choose its local copy. Select **Run similarity**. Both files must match their respective catalogs. The score compares mean absolute RGB differences in 16 × 16 samples composited over white. A score of 100% can occur for different files. Only a matching SHA-512 and length establishes content identity.

Use the current publication from **info** and the escaped paths from **list**. Metadata check flags are additive. Use 1 for dates, 2 for field availability and 4 for file type. These commands start the selected check immediately.

~~~powershell
.\out\ccurate-reader.exe --publication TOKEN media-preview C:\Catalogs\photos.cci Album/red.png D:\Album\red.png
.\out\ccurate-reader.exe --publication TOKEN media-quality C:\Catalogs\photos.cci Album/red.png 7
.\out\ccurate-reader.exe --publication TOKEN media-similarity C:\Catalogs\photos.cci Album/red.png D:\Album\red.png C:\Catalogs\backup.cci OTHER_TOKEN Pictures/red.jpg E:\Pictures\red.jpg
~~~

For batch review, video or PDF samples, detailed embedded-date checks and resumable analysis, use the Linux desktop. Windows comparisons operate on the selected pair and do not save a review checkpoint.

## Browse in GTK

Select **Browse** and choose a source catalog, then **Open catalog**. The first column shows source details, content totals and exclusions. Select **Open folder** to descend into a folder, **Up** to return or **Root** to start over. Scroll through the list to load more entries. Earlier rows remain available as you scroll back. Select a name to inspect metadata, permissions and a recorded SHA-512. **Known locations** lists occurrences within this catalog. **Verify catalog** checks the database offline. It cannot verify the current contents of a disconnected source.

Choose a saved project and select **Open project**. The first column shows the approval state saved in that file, notes, totals and recorded aliases. **Virtual output** opens the plan tree, including implicit parent directories. Select a planned file for its original, destination, hash and saved metadata. **Recorded originals** shows the preferred source name and alternate paths retained at approval. **Source contributions** compares the planned bytes, recorded origin counts, represented bytes and sole-source bytes. **Decisions** lists reviews, rejections, tags and collections. **Verify project** runs structural, checksum and plan validation entirely offline.

Choose a closed portable archive index with **Open ledger**. Browse the recorded archive tree and choose a placement for its executed and current paths, supplier, timestamp, metadata and original names. **Recorded sources** shows which original sources supplied the recorded copies. **Mapping history** lists moves and removals. **Verify ledger** reads and checks the ledger alone. Use a detached export from a quiescent archive for offline inspection. Open the active ledger for restoration. Linux supports the broader metadata audit.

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

### Compare live file bytes and optional file times

Supply a separate local drive path under **Optional live check**. Choose **Check all file bytes** for the whole ledger. In a recorded folder choose **Check folder bytes** for this branch, including entries outside the current view. Select a recorded file and choose **Check this file's bytes** for one file. **Cancel** stops a pending read. **Inspect first failure** opens the recorded placement when a file fails. Check **Also check file times** to compare modification and recorded creation times for the selected scope. Changing the option or editing the root clears earlier results.

~~~powershell
.\out\ccurate-reader.exe archive-payload offline.ccr 'Pictures/100%25.jpg' E:\Archive
.\out\ccurate-reader.exe archive-payloads offline.ccr E:\Archive
.\out\ccurate-reader.exe archive-payloads offline.ccr E:\Archive --folder Pictures/Chosen --times --details
~~~

Pass the exact escaped folder name shown by **archive-list**. The reader checks files under the current mapping, including renamed outputs. An implicit folder such as **Pictures** can be checked even without its own placement. A partial name, a file in place of a folder or a folder with no recorded files fails. A successful folder check says nothing about files elsewhere in the archive.

**--times** adds a 100 ns comparison of modification and recorded creation times after verifying the file bytes. Both the single-file and batch commands accept this option. The **times** outcome identifies a file whose byte comparison succeeded but whose times could not be verified.

**--details** appends a tab-separated **file** row for each selected placement with the outcome, expected bytes and escaped output path. The reader retains one byte per ledger placement for this report, and publishes results only after rechecking the root and ledgers. **matched** confirms a full read with the recorded length and, for nonempty content, the recorded digest. **pending** lacks a completed placement. **unavailable** means the file could not be opened safely. **length** indicates a size mismatch before reading. **unreadable** means the read or digest operation failed. **different** means the data read disagrees with the record. **replaced** means the name or file could no longer be confirmed after opening. Any failure returns a nonzero exit code. The report is specific to this run and does not update a verification schedule.

The active ledger under the selected folder must match the open index exactly. The reader opens current destinations one component at a time under that folder. It rejects reparse points, alternate streams, additional hard links, short aliases, changed files and names the volume cannot represent. A successful result covers the byte count of each selected file and SHA-512 for nonempty files at read time. Other metadata, untracked files and migration completeness remain outside this check. See [Archive](../../docs/nextgen/Archive.md) for the full check scope.

### Restore recorded original names

Open the active ledger, choose the local archive root and expand **Restore original tree**. Enter a source UUID from **Recorded sources** and optionally one original path or subtree. Choose a separate existing working folder outside the archive and sources. **Preview restore** checks current archive bytes, name conflicts and space. **Restore and verify** repeats the checks before writing. A subtree keeps its original path from the source root. Alternate names get their own recorded times. When restoring from an archive, the original source can stay offline.

~~~powershell
.\out\ccurate-reader.exe archive-restore-check E:\Archive\.ccurate\archive.ccr E:\Archive UUID F:\Restored Family
.\out\ccurate-reader.exe archive-restore E:\Archive\.ccurate\archive.ccr E:\Archive UUID F:\Restored REVIEW Family
~~~

Omit the last path in both commands to restore all recorded originals for the UUID. Review lists are limited to 24 individual issues, with totals for the full selection. A conflict blocks execution. A failure during writing can leave completed files in the working folder. Review the results before repeating the operation.

### Relocate one archived file

Open the current ledger and specify the local archive root. Select a completed nonempty file and choose **Relocate this file**. Supply an unused relative name in an existing folder. Use **Review relocation** and inspect the proposed action. **Move file and update ledger** moves the verified file without replacement. If the old path is absent and the proposed path already holds the expected bytes, the review offers **Recover ledger record** instead. This records the existing location. The project keeps its original plan.

~~~powershell
.\out\ccurate-reader.exe review-relocate E:\Archive LEDGER_TOKEN Pictures/day.jpg Trips/day.jpg
.\out\ccurate-reader.exe relocate E:\Archive LEDGER_TOKEN Pictures/day.jpg Trips/day.jpg REVIEW
~~~

Use the current publication from **archive-info**. The writer saves a recovery image before modifying the archive. If interrupted, inspect the reported prior ledger and both paths before opening a fresh review.

### Reconcile the saved plan with an archive

Open the ledger, select the approved project bound to that archive and choose **Compare saved plan**. The report checks current ledger names against the project's paths and compares the complete saved approval, including all recorded origins, metadata and eligibility. It does not open source catalogs or source drives. A different archive identity, a draft or an unbound project prevents the comparison.

A matching completion record describes what was recorded. To examine live bytes, choose the local root and select **Recheck plan bytes**. This read-only check requires an exact copy of the active ledger and a stable directory listing. It verifies the primary content of each matching completed file and checks directory presence. Original sources, live permissions and other live metadata are outside this check. Use the full audit in the main workspace to verify metadata.

~~~powershell
.\out\ccurate-reader.exe archive-reconcile offline.ccr approved.ccp
.\out\ccurate-reader.exe --publication LEDGER_TOKEN archive-reconcile offline.ccr approved.ccp --project-publication PROJECT_TOKEN --live E:\Archive --all 0 100
~~~

The default view lists only issues. Choose **All placements** or add <code>--all</code> to include matching records. The desktop loads more rows as you scroll. A live check keeps one report until you leave the list or reach its end. Changing the filter explicitly repeats the check. For a single complete CLI report, use <code>--stream</code> in place of the offset and limit. A successful command means that the comparison ran. Inspect the result, issue count and evidence type before drawing conclusions about the destination.

- **recorded** counts matching completion records without live evidence. **matched** counts freshly checked file contents. **directory** counts observed directories. **complete_records** also includes completed records whose live files failed verification.
- **pending** counts paths without a completion record. **different** identifies a different saved approval at that location. **missing**, **changed** and **unreadable** distinguish a missing live entry, differing bytes or type, and evidence that could not be obtained.
- **extra_record** counts ledger entries outside the approved plan. A move can leave one pending name and one extra record. Inspect the original executed path and mapping history. **untracked** counts additional live entries outside both the plan and the ledger. Ordinary implicit parent directories and the internal control folder are excluded.

## Build

In an MSYS2 UCRT64 terminal, from the repository root, run

```sh
pacman -S --needed make diffutils mingw-w64-ucrt-x86_64-python mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-openssl mingw-w64-ucrt-x86_64-zstd mingw-w64-ucrt-x86_64-gdk-pixbuf2 mingw-w64-ucrt-x86_64-pkgconf
make -j4 reader
out/ccurate-reader.exe --help
pacman -S --needed mingw-w64-ucrt-x86_64-gtk4 mingw-w64-ucrt-x86_64-pkgconf
make -j4 all
out/ccurate-gui.exe
```

The executables use the UCRT64 runtime and shared libraries. Run them in that environment or put the runtime dependencies on the process search path. The default Windows build links GdkPixbuf into the reader for isolated image decoding. The headless reader can be built with `make READER_MEDIA=0 reader` to omit the three media commands and that dependency. The portable Linux reader fixture has these commands disabled by default. To exercise them, build with `READER_MEDIA=1`.

## Compare offline catalogs

Open a catalog and select **Add to comparison**. Repeat for the other catalogs. Under **Compare catalogs**, check the sources to include and select **Compare sources**. The browser, draft and comparison have separate selections. **Use saved plan in comparison** adds coverage from a specifically opened project. Each checked catalog must then match a source UUID and publication in that project. You can compare a subset. Its size and the saved project's source count are shown separately.

The verified union, matrix, weighted graph, pair list and distributions all use nonempty files with a full SHA-512 and matching length. Select a matrix cell, graph link, pair difference, source or path count, or exact combination to open its matching groups. Select a group for the recorded names and metadata. **All verified groups** lets you scroll through the entire checked union. A pending hash or a required scan makes coverage partial. Overlapping recorded paths are flagged. The reader cannot establish how many independent physical copies exist.

Use the publication from each catalog's **info** and the plan's **project-info** in these commands.

~~~powershell
$links = @('--catalog', 'first.cci', $firstToken, '--catalog', 'second.cci', $secondToken)
.\out\ccurate-reader.exe compare-catalogs 0 24 @links
.\out\ccurate-reader.exe compare-catalogs --plan plan.ccp $projectToken 0 24 @links
.\out\ccurate-reader.exe compare-catalogs --groups min-sources 2 0 100 @links
.\out\ccurate-reader.exe compare-catalogs --locations $sourceUUID 'Photos/beach.jpg' 0 100 @links
~~~

Offsets start at zero. The summary pages exact combinations in catalog argument order, with the first source represented by the lowest bit. Without a project the coverage baseline is empty. The **scope** row marks this as **no_plan**. **--groups** accepts **sources**, **paths**, **min-sources** or **min-paths** with a positive count. **contains**, **only** and **extra** take comma-separated UUIDs. **except** takes two UUIDs in order. **unplanned 1** restricts the result to verified content observed on one checked source outside the plan. **more** indicates whether another group page is available. The **--locations** query accepts a group's representative UUID and escaped path. Plan coverage counts saved placements only. No command in this section reads original files or checks archive bytes.

## Search original paths and distinct files

Use **Find across sources** under **Compare catalogs**. Check any set of catalogs for a standalone search. With a saved project selected, supply any linked catalogs at their saved publications. The project supplies placement coverage and review decisions even when a catalog is missing. A partial project shows the selected and expected source counts. Distinct content, multiplicities and locations apply only to checked catalogs. The **source** filter narrows the returned paths while preserving counts across all supplied catalogs.

Enter a path fragment or a [combined expression](../../docs/nextgen/Search.md). **Matching paths** includes aliases. **Distinct nonempty files** applies the path filters before choosing one matching representative, so searching for a secondary name still finds it. **Unverified files** shows recorded read problems. The latter two modes add a filter automatically. Use **Matching paths** for an expression that already contains that filter. Blank input lists all regular files in the chosen mode.

Choose **Search catalogs** or press Enter. Scrolling keeps the applied expression while you edit the next search. Select a verified nonempty match for all recorded locations and choose **Back to search** to reopen the same search. Unverified entries never receive an inferred hash or copy count. Empty files keep separate path identities.

~~~powershell
.\out\ccurate-reader.exe search-catalogs 'Summer trip/' 0 100 @links
.\out\ccurate-reader.exe search-catalogs '? distinct:yes format:jpeg,png size:1MiB..' 0 100 @links
.\out\ccurate-reader.exe search-catalogs '? status:unverified' 0 100 @links
.\out\ccurate-reader.exe search-catalogs --plan plan.ccp $projectToken '? sources:2.. plan:out' 0 100 @links
~~~

**match** rows include source UUID, escaped path, recorded length, verified nonempty SHA-512 when known, path and source counts, plan state, destination, entry kind, verification status, read issue, format hint, modification time in nanoseconds, attribute issue and embedded-header issue. **results** reports total matches, requested offset, returned rows, unverified matches and empty-file matches. **more** indicates whether another page exists. Each query runs offline and leaves the catalogs, plan and archive unchanged.

## Measure offline Disk Usage

Add catalogs to **Compare catalogs**, check the ones to measure and select **Disk Usage**. Each selected source has one root in the combined view. Open a source or folder to zoom in. Use **Rings**, **Treemap**, or the sortable tree. Adjust **Levels** to inspect up to five levels and **Size by files** to change the area measure. Scroll through wide folders while the chart and totals stay anchored to the entire selection. Select a verified nonempty file to see matching locations across the checked catalogs. **Back to Disk Usage** restores the branch.

A checked project adds coverage from its saved plan. **Saved plan usage** measures the virtual output alone, even without any attached catalog files. Selecting a file here shows the origins recorded in that project. The display measures logical lengths. Repeated paths contribute to logical bytes, each verified nonempty group contributes once to distinct bytes per scope, and unresolved bytes are reported separately. A verified group can appear in several children and still count once in their parent.

~~~powershell
.\out\ccurate-reader.exe disk-usage 3 bytes - - . @links
.\out\ccurate-reader.exe disk-usage --plan plan.ccp $projectToken 3 name - $sourceUUID Photos @links
.\out\ccurate-reader.exe disk-usage --plan plan.ccp $projectToken 3 files - plan .
~~~

Supply depth, order, cursor, source and folder in that order. Choose **bytes**, **files**, **name**, **distinct**, **repeats** or **unverified**. Prefix the order with **reverse-** to invert it. A dash in the cursor position starts at the beginning. Pass the last field of **balance** to fetch the next block if nonempty, keeping all other arguments and publications fixed. A dash in the source position combines the selected catalogs. Use an explicit source UUID for a folder, or **plan** for the saved output without catalog arguments. A dot selects the root.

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

Offline queries never treat a stored root, name or symlink as a local filesystem instruction. During offline queries the Windows adapter opens explicit inputs read-only, rejects final reparse points and alternate streams, and denies simultaneous writers during a read. Errors and failed verification commands return a nonzero exit status. Check it before relying on streamed output. A completed reconciliation report lists its discrepancies under **issues**.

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

The GTK test compares two Linux catalogs against their saved project, opens matching groups and locations, checks metadata, scrolls across large result sets and rejects an unexpected publication. A second fixture checks offline projects, placement details, source totals and decisions. The Windows job also creates fresh catalogs and tests exclusion previews, Unicode names, busy files, indexed hashes, empty files, no-replace publication and temporary-file cleanup.
