# CCurate nextgen · UX and UI proposal

**Review 01 · 30 December 2026 · Awaiting UX approval**

[Open the 28-screen walkthrough](CCurate-Nextgen-UX.pdf) · [Requirements](Requirements.md) · [Action map](Actions.md) · [Research](Research.md) · [Usability trials](Usability.md)

**Start with the decision in front of you.** Open a list of files that still need attention, see where else each exists, decide which name to keep and return to the next file. Keep the physical drives unplugged until their bytes are needed. A separate archive view tells you what was actually written.

![Review mode with a document, its three original paths, and its proposed output](images/review-dark.png)

**Review** gives the preview room. The output folder stays pinned. Full paths and versions are available in the inspector. In this example, one press of F5 adds 2.1 MiB to the plan and links three names. If a placement needs a decision, the action pauses there.

![The same selection in the light appearance](images/review-light.png)

The two appearances use identical controls. The walkthrough alternates examples to expose readability problems. The application keeps the user's chosen appearance across workspaces. All names, measurements and job states in the illustrations are examples. The PDF has links for navigation. It cannot change files.

## Where to start the review

| Goal | PDF pages | What to check |
|---|---|---|
| Resume a project or start from nothing | 01–02 | Is the most useful next action visible without choosing a target? |
| Make a hundred decisions in succession | 03–06, 28 | Can you spot other copies, see the preview and stay in the same folder? |
| Compare ten offline collections | 07–11 | Can you find both single-source gaps and overlap without opening a row? |
| Add, refresh, disconnect or exclude | 12–15 | Is the difference between disconnected, incomplete and missing obvious? |
| Compose and approve the physical result | 16–19 | Can you predict the names, missing project paths and space needed before any write? |
| Finish work across interruptions | 20–21 | Is the next required source clear? Can an unrelated scan wait? |
| Check an archive years later | 22–25 | Can you trace every original name, audit a moved file and recover safely? |
| Find a command or adjust the workspace | 26–28 | Can you discover an action without memorizing its shortcut? |

## Home makes the next action explicit

![A saved project showing single-source omissions, shared omissions, planned data and unresolved reads](images/home.png)

With no previous work, offer **Scan a source**, **Open catalogs**, **Open a plan** and **Open an archive**. Earlier sessions have a separate read-only review. After the first visit, open the last workspace if preferred. Reopen missing catalogs by locating their files without requiring access to the drives.

Home prioritizes recovery that needs a decision, followed by a waiting job, unresolved items in the current plan and the user's last active task. A waiting job names the required source and reports what it unlocks. A paused job never starts writing on launch. Other work remains available. The list of single-source gaps stays one click away.

## A stable frame across the application

| Place | User question | Primary route |
|---|---|---|
| Home | Where did I stop? | Resume the exact file, job or recovery decision. |
| Sources | What have I scanned, and how reliable is it? | Add a mounted root, change exclusions, browse, refresh or reconnect. |
| Compare | What exists in one place, and what is shared? | Pick sources, select a number and open the contributing files. |
| Disk Usage | Where are the bytes? | Drill into a ring, rectangle or tree and reveal its files. |
| Curation | What do I want on the result? | Review decisions, arrange the tree, validate and approve. |
| Jobs | What is happening or blocked? | Inspect progress, provide a drive, pause, retry or resume. |
| Archive | What physically exists and how did it get here? | Browse original or final paths, verify, repair or explicitly manage real files. |

**Find** searches data. **Actions** searches commands. One editable breadcrumb belongs to each pane. A short footer describes the current shortcuts and scope. No technical counters compete with the current task. The details remain accessible through Balance, Sources, Jobs and Activity. Keep a visible indicator for unfinished work when another workspace has focus.

### Review and Arrange are two views of the same selection

![Arrange mode with the planned result on the left and a searchable source on the right](images/curation.png)

- **Review** gives each row a decision. Add once, reject this path, mark reviewed or leave undecided. Advance after a decision is optional. Undo returns to the affected item. A changed filter never makes a hidden batch eligible by accident.
- **Arrange** preserves CCurate's right-to-left workflow. Change the tree on the left and browse sources or search results on the right. F5 adds to the plan, F6 moves or renames within it, F7 makes a folder, and Ctrl+F5 previews the complete historical tree. Returning from a chart does not change the pinned output.
- **Inspect** with hover or keyboard focus. A transient list never steals selection. Pin it to compare long paths. Show actual preview content for a connected source, with the source name and path. For an offline file show saved facts and a reconnect action. Offer an available verified equivalent separately, with its own label.
- **Search** all selected catalogs with Ctrl+K, filter the current directory with /, or edit its path with Ctrl+G. A saved search remembers its boundaries. A single content result can match several names. Show which one matched and keep the path count intact.
- **Act on the intended set.** Focus is one row. Marks define a batch. Reviewed, rejected, planned and verified are separate facts. When marks become hidden, present the visible and hidden counts, default to the visible set and require explicit inclusion of hidden marks. Invert page and select all matching results are separate actions.

### Compare opens with two questions side by side

![Ten disconnected sources, ranked single-source gaps and all 45 pairwise comparisons](images/compare.png)

Keep the unplanned single-source ranking and the pairwise matrix together. The ranking sorts independently. The grid retains stable positions and pinned headers. Its diagonal gives distinct bytes per source. Open a row or cell with Enter or a click. Change the unit to content groups. On a smaller display keep both summaries visible and expand the active one.

