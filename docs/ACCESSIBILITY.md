# Accessibility

How the app is audited for screen readers and the keyboard ([SPEC §9.1](SPEC.md#91-accessibility)),
what the D8 audit (2026-11-28) found and fixed, and what is known to be open.

## How to audit

### The built-in audit (every platform)

`AccessibilityAudit` (`src/ui/AccessibilityAudit.*`) walks what a screen reader gets — the `QAccessible` tree of every
open window, popups and dialogs included — and the Qt Quick item tree behind it. Through the automation hook:

```sh
NCP_PROFILE=<profile> nextcloud-photos --automation "d8-a11y-on"              # as when a screen reader starts
NCP_PROFILE=<profile> nextcloud-photos --automation "navigate memories"
NCP_PROFILE=<profile> nextcloud-photos --automation "a11y-audit /tmp/memories.json"
# → {"unnamed":0,"role":0,"keyboard":0,"contrast":0,"interfaces":266,"windows":1}
```

It reports four kinds of findings, each with its path in the item tree (`… > Sidebar > LayoutRow("Library")`):

| Kind | What |
|---|---|
| `unnamed` | A focusable or interactive element (button, check box, list item, text field, tab, slider…) without a name. |
| `role` | Something clickable (a `MouseArea` or `TapHandler` taking the left button) that is not exposed as anything interactive (its nearest accessible item is text, a picture, a pane or nothing). |
| `keyboard` | An interactive element that Tab does not reach (not in the focus chain and no `Qt.TabFocus` in its `focusPolicy`) and that is not inside a list, grid, tab bar or menu that its arrow keys move through. |
| `contrast` | Text below 4.5:1 (3:1 for large text: 24 px, or 18.7 px bold) against what is drawn under it: filled rectangles (with their opacity), a `Label`'s own background, gradient scrims (the colour at the text's height, from the gradient's stops) over pictures, else the window colour; clipping is respected. Text straight on a photo without a scrim is reported as "a picture, no scrim". Disabled text is exempt (WCAG). |

A view whose pointer-only parts have keys declares them with `property string a11yKeyboardAlternative: "…"` (the
culling view: arrow keys, P X U, 0–5, Z; the viewer; the command palette's list, which the search field drives with
Up/Down/Return; the Then and Now compare area, which has a slider; the map's markers, whose photos are in Places' Grid
mode). The audit then takes them as reachable; the doc string says how.

The tour used for D8 opens every sidebar page (Library … Backup, Search, a memory), the viewer with and without the
info panel, the editor, the command palette, Edit Sidebar…, the tags dialog, the culling view and every Settings page,
and audits each (all open windows each time). Since the improvement round of 2026-12-06 it also opens the pages of
Create and Explore — Collage, Postcard, Sticker Book, Travel (the globe), Family Library, Then and Now and Weekly
Prompts — and runs in all four looks (`NCP_LOOK=windows|gnome|kde` and the Mac's own), light and dark
(`NCP_COLOR_SCHEME`): colours, styles and spacing differ per look, and so do the findings. The route test
(`tests/test_app_routes.cpp`) audits the core pages in the platform's look and again in the GNOME and KDE looks
(the KDE pass right-to-left); offscreen these are the light scheme only.

On macOS the default "Keyboard navigation: off" keeps buttons out of the Tab chain (only text fields take Tab); the audit
counts controls whose `focusPolicy` includes `Qt.TabFocus` as reachable, as Windows and Linux put them in the chain.

### What Orca sees (Linux, AT-SPI)

On the devel server under Xvfb with at-spi2-core and `python3-pyatspi`: start the app in a D-Bus session in which the
accessibility bus is already up (`dbus-send … org.a11y.Bus.GetAddress`, `org.a11y.Status IsEnabled true`;
`QT_LINUX_ACCESSIBILITY_ALWAYS_ON=1`), then dump the AT-SPI tree of the application (roles, names, states) with a
pyatspi script. Checked for the Library, the viewer, Clean Up, Edit Sidebar… and Memories in the GNOME look: no
unnamed interactive element; the grid's tiles appear as list items ("Photo, Saturday, 28 November 2026, favorite, 2 of
488"), Clean Up's tiles as check boxes with their checked state, the sidebar rows as list items with "selected", the
More heading (Utilities until round 5) as a button, the page as a named page tab, Edit Sidebar… as a dialog with a list ("Library, shown").

### The audit in the Linux looks (devel, Xvfb)

GNOME and KDE looks, Library, Memories, People, Albums, Clean Up, Insights, Backup and Settings › Storage: no unnamed,
role or keyboard findings (the GNOME header bar's window buttons declare the window manager's keys, as libadwaita's are
not in the Tab order either). Remaining contrast findings there:

- Memory cards: Qt 6.10 does not hand the audit the cards' gradient scrims (an empty `QJSValue`), so their white text
  is measured against the scrim's default white: a false finding (the same cards pass on the Mac's Qt 6.12). (Round of
  2026-12-06: the shade is tied to the text and 60 % black or more under it, with or without a cover; cards scrolled
  out of the strip are no longer judged.)
- KDE: Breeze's placeholder text in the sidebar's search field is 3.7:1 (the platform style's colour).

### Not run

Narrator and NVDA (Windows) and Orca's speech itself could not be run (no Windows machine; no audio session on the
server). Accessibility Insights for Windows and Accerciser remain to be run on the reference PCs (SPEC §9.1); the AT-SPI
dump above is what Accerciser would show.

## What was fixed (D8)

Starting point (first run of the tour on the Mac): 6 unnamed, 19 role, 94 keyboard and 118 contrast findings (several
of them the same component on many pages). After the fixes: **0 in every category on every page and dialog** of the tour
in the Mac's look; AT-SPI on Linux (GNOME look) without unnamed interactive elements.

- **The photo grid** had no accessibility at all (the archived spec's §6.5 asked for an interface per visible tile). It
  is now a list whose tiles in view are list items (`PhotoGridAccessible`): name "Photo/Video/Live Photo, date,
  duration, favorite, selected, n of N", states selectable/selected/focusable/focused, actions Open (Return), Focus,
  Toggle selection (Space), and a focus event when the current tile changes.
- **Names**: the sidebar's search field, the account row ("Account: admin on localhost:8089", a menu button), the
  tags dialog's search field, the info panel's close button, album/folder/tag cards (title and details), pages (Orca
  said "page tab" without a name), Then and Now's spots and years, the editor's sliders (their shown value "+0.5 EV",
  "5600 K" as the description).
- **Keyboard**: cards and list delegates are Tab stops (`ItemDelegate` takes no focus by default): album, folder and
  tag cards, memory cards, people, Year in Review and Through the Years, Travel's trips and countries, the tags dialog's
  tags, the editor's history, the account row. Sidebar rows: Up/Down move between rows, the Menu key or Shift+F10 opens
  their context menu, the More heading is a button (Space/Return). Clean Up and Recently Deleted tiles are check
  boxes (Space selects, Ctrl+Space adds, Return opens) with a focus ring. Then and Now's spot grid and year list take
  focus and move with the arrow keys (Return opens). Delete or Backspace on an editor slider resets it (as a double
  click on its name does). Edit Sidebar… works fully by keyboard (Space shows/hides, Ctrl+Up/Down moves).
- **Contrast**: accent-coloured text on white (Nextcloud blue, 4.2:1) uses `Theme.accentText` (5.9:1) where the audit
  found it (People's "Add name", Backup settings' summary). White text on the accent (selected rows on the Mac, the avatar, badges, the grid's selection tick,
  map cluster counts) was 2.6:1 in dark mode and 4.2:1 in light mode: a darker `Theme.accentFill` gives 5:1. Tertiary
  text was 3:1 in light mode: now 4.7:1 (alpha 0.55). Counts and secondary text on the Mac's selected rows and in the
  palette's selected entry are white (3.8:1 before). Memory cards, Year in Review and Then and Now: darker scrims where
  the text sits, so white text keeps 4.5:1 over a white photo. The Live badge has a dark disc (it disappeared on bright
  photos).
- **Reduce Motion** is one setting for everything (see `Motion.qml`); Then and Now's player ignored it before.

## Known

- Album, folder, tag, people and memory cards are each a Tab stop; arrow keys do not move between them (Tab through a
  long Memories page is slow). A focus-scope grid with arrow navigation would be better.
- The map's markers are not reachable by keyboard; their photos are (Places in Grid mode).
- The culling view's and the viewer's buttons stay out of the Tab order by design: every one has a key.
- Text drawn into the grid's scene graph (section headers, badges) is not checked by the audit's contrast pass; the
  headers use the theme's text colours on the content background.
- High-contrast themes (Windows contrast themes, GNOME high contrast, Plasma's high-contrast schemes) were not tried.
- The audit reads colours, not fonts' rendering: thin or small text that passes 4.5:1 can still be hard to read.
- Screen readers' announcements of changes (live regions: "3 items selected", sync status, toasts) are not done.
