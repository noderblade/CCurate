# Themes and portable appearance settings

Open **Appearance** with the toolbar or `Ctrl+,`. The [settings tab](Workspace.md#appearance) follows the active workspace. Changes preview immediately. Use **Apply** or `Ctrl+Enter` to keep them. **Cancel**, Escape or closing the tab restores the last accepted settings. Saving the workspace during a preview preserves the accepted settings.

The last four presets restore the earlier CCurate color schemes. Top row, left to right — Catppuccin Mocha and Tokyo Night. Bottom row — Dracula and Gruvbox Dark.

![Classic dark themes in the GTK workspace](images/classic-themes.png)

## Build a theme

![Custom palette swatches and RGB fields](images/theme-gtk.png)

1. On **General**, choose a theme and accent. The fourteen presets are Graphite, Daylight, Tango, High contrast, Carbon red, Nord, Solarized dark, Solarized light, Forest, Paper, Catppuccin Mocha, Tokyo Night, Dracula and Gruvbox Dark. Each has a default accent. Blue, Deep red, Teal and Amber are available across presets.
2. Select **Edit colors** or open **Theme editor**. Choose a swatch to open the color picker or enter a six-digit RGB value such as `#243343`. The first edit enables **Custom colors**.
3. Check text, control edges, active tabs and selected rows in the workspace. The editor keeps the last readable preview while an edit is incomplete. A message identifies a malformed field or a pair with insufficient contrast. Adjust either color in that pair. Use **Check theme colors** above the tabs to return to the editor. **Apply** and **Export** become available once all colors are valid.
4. To compare the custom theme with a preset, turn **Custom colors** off in **General**. The preset picker becomes available again. Turning custom colors back on restores your edits. While custom colors are active, **Accent** still sets primary button fills.
5. **Reset colors** clears the custom palette and copies the selected preset and accent into the editor. It leaves typography, shortcuts, toolbar and layout options alone. Use this to start a new theme from another preset.

**Restore defaults** affects the whole Appearance tab. Inside a project it previews the saved local defaults. From Home or a standalone archive it previews factory settings. **Apply** in a project stores settings with that workspace. Applying from Home or a standalone archive sets defaults for Home and new projects.

### Contrast checks

The editor measures relative luminance in sRGB. Text, secondary text, emphasis, links and focus, success and warning colors each need at least 4.5∶1 against each of the five backgrounds. Interactive borders and divider grips need at least 3∶1. The five backgrounds are the workspace, cards, panels, tabs and inputs, and hover. Decorative separators have a separate color.

## Move settings between workspaces

Open **Import & export** in Appearance.

- **Export** writes the complete preview, including pending changes, to a new file. Choose a new name with **Browse…** or enter an absolute path such as `/home/alex/Documents/ccurate.ini`. Existing files are preserved. Exporting does not apply the preview. Cancelling later leaves the exported file in place.
- **Preview** reads the file selected under **Import settings**. A successful import replaces the entire preview. Inspect the result, then apply or cancel. An invalid file leaves the current preview unchanged.
- The file includes colors, the stored custom palette even when disabled, text and icon sizing, font choice, divider width, borders, row styling, spacing, toolbar, title bar and keyboard shortcuts. Fonts are stored by name. A missing font uses the system fallback.
- Project paths, catalogs, open tabs, saved searches and window positions stay in their workspace.

### File format

The exporter uses UTF-8 INI with a single `[ui]` section. The importer accepts regular files up to 64 KiB. Choose the file itself instead of a symbolic link. Start with an export from the same version. A partial set of preferences, a workspace layout, an unknown setting, duplicate keys and conflicting shortcuts are rejected.

| Keys | Accepted values |
| --- | --- |
| `palette`, `accent` | Theme index 0–13 in the order above. Accent 0 uses the theme default, 1–4 use Blue, Deep red, Teal or Amber. |
| `custom-enabled`, `custom-colors` | Boolean and a semicolon-separated list of thirteen `#RRGGBB` colors. An empty list requires custom colors to be off. |
| `scale`, `icon-scale` | Text percentage 50–400 and integer icon percentage 50–250. |
| `ui-size`, `tree-size`, `file-size` | Integer base sizes 9–28 pixels at 100% text scale. |
| `font`, `font-name`, `font-weight`, `font-style` | Built-in index 0–4, optional family name, weight 0 or 100–1000 and style 0–2. |
| `grip` | Divider width 8–20 pixels. |
| `file-scroll-width`, `ui-scroll-width` | Integer thickness in pixels from 8 to 36. Defaults are 16 for file lists and 12 for other panels. |
| `file-scroll-always`, `ui-scroll-always` | Set either to `true` for a permanent vertical scrollbar. Both default to `false` for automatic visibility. |
| `scan-progress-ms` | Progress sampling interval in milliseconds from 100 to 5000. Defaults to 250. |
| `compact`, `high-edges`, `stripes`, `file-icons`, `toolbar-labels`, `integrated-title` | Boolean switches written as `true` or `false`. |
| `toolbar`, `shortcuts` | Ordered space-separated toolbar IDs and a semicolon-separated list of shortcut overrides. Use the editors to pick valid action IDs and bindings. |

Older exports can omit the sampling interval and the entire set of four scrollbar settings. Missing groups use their defaults. If any scrollbar setting is present, all four are required.

The custom color list follows the editor order. Its entries are Background, Cards, Separators, Controls, Emphasis, Text, Secondary text, Panels, Tabs and inputs, Links and focus, Success, Warning and Hover.
