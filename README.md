# Windhawk mods

Install published mods from **Explore** in Windhawk. To try a source file from
this repository, open **Create a new mod** in Windhawk, replace the editor contents
with the corresponding `.wh.cpp` file, then compile and enable the mod.

| Mod | Source |
| --- | --- |
| Quick Accent | [quick-accent.wh.cpp](mods/quick-accent.wh.cpp) |

## Publishing and updates

This repository hosts the source. To submit a mod to the official catalog, open a
pull request to [ramensoftware/windhawk-mods](https://github.com/ramensoftware/windhawk-mods#submitting-a-new-mod)
that changes only `mods/<mod-id>.wh.cpp`. Keep the same mod ID and increment
`@version` for each update. Windhawk users can receive the new version through
the catalog after the upstream pull request is merged.