The comparison set, the browsed source and the set of registered catalogs are independent. “Only here” always means within the selected sources and available verified evidence. A smaller comparison cannot erase origins. Missing coverage remains visible. A catalog, a copy of that catalog and multiple paths on one catalog never imply three independent backups.

**Example from page 07.** A and B have 144 GiB in common. Of those, 80 GiB also appear on C. Selecting **A + B only** returns 64 GiB. The same intersection covers 52.9% of A and 56.3% of B. Exact combinations count each content once. The ten-source example on page 08 is a separate dataset.

Disk Usage applies the same scope to its folder tree, Rings and Treemap. Drilling into a tiny segment reveals every member. Chart area represents logical bytes. Use Balance to split 800 GiB into 432 GiB of distinct verified content, 352 GiB of repeated bytes and 16 GiB awaiting a stable read. The decision view partitions the 432 GiB into 300 planned, 68 outstanding on one source and 64 outstanding on several sources.

## One output with all its names

![Archive detail distinguishing the selected original, the verified donor and four historical names](images/history.png)

A 4 GiB video is known under four paths. The user chooses A's original and names the output `Photos/Coast.mov`. B supplies the bytes after verification. The plan keeps A's selected metadata. The archive preserves all four names and identifies B as the actual read source.

| Source | Original path | Role |
|---|---|---|
| A · Field drive | `Camera/2016/coast.mov` | Selected original |
| A · Field drive | `Travel/sea.mov` | Additional original |
| B · Studio SSD | `Video/holiday.mov` | Verified read source |
| C · Home NAS | `Imports/clip-71.mov` | Additional original |

Adding any of them again costs **0 B**. Reveal or relocate the one planned file. A different file competing for the same name requires a placement decision. If a project's relative path would be absent, show its exact name and the proposed placement before accepting the folder.

### The boundary between planning and writing

| Action | User-visible result | Physical impact |
|---|---|---|
| Reject path | Keep the catalog entry but leave it out of eligible work. Restore with Shift+F8. | Originals unchanged |
| Exclude from catalog | Preview affected plans. Purge inventory and derived data after confirmation. Keep the rule. | Only the catalog changes |
| Remove from plan | Remove the proposed placement. Show affected coverage and offer undo. | Only the plan changes |
| Validate, then approve | Review and fix a specific revision offline. | No destination required |
| Compile | Choose and inspect a target, existing matches, collisions and free space. | Read-only checks |
| Start copy | Begin the approved job, record origins and independently verify the written files. | First destination writes for this job |
| Manage files in Archive | Audit, explicitly move, or remove one eligible verified archive file with confirmation. | Real actions are named and guarded |

If A is unavailable, the job can use any eligible exact match after a full SHA-512 comparison. If none is available, show one request per source with pending files and bytes. Loss of the destination stops writes. Resume verifies the target again. The example job reuses 20 GiB, writes 224 GiB from B and C, and pauses for A's remaining 56 GiB.

## Visual and interaction rules

1. **One obvious next action.** A short title names the task. The strongest button performs the primary action. Put the object, expected consequence and any blocking reason beside the control. Reserve the confirmation default for Cancel on permanent removal.
2. **Readable density.** Use a proportional typeface for explanations and fixed-width text for paths, file values and byte counts. Align numbers by magnitude. Preserve exact spellings in the inspector. A red selection edge and background indicate focus. A checkbox means marked. A written state conveys meaning independently of color.
3. **Stable geometry.** Keep tab, path, action and inspector positions predictable. In narrow windows move secondary fields into the inspector, use a second line for counts and stack panes as needed. Keep the active folder and output destination visible. Restore independent columns, zoom and pane splits. Never truncate a name irreversibly.
4. **Recoverable mistakes.** Inline rename, path, filter and numeric fields retain the entered value on error. Keep reversible edits undoable. Distinguish an empty directory from an empty filter, incomplete scan or unavailable source. Persistent problems always lead to an affected item and an action.
5. **Equivalent input paths.** Keyboard and mouse expose the same choices. Esc closes the frontmost layer. Ctrl+A remains Audit in Archive. A text field uses normal text editing. A slow preview can never replace an item selected later. F1 explains the active context, F2 finds an action and F9 accepts familiar text commands.

## Decisions for this review

The single-copy rule, complete known provenance, verified fallback and equal prominence of both analysis questions follow the owner's answers. This proposal keeps empty files as individual name-bearing entries, uses an application-assigned source UUID and defines the checked destination as the selected archive root. Choose the root of a fully readable disk for disk-wide coverage. No exception for a less capable platform is assumed.

**Review boundary.** This is a whole-product UX proposal. Approving it opens a separate architecture review. Implementation remains gated on both approvals and a subsequent summary. The existing program on this branch is unchanged.

| Supporting document | Purpose |
|---|---|
| [Formal product requirements](Requirements.md) | Required behavior and observable acceptance evidence |
| [Action and shortcut map](Actions.md) | All 89 existing menu entries and 14 interaction groups |
| [Continuity checklist](Continuity.md) | Existing behavior and explicit replacements |
| [Scale and measurement](Scale.md) | 17 million files per source, 170 million in a selection, proposed targets |
| [UX research](Research.md) | Primary sources, documented precedents and specific design lessons |
| [Usability trials](Usability.md) | Ten proposed tasks with measurable completion and error criteria |
