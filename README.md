# Nudge

**A tiny, free app that keeps your Windows PC awake.**

Nudge gently moves your mouse one pixel and instantly back, every few seconds,
so Windows thinks you're at your desk. Your screen won't sleep, and apps like
Teams or Slack won't flip you to **Away**. Your cursor never actually drifts —
it ends up exactly where you left it.

It sits quietly in your system tray (the icons next to the clock). No window, no
console, no installer. The whole app is about **120 KB**.

<p align="center">
  <img src="src/nudge.ico" width="96" alt="Nudge icon">
</p>

---

## Download

1. Go to the [**latest release**](../../releases/latest).
2. Download **`Nudge.exe`**.
3. Double-click it. That's it — there's nothing to install.

A small **cursor icon** appears near your clock. **Right-click it** for controls.

> **First launch:** Windows may show a blue *"Windows protected your PC"*
> (SmartScreen) box because the app is new and not signed by a paid certificate.
> Click **More info → Run anyway**. This is normal for small free tools and only
> happens once. (See [Is it safe?](#is-it-safe) below.)

## Using it

Right-click the tray icon:

| Control | What it does |
| --- | --- |
| **Pause / Resume** | Temporarily stop or restart the nudging. |
| **Wiggle every** | How often it nudges: 8 seconds (default), 30s, 1, 2, or 5 minutes. |
| **Start with Windows** | Launch Nudge automatically each time you log in. |
| **About Nudge** | Version and info. |
| **Quit Nudge** | Close the app completely. |

**Left-click** the tray icon to pause/resume; **right-click** for the menu. When
active, the icon is blue; when paused, it's grey.

## Is it safe?

Yes, and it's built to be easy to trust:

- **Read-only.** Nudge *only* nudges the mouse one pixel and back. It never
  clicks, types, scrolls, sends keystrokes, reads your screen, or touches the
  network. There is no telemetry and no internet access of any kind.
- **Open source.** Every line is in this repo (`src/nudge.c`). You can read it,
  and you can [build it yourself](#building-from-source) to confirm the `.exe`
  matches the code.
- **It also asks Windows nicely.** Alongside the nudge, it calls the official
  Windows "please stay awake" API (`SetThreadExecutionState`) so your display
  stays on reliably.

**Antivirus note:** some antivirus tools flag *any* "mouse mover" as
*potentially unwanted* on principle, even harmless open-source ones. If yours
does, it's a false positive — you can verify the source here or build it
yourself. A paid code-signing certificate (which would remove the SmartScreen
prompt) is the only thing that fully avoids this, and it costs money, so this
free version doesn't have one.

## Building from source

You don't need Windows or Visual Studio. Nudge cross-compiles from Linux/macOS
(or WSL) using the [Zig](https://ziglang.org) toolchain, which bundles a C
compiler and a Windows resource compiler.

```sh
# 1. Get Zig 0.16.0 (https://ziglang.org/download/) and put `zig` on your PATH,
#    or point the build at it with the ZIG variable.
# 2. Build:
./build.sh            # produces dist/Nudge.exe
# or:
ZIG=/path/to/zig ./build.sh
```

What the build does:

1. `tools/make_icon.py` draws the app icons (pure Python, no libraries needed).
2. `zig rc` compiles `src/nudge.rc` (icon + manifest + version info) to a `.res`.
3. `zig cc` compiles `src/nudge.c` and links it into a single ~120 KB `Nudge.exe`.

Every push to this repo also builds the `.exe` automatically via GitHub Actions
(see `.github/workflows/build.yml`), and tagging a release (`v1.0`, `v1.1`, ...)
attaches a freshly built `Nudge.exe` to it.

## How it works (technical)

Nudge is a ~300-line native Win32 program — no .NET, no runtime, no
dependencies beyond Windows itself. It:

- creates a hidden message-only window and a tray icon (`Shell_NotifyIcon`);
- on a timer, calls `SendInput` with a relative mouse move of `+1` then `-1`
  pixel (net zero), which counts as real user activity to both the system idle
  timer and per-app idle detection;
- holds `ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED` while active;
- stores your chosen interval under `HKCU\Software\Nudge` and the optional
  autostart entry under the standard `HKCU\...\Run` key.

## License

[MIT](LICENSE) — free to use, change, and share. © 2026 Adam Orr.
