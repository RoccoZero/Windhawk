# Windhawk mods

Install published mods from **Explore** in Windhawk. To try a source file from
this repository, open **Create a new mod** in Windhawk, replace the editor contents
with the corresponding `.wh.cpp` file, then compile and enable the mod.

| Mod | Source |
| --- | --- |
| Better Cursor | [better-cursor.wh.cpp](src/better-cursor.wh.cpp) |
| Quick Accent | [quick-accent.wh.cpp](src/quick-accent.wh.cpp) |
| Remember Apps in Tray | [remember-apps-in-tray.wh.cpp](src/remember-apps-in-tray.wh.cpp) |

## Better Cursor

![Better Cursor refracting text and growing with Shake](docs/better-cursor/better-cursor-demo.gif)

Better Cursor adapts Refractive Glass Cursor for presentations. Share the
entire display so viewers can see the glass bend text as you point at it.
Shake the mouse back and forth to enlarge the glass cursor. Keep shaking to
grow it further. In **Shake to Find Cursor**, choose a **Shake animation**
and adjust the growth and return durations independently.

| Animation | Movement |
| --- | --- |
| Spring | Bounces gently as the cursor grows and returns. |
| Magnetic | Pulls quickly toward the new size and stops without bouncing. |
| Glide (default) | Starts slowly, speeds up and eases to a stop. |
| Jelly | Stretches and squashes like a drop of liquid. |
| Twist | Pivots around the click point and turns back as it shrinks. |
| Pulse | Changes size in two beats. |
| Droplets | Five glass beads break away and merge back into the pointer. |
| Ripple | Two glass rings spread outward and fold back into the pointer. |
| Elastic In Out | Winds up and springs past the target on both growth and return. |

Use **Motion Blur** to adjust the trail behind the moving cursor.

When an editor hides the pointer while you type, Better Cursor hides the
glass too. It filters brief flashes between keystrokes and brings the glass
back when you move the mouse. The Windows pointer setting stays unchanged.

With **Screen sharing mode** and **Live refraction while sharing** enabled,
Windows Graphics Capture excludes the cursor from the mod's own session. Other
recorders can see the original glass effect. This requires an updated Windows 11
build with [per-session window exclusion](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.idisplaygraphicscapturesession.setwindowexclusionlist).
Disable **Live refraction while sharing** for translucent glass without desktop
capture. This is also the fallback on unsupported systems.

Turn off **Screen sharing mode** to use Desktop Duplication and exclude the
glass from recordings.

**Hide duplicate pointer** is on by default in screen sharing mode to
prevent a second arrow in recordings. Turn it off if your recorder already
hides the pointer or you use a custom cursor theme.

This option temporarily makes standard cursors transparent across the
desktop. When the glass disappears, Windows reloads your saved pointer
scheme. This can undo changes made by cursor theme mods such as Mouse Cursor
Themes. If a crash leaves the pointer invisible, restart Better Cursor or
reapply the pointer scheme in Windows Mouse Properties.

**Animate scrolling** stretches the glass in the wheel direction and lets it
spring back when scrolling stops.

Disable the previous Glass Cursor fork, the original Refractive
Glass Cursor and standalone Shake to Find Cursor before enabling this mod.

### Contributors and credits

* [RoccoZero](https://github.com/RoccoZero) maintains Better Cursor.
* [janu832](https://github.com/janu832) created [Refractive Glass Cursor](https://windhawk.net/mods/refractive-glass-cursor), the basis for the glass renderer.
* [Darius Varnelis](https://github.com/Darius-Varnelis) created [Shake to Find Cursor](https://windhawk.net/mods/shake-to-find-cursor), which inspired the gesture and settings.
* [sidlikesgrapess](https://github.com/sidlikesgrapess) created [Pointer Afterimage Motion Blur](https://github.com/sidlikesgrapess/CursorMotionBlur), the basis for the trail.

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
