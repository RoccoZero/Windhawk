# Windhawk development

- This workstation uses Windhawk 2.0.0 (currently beta.1). Before editing or building a mod, inspect the installed version and the headers in the Windhawk Compiler directory. Use the installed Windhawk CLI to validate and compile new or changed mods for x86, x64, and ARM64 when available.
- Keep Remember Apps in Tray compatible with Windhawk 1.7.3 and 2.0.0. Verify the legacy launcher with the 1.7.3 SDK and preserve the native tool host path on 2.0.0.
- For dedicated tool mods, use the Windhawk 2.0 tool host and the callbacks in windhawk_tool_mod.h when that header is available. Keep a guarded fallback for mods that also support Windhawk 1.x. Check the catalog's current compatibility requirements before submission.
- Select the tool host explicitly in @include. Use windhawk-mod-elevated.exe when the mod must modify elevated windows, windhawk-mod-uiaccess.exe when UIAccess is sufficient, and windhawk.exe for a normal host and legacy fallback. Windhawk 2.0 selects the highest available listed host. Test elevated window actions and callbacks from a normal Explorer in the intended host.
- Keep any required lower-integrity window messages scoped to the receiving HWND and the specific message IDs. Test restoration on disable for mods that hide or alter windows.
- Keep workspace-only test programs and build outputs under .codex/<task-name>/. Submit only mods/<mod-id>.wh.cpp to the official catalog.
