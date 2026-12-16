# a6000 Tweak

An Android app for the Sony a6000 (ILCE-6000). On firmware 3.21, starting HDMI output from live view throws the camera into playback ("No memory card. Cannot play."); this app stops that. It also includes the settings from [OpenMemories: Tweak](https://github.com/ma1co/OpenMemories-Tweak), so one app replaces both.

Unofficial and not affiliated with Sony. Use at your own risk.

## Features
- **HDMI fix**, on by default. The camera's UI sends itself a fake Playback button press when HDMI output starts. The app skips that one step by changing 2 bytes in the running UI program's memory after every power-on. It **never writes to the camera's firmware or flash**; turning it off restores the original bytes.
- **Experimental AlphaPrism Look:** manually install a native Sony MENU row with `Off`, `LogC3` and `S-Log2` from the Developer tab. It is restricted to ILCE-6000 firmware 3.21 and modifies runtime memory only. On-camera testing reports that LogC3 works, though the image looks noisier than Off; S-Log2 in this app build is not yet camera-tested.
- **Boot tab:** things to do at every power-on without opening the app: start Wi-Fi, telnet or ADB, and turn each memory patch on or off.
- **Tweak's tabs:** Info, Video (recording limit), Region (all languages, PAL/NTSC selector), Protection, Developer (Wi-Fi, telnet, ADB).
- **Logs tab:** power-on settings, what ran at the last power-on, and the app's own log.

## Status (2026-12-16)
Tested on one camera.
- **Works:** install, launch, the Info, Region and Developer tabs, the HDMI patch at power-on, Wi-Fi at power-on.
- **AlphaPrism Look:** installed and reported working on-camera; the Look row appears after the native MENU is closed completely to the viewfinder and reopened. LogC3 is reported working; S-Log2 has not yet been tested in this app build.
- **Not yet verified:** the bundled `adbd` (built from source), the Video/Region/Protection switches that write camera settings, and telnet/ADB at power-on after a power cycle.

## AlphaPrism Look (experimental)

1. In the app's Developer tab, install AlphaPrism Look while the camera's native MENU is closed.
2. Close the MENU all the way back to viewfinder/live view, then open it again; this is required for `Look` to appear.
3. Choose `Look → LogC3` or `Look → S-Log2` to enable a look, or `Look → Off` to restore the saved ISP values. S-Log2 is experimental and not yet tested on-camera in this app build.

This feature is limited to the ILCE-6000 on firmware 3.21 and changes RAM only. `Off` restores the ISP values but leaves the menu hooks installed. A normal power-off may suspend `im.elf` without clearing them. To force a full restart and remove the hooks, switch the camera off, remove and reinsert the battery, then power it on again.

## Requirements
- ILCE-6000. The HDMI patch needs firmware **3.21**: it checks the bytes first and does nothing on other versions.
- The settings tabs come from Tweak. Other models may work but are untested.

## Build
`make` → `build/a6000tweak.apk`.

Needs the Android SDK (build-tools, a platform and NDK 26) in `$ANDROID_HOME` or `~/Android/Sdk`, a JDK, `arm-none-eabi-gcc` and `zip`. `make test` runs the host tests and needs [`uv`](https://docs.astral.sh/uv/).

The first build creates `app/debug.keystore`. Keep it: an upgrade signed with a different key has to be uninstalled first.

## Install
- **Over USB**, no other app needed: put the camera in MTP or mass-storage USB mode, then run `uv run --project host a6k install -f build/a6000tweak.apk`.
- **Over Wi-Fi**, with ADB already running on the camera: `make install CAM=<camera-ip>`.

If HDMI Fix or OpenMemories-Tweak is installed, uninstall it first so two apps don't manage the same things. Settings made with Tweak stay, because they live in the camera's own settings store.

## Uninstall
`adb uninstall io.github.a6000.tweak`, then power-cycle. The HDMI patch is gone after the next power-on.

## ⚠ Security
Telnet is a **root shell with no password** on port 23, and ADB on port 5555 has no authentication. Anyone on the same Wi-Fi network can take over the camera while they run. Only turn them on (especially at every power-on) on networks you trust.

## Known limits
- If HDMI starts in the first ~2 seconds after power-on, that first time may still jump to playback.
- The AlphaPrism Look hooks live in `im.elf` memory. The camera's normal power-off can suspend that process instead of restarting it; remove and reinsert the battery after switching off to force a full restart and clear the hooks.
- Boot-action behavior after removing the battery has not been verified. If the HDMI fix is not active afterward, open the application menu once or press **Run power-on actions now** on the Boot tab.
- Tweak's protection fallback for Japanese-only (J1) cameras is not ported.

## HDMI Fix (minimal alternative)
`hdmifix/` is the original single-purpose app: only the HDMI patch, nothing else. It was verified with an HDMI capture card (cold power-on, no app opened, start capture → stays in live view).

1. Build: `cd hdmifix && ./build.sh` → `hdmifix/hdmifix.apk` (Android SDK and `arm-none-eabi-gcc`).
2. Install over USB with `uv run --project host a6k install -f hdmifix/hdmifix.apk`, or with `adb install -r hdmifix/hdmifix.apk` if ADB is running (for example from OpenMemories-Tweak).
3. Power-cycle the camera. No app needs to be opened. To apply it immediately or see its log, open **HDMI Fix** from the application menu.

Uninstall: `adb uninstall io.github.a6000.hdmifix`, then power-cycle.

It bundles an unmodified prebuilt `libtweak.so` from OpenMemories-Tweak for root access; see `hdmifix/prebuilt/README.md`.

## Host tools
`host/` holds `a6k`: the USB app installer and updater shell from Sony-PMCA-RE, plus development commands. See [`host/README.md`](host/README.md).

## How it works
Event 84 in the UI's "AlwaysExec" map runs `DefRootView::ActionOneTouchPlay`, which injects a Playback key the first time the output becomes HDMI. The patch turns the branch guarding that injection into an unconditional jump. Details, firmware notes and camera internals: [`docs/technical.md`](docs/technical.md).

## Credits and licenses
This repo is MIT licensed; see [`LICENSE`](LICENSE).

Based on [OpenMemories-Tweak](https://github.com/ma1co/OpenMemories-Tweak), [OpenMemories-Platform](https://github.com/ma1co/OpenMemories-Platform) and [Sony-PMCA-RE](https://github.com/ma1co/Sony-PMCA-RE) (MIT, ma1co), and AOSP adbd (Apache-2.0). Their notices are in [`third_party/LICENSES/`](third_party/LICENSES/).
