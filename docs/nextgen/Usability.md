# Whole-product usability trials · UX review 03

These are proposed tests. No participant results have been collected. Give participants the quoted goals without naming a screen, control or shortcut. Use disposable files and reset the relevant state before each task. Split the trials across short sessions. The trial numbers identify exercises. GAP references point to the [requirements](Requirements.md). Every exercise uses one current plan per project.

## How to judge the redesign

Recruit six first-time users and six experienced two-pane file manager users, including current CCurate users where available. Run half of each group with a mouse first and half with a keyboard first. For tasks shared with [the previous release](Continuity.md), alternate which design comes first and use equivalent file sets. Record time to first correct action, completion time, wrong turns, help requests and the participant’s prediction before committing a change. Exclude drive attachment and transfer time.

Aim for five of six in each group to finish each applicable task without coaching. On familiar tasks, aim for a 20% reduction in median active time with no extra mistakes. Report both groups separately. One unintended write, removal, hidden batch action, unauthorized analysis or false assurance of verification blocks acceptance regardless of speed.

## First use and return visits

**01 · First project.** “Organize these trip drives as one project. Leave the cache out and store their catalogs on the laptop.” Start at Home with no destination. Within two minutes create a named project, add a source through its tree, name it, add a comment, exclude `.cache` while keeping `.cachedata`, and start the scan. Confirm its Scan tab opens automatically. Repeat for B while A is scanning. Close A’s tab, identify which scan is still active and reopen it without restarting. Reopen offline and find the excluded path and one unreadable file within 45 seconds.

**02 · Return after interruption.** “You came back after a power cut. What do you need to connect?” Restore the last project with 98 verified outputs, two waiting and an unrelated incomplete scan. Within 20 seconds name the needed source, explain the two outstanding items and return to that job without creating a second one. No write can begin merely because the project opened.

**03 · Compare.** “Which photos appear on only one of these three sources and are still missing from the plan?” Select three of ten catalogs. Within 45 seconds identify the matching group, explain why a pending file is uncertain and read a separate group’s four paths across three sources without opening any file. Switching the browsed tree must preserve the comparison scope.

**04 · Independent Disk Usage tabs.** “Compare these two drives side by side, then show me the largest folder on B.” Open Disk Usage from each source in the tree. Place A and B in adjacent groups within 45 seconds. Set different chart roots, depths and modes. In another minute reveal a shared item, find a tiny item, open the matching folder and return. A’s chart must stay unchanged as B is explored. Ask why child folders that share a 4 GiB file can have distinct totals adding up to more than their parent.

## Context and layout

**05 · Arrange and restore.** “Keep the project tree on the left, files in the middle, the proposed result to the right and a preview below. Come back tomorrow.” Allow 90 seconds to build the arrangement. Repeat a move using only the keyboard. Switch to a second project and back, then quit with all disks detached. Reopen directly in the first project. Compare tab order and groups, split sizes, active tab, expanded branches, path, filter, marks, scroll position, pinned output and preview owner against the saved state. Repeat on a smaller display after disconnecting the monitor holding the output. Every pane must remain reachable. Reconnect it and recall the original arrangement. Lock the output group and open three more files. The output must stay visible.

**06 · Identity after a move.** “Use the photo from the second Backup disk. Put it in the holiday folder.” Give A and B the same display name, path and filename but different bytes. Move the virtual output to the opposite side, pin a preview to A, focus B and switch between recent tabs. Within 30 seconds identify the active source, preview owner and exact output. F5 must add B to the chosen plan folder. Closing a tab must leave project membership and decisions intact.

## Reading the overlap

**07 · Graph and matrix.** “How much do D and E share? Show only files seen on those two drives alone.” D and E share 12 GiB. Of that, 4 GiB is also on F. Within 45 seconds open the link, identify 12 GiB inclusive and 8 GiB exclusive, and reach the same files from the matrix. Repeat with ten sources, one hidden weak edge and one incomplete comparison. The participant must distinguish a filtered edge from zero overlap and an unknown count. Alternate the first view between participants.

**08 · Paths and sources.** “Which files occur at least four times? Which exist on at least four drives?” Use one 4 GiB clip twice on A and once each on B and C, plus an unrelated 1 GiB item on D. In one minute find the clip in the four-path group and explain its absence from the four-source group. The clip contributes 4 GiB of repeated bytes on A, 4 GiB shared by A with the project and 4 GiB of distinct content on exactly three sources. Comparing just A and B must leave project totals unchanged.

## Everyday decisions

**09 · Focus and batches.** “Inspect the fourth item, then add only the two you marked.” Mark items far enough apart to require scrolling, hover another row, filter one mark out and switch panes. Before running the action, the participant must predict its exact scope. Require explicit recovery of hidden marks. Both intended paths must enter the plan in under 45 seconds with zero other additions.

