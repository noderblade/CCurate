# Deferred user reports

These items are tracked independently of the frozen Linux closeout.

## GUI-01 · Shortcuts list height in Appearance

**Open · Reported 1 January 2027 · GTK workspace**

Open **Appearance → Shortcuts**. Increase the height of the application window
or maximize it. The reported list shows only three shortcuts at a time even
when there is more vertical space. This forces repeated scrolling.

**Acceptance**

- The shortcut list uses the remaining height beneath its controls. More
  complete rows fit when the window grows, until all the shortcuts fit.
- Resizing in both directions keeps the selected shortcut visible and retains
  keyboard focus. Search, rebinding and reset controls remain reachable.
- Verify at two window heights with the default and an enlarged text scale.
  Reach the final shortcut by keyboard and by scrolling. No row is clipped
  permanently and no nested scrolling is required to see the list.
