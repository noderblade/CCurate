# Working with groups

Each project starts with three groups. Sources normally open in the main group, Virtual output on the side, and Preview and the activity shortcut below. Empty groups collapse so the other views can use their space.

## Arrange views around your work

Choose a docked tab and open **Layout**. In the **Group** section choose **Left**, **Right**, **Above** or **Below** to open an independent view of the same location. You can split any docked group again, including one you just created. The workspace supports up to 64 groups including the three built-in groups. Closing the last tab in a nested group frees its slot for reuse.

For example, split a source folder to the right, navigate to a different directory in that view, then split it below and drag a Disk Usage tab onto the lower tab strip. The original source stays in view. Splitting copies the current location, filters, ordering and selection where applicable. Batch checkmarks and unfinished forms stay in the original tab. Moving a tab keeps its live contents.

| Action | Keyboard |
| --- | --- |
| Split the current view at a chosen edge | `Ctrl+Alt+Arrow` |
| Focus the next or previous occupied group | `Ctrl+Alt+Page Down` or `Ctrl+Alt+Page Up` |
| Move the current tab to the next group | `Ctrl+M` |
| Maximize a docked group or restore its neighbors | `Ctrl+Alt+Space` |
| Merge a nested group's tabs into its parent group | `Ctrl+Alt+Enter` |
| Float or dock a non-main group | `Ctrl+Shift+M` |
| Close a tab | `Ctrl+W` |

Drag dividers to resize panes. Drag a tab to another group's tab strip to move it. **Split active view** remains a shortcut to put a second view in the side or main group. **Output left** and **Output right** swap the two top-level branches with their nested views. Close a floating window to dock it. Dock a floating group before splitting it.

Save with `Ctrl+S`. Reopening a project restores its split directions, divider positions, occupied tabs, active group, maximized view, locks and floating groups. **Layout → Save as** also stores these arrangements as named layouts within the project.

## Keep an output or chart visible

1. Place the tab in the group you want to reserve. Drag the tab, use its arrow, or press `Ctrl+M` to move it to the next group.
2. Open **Layout** and select **Lock side**, **Lock lower** or **Lock main**. For a nested group, select **Lock** in the **Group** section. You can also press `Ctrl+Alt+G` in the active group.
3. The **Locked** button on the tab strip identifies the reserved group. Select it to unlock. The Layout menu also works for an empty group.
4. Save the workspace with `Ctrl+S`. Locks survive a restart and are included when saving a named layout.

A new tab uses an unlocked group. For example, locking the side group keeps a new automatic placement from covering the output there. Opening an existing tab still focuses it. A following Preview will skip a hidden Preview in a locked group so the visible tab can stay on screen. If you want a visible preview to stay on one file, use its own pin.

Explicit moves, drag and drop, **Split active view**, **Output left**, **Output right** and layout restoration can place tabs in locked groups. One group must remain unlocked. Unlock another group first if you need to change which one accepts new tabs.

## Recover a layout

**Layout → Undo layout change** or `Ctrl+Alt+Z` restores the previous arrangement once. It covers moving or closing a tab, a completed tab drag, a split, a merge, maximizing or restoring a group, a divider drag, swapping the output, toggling Explorer, locking a group, floating or redocking a group, resetting panes and applying a named layout. **Reset panes** or `Ctrl+Alt+R` restores the default pane sizes, shows Explorer, docks floating groups and unlocks all groups. It moves all nested tabs into the main group and keeps the existing tabs in the three built-in groups.

Undo keeps live tabs and their local selections. Tabs opened after the layout change stay available. When reversing a split or a named layout, a newly marked Files tab and a new source form stay open to protect pending work. Undo neither changes the copy plan nor launches a scan. Use the separate **Undo** in Virtual output for plan edits.

The one-step undo is local to this open workspace. A project status reload, switching projects, returning Home or exiting clears it. Named layout saves and deletions, ordinary tab selection, text edits, window resizing and independent appearance settings are outside this command. Window placement remains under the desktop window manager.
