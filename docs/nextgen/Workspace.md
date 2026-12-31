# Working with groups

A project has three groups. The main group normally opens source tabs. The side group normally opens Virtual output. The lower group receives previews and the activity shortcut. The Layout menu lets you move the output left or right, split a view, hide Explorer, and float or dock the side and lower groups. A floating group keeps its tabs and lock when docked again.

## Keep an output or chart visible

1. Place the tab in the group you want to reserve. Drag the tab, use its arrow, or press `Ctrl+M` to move it to the next group.
2. Open **Layout** and select **Lock side**, **Lock lower** or **Lock main**. You can also press `Ctrl+Alt+G` in the active group.
3. The **Locked** button on the tab strip identifies the reserved group. Select it to unlock. The Layout menu also works for an empty group.
4. Save the workspace with `Ctrl+S`. Locks survive a restart and are included when saving a named layout.

A new tab uses an unlocked group. For example, locking the side group keeps a new automatic placement from covering the output there. Opening an existing tab still focuses it. A following Preview will skip a hidden Preview in a locked group so the visible tab can stay on screen. If you want a visible preview to stay on one file, use its own pin.

Explicit moves, drag and drop, **Split active view**, **Output left**, **Output right** and layout restoration can place tabs in locked groups. One group must remain unlocked. Unlock another group first if you need to change which one accepts new tabs.

## Recover a layout

**Layout → Undo layout change** or `Ctrl+Alt+Z` restores the previous arrangement once. It covers moving or closing a tab, a completed tab drag, a split, a divider drag, swapping the output, toggling Explorer, locking a group, floating or redocking a group, resetting panes and applying a named layout. **Reset panes** or `Ctrl+Alt+R` restores the default pane sizes, shows Explorer, docks floating groups and unlocks all groups. It keeps existing tabs.

Undo keeps live tabs and their local selections. Tabs opened after the layout change stay available. When reversing a split or a named layout, a newly marked Files tab and a new source form stay open to protect pending work. Undo neither changes the copy plan nor launches a scan. Use the separate **Undo** in Virtual output for plan edits.

The one-step undo is local to this open workspace. A project status reload, switching projects, returning Home or exiting clears it. Named layout saves and deletions, ordinary tab selection, text edits, window resizing and independent appearance settings are outside this command. Window placement remains under the desktop window manager.