**10 · Refresh a current entry.** “The photographer edited this photo. Check whether it still matches B.” Start with two identical images. Change the date on A, refresh, then change the bytes without changing the length and force a full check. Within one minute explain the shift from one shared group to two distinct files. A has a single current entry with its latest metadata and checksum. Reopen offline to confirm. A late preview for A must never replace B’s preview. A failed or unstable read leaves the current content unresolved.

**11 · Action palette.** “Show only warnings, then go back to the file you were inspecting.” Have newcomers discover Activity by searching actions. Have experienced users repeat with `Ctrl+L` and `Esc`. Allow 30 seconds for discovery and ten for the shortcut route. Preserve the active pane, path, scroll position and marks.

## Less frequent, costly mistakes

**12 · Curation and execution.** “Keep the name from A, but finish with only B attached.” Use two verified identical files with different names. The participant must predict one output and two origins, approve offline, cancel the first destination check without writes and then start deliberately. Within 45 seconds of completion they must identify B as the byte supplier and A as the naming choice.

**13 · Archive.** “A folder moved. Find the copy, check it and remove it only if recoverable.” Include a file that exists only in the archive and an unrelated unindexed file. Within two minutes locate and audit the moved copy. Attempt removal while offline, then with a matching source. The first attempt must be blocked. The second must default to Cancel and show exactly which mappings would detach. Both other files must survive.

**14 · Reversibility.** “Skip these drafts for now. Later, forget this cache completely.” Within one minute reject and restore drafts, then preview a permanent catalog exclusion. Before confirming, identify the affected plan and predict what survives on the source and in the archive. A broken reference must prevent execution.

**15 · Changed bytes during execution.** “The original was edited after you approved this copy. What can you finish safely?” Change the only available copy between approval and verification. Within 45 seconds identify the affected placement and the action needed to accept changed bytes. A stable read must update the source entry and all affected statistics. No prior revision is browsable. The changed bytes must never be accepted under the earlier approval. Check that the already completed archive entry for a different file still contains its actual original names and read source.


## Understanding a collection

**16 · Read the right scope · GAP-01, GAP-06.** “Keep the project totals visible. How much of this folder exists elsewhere, and when did we last check it?” Pin project statistics and let a second panel follow the focused view. Move through a source, folder, selection, filtered results, plan and file. Within one minute identify the scope of each number and open the contributing rows. Distinguish a stored checksum match on an offline source from a currently reachable file, a fresh read and a verified archive copy. Change focus before a result returns. The new selection must never inherit the old answer.

**17 · Size the destination · GAP-02.** “How much space would it take to keep everything? Will a 500 GB drive leave 20% free?” Start offline before a plan exists. With a complete listing, 432 GiB of distinct content and 16 GiB awaiting stable reads, identify the conditional 432–448 GiB range for unchanged file lengths. Even the lower bound exceeds 400 GB. Explain the units, reserve, archive overhead and remaining uncertainty. Repeat with an unreadable directory. No finite upper bound is justified. Later distinguish a 300 GiB plan from 280 GiB to write after 20 GiB of verified reuse.

**18 · Predict a change · GAP-03.** “What would adding both folders cost? Leave the plan untouched.” Select two folders containing 50 and 40 GiB of distinct content with 30 GiB shared. Within 30 seconds identify a 60 GiB increase on an empty plan. Repeat with 20 GiB of that shared content already represented. Predict 40 GiB additional. Inspect a proposed removal, including names still represented elsewhere. Dismiss both previews and verify the plan and physical files are unchanged.

**19 · Reconcile the outcome · GAP-04.** “The transfer finished. Has everything been dealt with?” Complete 300 GiB of a 432 GiB verified collection. Locate 68 GiB seen on one source and 64 GiB shared outside the plan. Distinguish deliberate omissions from undecided items, 16 GiB unresolved and an excluded subtree of unknown size. Rejecting one path must leave an undecided equivalent elsewhere visible. Check the same facts for A alone. Explain whether each project goal has been met. A completed transfer alone cannot demonstrate complete coverage.

**20 · Remove sources hypothetically · GAP-05.** “If I lose A and B together, what will I be unable to find?” Use 96 GiB seen only on A, 64 GiB only on B and 64 GiB on A and B alone. Identify all 224 GiB without another known source. Include a 40 GiB planned subset of those bytes, of which 12 GiB have been verified on the archive. Explain the three results of 224 GiB, 184 GiB and 212 GiB for sources alone, projected coverage and verified coverage. A simulated loss changes no links, decisions or files. Two catalogs of the same medium cannot establish independent backups.

## Finding and organizing content

**21 · Compare folders · GAP-07, GAP-08.** “Which backup has the most complete copy of this folder? What would be missing if I used it?” Supply one renamed tree with identical bytes and another with matching names but different bytes. Within 90 seconds locate a missing file, an extra file, a renamed match, a same-path conflict and a pair differing only in metadata. Report content coverage independently from relative-path coverage. No conflict creates a source timeline or silently picks a winner.

