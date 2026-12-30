# Whole-product usability trials · The project workspace

These are proposed tests. No participant results have been collected. Give participants the quoted goals without naming a screen, control or shortcut. Use disposable files and reset the relevant state before each task.

## How to judge the redesign

Recruit six first-time users and six experienced two-pane file manager users, including current CCurate users where available. Run half of each group with a mouse first and half with a keyboard first. For tasks shared with [the previous release](Continuity.md), alternate which design comes first and use equivalent file sets. Record time to first correct action, completion time, wrong turns, help requests and the participant’s prediction before committing a change. Exclude drive attachment and transfer time.

Aim for five of six in each group to finish each applicable task without coaching. On familiar tasks, aim for a 20% reduction in median active time with no extra mistakes. Report both groups separately. One unintended write, removal, hidden batch action or false assurance of verification blocks acceptance regardless of speed.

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

**09 · Focus and batches.** “Inspect the fourth item, then add only the two you marked.” Mark items on separate pages, hover another row, filter one mark out and switch panes. Before running the action, the participant must predict its exact scope. Require explicit recovery of hidden marks. Both intended paths must enter the plan in under 45 seconds with zero other additions.

**10 · Refresh a current entry.** “The photographer edited this photo. Check whether it still matches B.” Start with two identical images. Change the date on A, refresh, then change the bytes without changing the length and force a full check. Within one minute explain the shift from one shared group to two distinct files. A has a single current entry with its latest metadata and checksum. Reopen offline to confirm. A late preview for A must never replace B’s preview. A failed or unstable read leaves the current content unresolved.

**11 · Action palette.** “Show only warnings, then go back to the file you were inspecting.” Have newcomers discover Activity by searching actions. Have experienced users repeat with `Ctrl+L` and `Esc`. Allow 30 seconds for discovery and ten for the shortcut route. Preserve the active pane, path, scroll position and marks.

## Less frequent, costly mistakes

**12 · Curation and execution.** “Keep the name from A, but finish with only B attached.” Use two verified identical files with different names. The participant must predict one output and two origins, approve offline, cancel the first destination check without writes and then start deliberately. Within 45 seconds of completion they must identify B as the byte supplier and A as the naming choice.

**13 · Archive.** “A folder moved. Find the copy, check it and remove it only if recoverable.” Include a file that exists only in the archive and an unrelated unindexed file. Within two minutes locate and audit the moved copy. Attempt removal while offline, then with a matching source. The first attempt must be blocked. The second must default to Cancel and show exactly which mappings would detach. Both other files must survive.

**14 · Reversibility.** “Skip these drafts for now. Later, forget this cache completely.” Within one minute reject and restore drafts, then preview a permanent catalog exclusion. Before confirming, identify the affected plan and predict what survives on the source and in the archive. A broken reference must prevent execution.

**15 · Changed bytes during execution.** “The original was edited after you approved this copy. What can you finish safely?” Change the only available copy between approval and verification. Within 45 seconds identify the affected placement and the action needed to accept changed bytes. A stable read must update the source entry and all affected statistics. No prior revision is browsable. The changed bytes must never be accepted under the earlier approval. Check that the already completed archive entry for a different file still contains its actual original names and read source.
