# Whole-product usability trials

These are proposed tests. No participant results have been collected. Give participants the quoted goals without naming a screen, control or shortcut. Use disposable files and reset the relevant state before each task.

## How to judge the redesign

Recruit six first-time users and six experienced two-pane file manager users, including current CCurate users where available. Run half of each group with a mouse first and half with a keyboard first. For tasks shared with [the previous release](Continuity.md), alternate which design comes first and use equivalent file sets. Record time to first correct action, completion time, wrong turns, help requests and the participant’s prediction before committing a change. Exclude drive attachment and transfer time.

Aim for five of six in each group to finish each applicable task without coaching. On familiar tasks, aim for a 20% reduction in median active time with no extra mistakes. Report both groups separately. One unintended write, removal, hidden batch action or false assurance of verification blocks acceptance regardless of speed.

## First use and return visits

**01 · Home and Sources.** “Catalog this trip drive for later. Leave the cache out and store the catalog on the laptop.” Start with no destination. Within two minutes a newcomer must name the source, add a comment, exclude `.cache` while keeping `.cachedata`, and start the scan. After reopening offline, they must find the excluded path and the one unreadable file within 45 seconds.

**02 · Home and Jobs.** “You came back after a power cut. What do you need to connect?” Seed a paused job with 98 verified outputs, two waiting and an unrelated incomplete scan. Within 20 seconds the participant must name the needed source, explain the two outstanding items and return to that job without creating a second one.

**03 · Compare.** “Which photos appear on only one of these three sources and are still missing from the plan?” Select three of ten catalogs. Within 45 seconds identify the matching group, explain why a pending file is uncertain and read a separate group’s four paths across three sources without opening any file. Switching the browsed tree must preserve the comparison scope.

**04 · Disk Usage.** “Find the largest folder and explain why its children appear to contain more distinct data than their parent.” Use two folders sharing a 4 GiB file and a third with many tiny files. Within a minute reveal the shared content, find a tiny file, jump to Curation and return to the same chart depth and folder.

## Everyday decisions

**05 · Focus and batches.** “Inspect the fourth item, then add only the two you marked.” Mark items on separate pages, hover another row, filter one mark out and switch panes. Before running the action, the participant must predict its exact scope. Require explicit recovery of hidden marks. Both intended paths must enter the plan in under 45 seconds with zero other additions.

**06 · Preview, Details and History.** “Find out whether the image changed or just its date.” Supply two different images with the same name, one slow preview and four metadata revisions. Within one minute identify the active source, compare timestamps and distinguish one current occurrence from four older records. A late preview must never replace the focused image. Repeat offline using saved evidence.

**07 · Action palette.** “Show only warnings, then go back to the file you were inspecting.” Have newcomers discover Activity by searching actions. Have experienced users repeat with `Ctrl+L` and `Esc`. Allow 30 seconds for discovery and ten for the shortcut route. Preserve the active pane, path, scroll position and marks.

## Less frequent, costly mistakes

**08 · Curation and execution.** “Keep the name from A, but finish with only B attached.” Use two verified identical files with different names. The participant must predict one output and two origins, approve offline, cancel the first destination check without writes and then start deliberately. Within 45 seconds of completion they must identify B as the byte supplier and A as the naming choice.

**09 · Archive.** “A folder moved. Find the copy, check it and remove it only if recoverable.” Include an archive-only version and an unrelated unindexed file. Within two minutes locate and audit the moved copy. Attempt removal while offline, then with a matching source. The first attempt must be blocked. The second must default to Cancel and show exactly which mappings would detach. Both other files must survive.

**10 · Reversibility.** “Skip these drafts for now. Later, forget this cache completely.” Within one minute reject and restore drafts, then preview a permanent catalog exclusion. Before confirming, identify the affected plan and predict what survives on the source and in the archive. A broken reference must prevent execution.
