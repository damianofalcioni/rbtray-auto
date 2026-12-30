# AGENTS.md

## Project layout

RBTray is a native Win32 C++ app that minimizes windows to the Windows system tray.

- `RBTray.cpp` handles tray icons, window restore, hotkeys, and command-line options.
- `MouseHook.cpp` handles the in-process low-level mouse hook. There is no separate `RBHook.dll`.
- `RBTray.rc` and `resource.h` define Windows resources.

## Build and verification

- For local builds, use Podman with the repository `Dockerfile`, not Visual Studio or MSBuild. Follow the [build and export steps](README.md#building) from the repository root, substituting `podman` for `docker`.
- Verify that `dist/x86/` and `dist/x64/` each contain `RBTray.exe` and `LICENSE.txt`. Remove any `RBHook.dll` left in those directories by an older build. Keep generated files out of Git and do not recreate root-level `x86/` or `x64/` output folders.
- GitHub Actions uses Docker with the same Dockerfile and uploads separate `RBTray-x86` and `RBTray-x64` artifacts. The local Podman requirement does not apply to CI.
- For changes to window or input behavior, smoke-test the affected path on Windows. The container build verifies compilation, not tray or mouse behavior.

## Git

Ask the user for explicit approval before running any Git command that writes to the repository, such as staging, committing, merging, or pushing.
