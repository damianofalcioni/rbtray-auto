# RBTray

RBTray is a small Windows utility that minimizes windows to the system tray.

## Download and run

From [GitHub Releases](https://github.com/damianofalcioni/rbtray-auto/releases),
download and run `RBTray-x64.exe` for 64-bit Windows or `RBTray-x86.exe` for
32-bit Windows. No installation is required.

For builds that haven't been released, download the `RBTray-x64` or `RBTray-x86`
archive from a successful [GitHub Actions build](https://github.com/damianofalcioni/rbtray-auto/actions/workflows/build.yml),
then extract it and run `RBTray.exe`.

To run it when you sign in, press `Win+R`, enter `shell:Startup`, and add a
shortcut to `RBTray.exe`. If you're upgrading, exit the old version before
replacing it. `RBHook.dll` is no longer needed.

## Minimize and restore windows

With RBTray running, use any of these shortcuts:

- Right-click the window's minimize button.
- Hold `Shift` and right-click the window's title bar.
- Press `Ctrl+Alt+Down` while the window is active.

Click the window's tray icon to restore it, or right-click the icon and select
**Restore Window**.

Some apps cannot be minimized to the tray. If a custom title bar or minimize
button doesn't respond, try `Ctrl+Alt+Down`. To disable the mouse shortcuts,
start RBTray with `--no-hook`.

## Launch an app to the tray

From Command Prompt or a Windows shortcut's **Target** field, pass `--launch`
followed by the executable and its arguments:

```text
RBTray.exe --launch "C:\Program Files\My App\MyApp.exe" --profile "Work account"
```

RBTray forwards the app's arguments unchanged. Put `--no-hook` before
`--launch` if you're starting RBTray with mouse shortcuts disabled.

If RBTray is already running, the new invocation hands off the app and exits.
Otherwise, it stays running so you can restore the app from the tray.

RBTray asks Windows to start the app minimized and waits up to 30 seconds to
move its first eligible window to the tray. Some apps may briefly appear.
Apps that hand off to another process or reuse an existing window aren't moved
to the tray.

To stop RBTray, right-click one of its tray icons and select **Exit RBTray**,
or run `RBTray.exe --exit`.

## Building

From the repository root, run these commands with Docker (Linux containers).
If you're rebuilding, exit any copy of RBTray running from `dist/` before
exporting over it.

```text
docker build --tag rbtray-build .
docker create --name rbtray-artifacts rbtray-build
docker cp rbtray-artifacts:/out/. ./dist
docker rm rbtray-artifacts
```

`dist/x86/` and `dist/x64/` each contain `RBTray.exe` and `LICENSE.txt`. Local
builds and GitHub Actions use the same Dockerfile, which links with `-s` to strip
symbols from both executables. Visual Studio is not required.

## License and credits

Licensed under the [GNU General Public License](LICENSE.txt). See the
[original RBTray project](https://sourceforge.net/projects/rbtray/) for earlier
releases and its bug tracker.

Copyright © 1998–2011 [Nikolay Redko](https://github.com/nredko) and
[J.D. Purcell](https://github.com/jdpurcell); © 2015
[Benbuck Nason](https://github.com/benbuck).

Contributors: [Dimitri Pappas](https://github.com/fragtion),
[Ondrej Petrzilka](https://github.com/OndrejPetrzilka),
[Andrzej Włoszczyński](https://github.com/Andrzej-W), and
[Hugo Locurcio](https://github.com/Calinou).