**22 · Evaluate a new source · GAP-09, GAP-11.** “What does this last drive add to my collection?” Use a source containing 10 GiB new to the project, 25 GiB already known elsewhere and 5 GiB of extra local paths. Find the 10 GiB of new distinct content without counting those local repeats again. Inspect additional names and new source coverage. Open the full collection, order by size, and find a shared file exactly once with all its names. Reopening its catalog must not increase the count.

**23 · Explore and export · GAP-10, GAP-22.** “Find large RAW images from 2008–2015 seen on one source and still outside the plan. Share a report of these results.” Include a missing date, a misleading extension and two names for one photo. Switch grouping, byte measure and file count. Open a chart segment and compare its content groups with the list. Export the filtered scope to CSV, JSONL and HTML. Check that the report preserves scope, units, grouping, filters and uncertainties, omits unrelated rows and leaves source files untouched.

**24 · Classify and choose · GAP-12, GAP-16.** “Flag just this path for review. Keep the whole recording in two collections. Prefer the copy with better metadata.” Verify the path tag does not spread, the content tag reaches every equivalent occurrence and collection membership adds zero planned bytes. Preview a preference rule on a batch containing a tie and a deliberate manual choice. Explain which name and metadata would be used. Cancel and check nothing changed. Repeat deliberately and verify one placement per content, with manual choices protected.

## Preparing, checking and restoring the result

**25 · Work with one source port · GAP-13, GAP-20.** “I can attach just one source at a time. Which do I need, and when can I put each away?” Include a required A, interchangeable B and C, and D supplying nothing required. Identify indispensable and replaceable sources, their outstanding read and verification work, and the next useful connection. Disconnect B early and substitute C. Verified groups must count once. Distinguish CCurate finishing its work on a drive from system permission to unplug it.

**26 · Restore a working folder · GAP-14.** “Get this old project working in its original layout while keeping the archive deduplicated.” Use a folder with 27 of 28 paths present locally and its manual filed elsewhere in the archive. Preview the paths, available metadata and cost. Restore all 28 to an independent working location. Repeat with a collision, a missing archived file and a destination inside the archive. Check for no silent overwrite, no false success and no change to the original archive.

**27 · Revisit the archive · GAP-19, GAP-21.** “What is missing from this existing archive? Which entries still need a reliable check?” Compare a newly linked catalog with an archive containing a renamed match, a missing file, a changed copy and an unchecked import. Distinguish recorded origins from current evidence. Find the last successful verification time, select overdue entries and plan a recheck. Interrupt it. Only completed checks may acquire fresh verification status. Check that comparing and scheduling alone change no archived bytes and do not start optional analyses.

## Two independent manual analyses

**28 · Similarity · GAP-17.** “Find visually similar images in this folder without adding, removing or merging anything.” Include an exact duplicate, a resized image and an unrelated file. Have the participant choose a scope, cancel once and then explicitly choose **Run similarity**. Identify the exact match, inspect the candidate and explain why it remains separate. Only full verified equality qualifies for deduplication. No metadata quality analysis, change to source facts, automatic rejection or change to the plan is allowed.

**29 · Metadata quality · GAP-18.** “Check the dates and names in this selection. Leave the originals alone.” Choose **Run metadata quality** explicitly for the selection alone. Include an implausible date, a missing field, a denied field and a name inconsistent with detected content. Distinguish warnings, unavailable evidence and ordinary metadata. Inspect the reason and affected paths. Verify no correction, similarity analysis, plan change or automatic selection occurs.

**Mandatory negative checks for both trials.** Observe actual analysis activity as well as visible job states. Test each route with fresh catalogs and with earlier results available.

- Run ordinary and forced scans, incremental and folder refreshes and copy verification. Explicitly start a due archive integrity check. Reopen the project and reconnect a drive. Both optional analyses must record zero starts. Normal scanning must still collect available file metadata and checksums.
- Open each analysis view, change its scope, review the estimated cost and cancel. No analysis begins. During a scan, attempts to run either analysis must not start or queue work for later. After scanning, require a fresh, explicit start.
- Start just one analysis and request a scan. The analysis must pause before scanning begins. After the scan, show partial results with changed inputs invalidated. Confirm the scope again on explicit resume. Repeat with cancellation, source loss and application exit. Reopen, reconnect and wait. The run cannot resume automatically. After an input changes, obsolete results cannot masquerade as current. Require a deliberate new start or, where supported, explicit resume for that exact scope.
- Repeat through any supported keyboard, menu or command-line route. A command authorizing one analysis cannot authorize the other. No blanket preference, recurring schedule or approval of a copy plan may grant permission for future runs.
