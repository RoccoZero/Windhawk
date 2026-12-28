# Windhawk mods

Install published mods from **Explore** in Windhawk. To try a source file from
this repository, open **Create a new mod** in Windhawk, replace the editor contents
with the corresponding `.wh.cpp` file, then compile and enable the mod.

| Mod | Source |
| --- | --- |
| Glass Cursor — Shake to Find | [glass-cursor-shake-to-find.wh.cpp](src/glass-cursor-shake-to-find.wh.cpp) |
| Quick Accent | [quick-accent.wh.cpp](src/quick-accent.wh.cpp) |
| Remember Apps in Tray | [remember-apps-in-tray.wh.cpp](src/remember-apps-in-tray.wh.cpp) |

## Glass Cursor — Shake to Find

Shake the mouse back and forth to enlarge the glass cursor. Keep shaking to
grow it further, then stop to let it shrink. Disable the original Refractive
Glass Cursor and standalone Shake to Find Cursor before enabling this mod.

Based on [Refractive Glass Cursor](https://windhawk.net/mods/refractive-glass-cursor)
by janu832, with gesture settings inspired by [Shake to Find Cursor](https://windhawk.net/mods/shake-to-find-cursor)
by Darius Varnelis.

## Quick Accent demo

Hold the base letter, press **Space** to open the picker, and press **Space**
again to change the selection. Release the letter to insert the chosen character.

| Choose a character | Insert the character |
| --- | --- |
| ![Quick Accent picker with î selected](docs/quick-accent/choose-character.png) | ![The document with î inserted](docs/quick-accent/insert-character.png) |

[Watch the 11-second Quick Accent demo (MP4)](docs/quick-accent/quick-accent-demo.mp4)

## Remember Apps in Tray

Right-click **Minimize** to hide a window once, or right-click **Close** to
remember it. Click the tray icon to restore the window. Use **Normal mode rules**
for standard caption buttons and **Graphical mode rules** for custom title bars.

![Remember Apps in Tray 1.5.1 settings showing Normal and Graphical mode rules](docs/remember-apps-in-tray/settings-en.png)

The settings screenshot is from 1.5.1. In 1.5.2, rules captured by right-clicking
**Close** are managed from the tray menu.

[Watch the English demo (MP4)](docs/remember-apps-in-tray/remember-apps-in-tray-demo.mp4) · [Usage and rule examples](src/remember-apps-in-tray.wh.cpp#L14)

## Publishing and updates

This repository hosts the source. To submit a mod to the official catalog, open a
pull request to [ramensoftware/windhawk-mods](https://github.com/ramensoftware/windhawk-mods#submitting-a-new-mod)
that changes only `mods/<mod-id>.wh.cpp`. Keep the same mod ID and increment
`@version` for each update. Windhawk users can receive the new version through
the catalog after the upstream pull request is merged.
