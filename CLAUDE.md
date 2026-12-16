# Sony a6000 (ILCE-6000) firmware 3.21: a6000 Tweak and the HDMI → playback fix

Facts about the camera, firmware, root cause and build internals are in `docs/technical.md`. Keep this file and that one in sync; don't duplicate.

## Goal and status
On fw 3.21 the camera jumps from live view to playback ("No memory card. Cannot play.") whenever HDMI output starts. **Fixed, persistent, no flash changes**: a 2-byte patch to the running UI process, re-applied after power-on. First shipped as `hdmifix`; verified 2026-11-10 with an HDMI capture card (cold power-on, no app opened, start capture → stays in live view).

`app/` (`io.github.a6000.tweak`) replaces hdmifix and OpenMemories-Tweak: Tweak's features plus power-on actions (Wi-Fi/telnet/ADB flags and memory patches from `app/patches/`). 2026-11-10: installed on the camera; it launches, the Info/Region/Developer tabs and the boot patch work, and `watch.sh` brings Wi-Fi up at power-on. Not yet checked: our `adbd`, telnet/ADB at power-on after a power cycle, the backup write paths (Video/Region/Protection switches), and behaviour after a battery pull. Keep `hdmifix/` until those pass.

The experimental AlphaPrism Look integration is in the Developer tab, with its native installer under `native/mods_menu/`. Keep its current on-camera status and usage/restart details in `docs/technical.md`.

Open items:
- If HDMI starts within the first ~2 s after power-on, the patch may not be in place yet.
- Not ported: Tweak's root protection fallback for Japanese-only (J1) cameras; PMCA-RE's GitHub app list and Sony market client.

## Layout
| Path | What |
|---|---|
| `Makefile` | `make` → `build/a6000tweak.apk`; `install` (`CAM=ip`), `test`, `lint`, `ci`, `stubs` |
| `app/` | The app. Java in `src/`, JNI in `jni/tweak.c`, root scripts `root/boot.sh` + `root/watch.sh`, patch definitions `patches/*.patch` |
| `native/pokemem.c` | Freestanding ARM tool: dump / verified write / scan another process's memory via `/proc/PID/mem` |
| `native/mods_menu/` | Experimental AlphaPrism Look installer, ARM payload and layout tests |
| `native/stubs/*.syms`, `mkstubs.py` | Export lists of the camera's Android libc/libcutils/libosal_uipc; the build links against stubs made from them |
| `native/compat.h`, `crt0.S` | Restore Android 2.3 bionic behaviour that NDK 26 headers/crt dropped |
| `native/adbd/` | Vendored AOSP 2.3 adbd sources (Apache-2.0), unmodified |
| `host/` | Python package `a6k` (uv): vendored Sony-PMCA-RE USB tools + `a6k cam` (replaces `patch/otp.sh`) + tests |
| `docs/technical.md` | Public technical notes |
| `third_party/LICENSES/` | Upstream license notices |
| `patch/patch_onetouchplay.py` | Patches a v3.21 `viewUnified2.so` file (sha256-checked) |
| `patch/otp.sh` | Old host script over telnet; superseded by `a6k cam` |
| `hdmifix/` | Old single-purpose app (prebuilt upstream `libtweak.so`) |
| `fw_unpacked/` (ignored) | Decrypted/unpacked 3.21 firmware |
| `repos/` (ignored) | Reference repos: a6000-fw-decomp (nicolvus), sony-a6000-re, sony-a6000-firmware-research, Sony-PMCA-RE, OpenMemories-Tweak |
| `*.exe` (ignored) | Sony updaters (not redistributable) |

## Working rules
- Camera native code: never NEON/VFP (see `docs/technical.md`); after native changes, check `llvm-objdump -d` shows no `v*` instructions.
- Root scripts may only use the camera's busybox applets; `host/tests/test_boot_sh.py` enforces it.
- Telnet clients must send CRLF, and don't port-probe :23 (each probe leaks a shell).
- The jump to playback closes apps and drops telnet/adb: read or apply state **before** triggering HDMI.
- Install: `make install CAM=ip`; on a fresh camera use USB: `uv run --project host a6k install -f build/a6000tweak.apk`. Uninstall: `adb uninstall io.github.a6000.tweak`.
- Keep `app/debug.keystore` (and `hdmifix/debug.keystore`): upgrades must be signed with the same key.
- Adding a memory patch = a new `app/patches/<name>.patch` (format in `hdmi_onetouchplay.patch`). `boot.sh` applies or reverts it per `boot.conf`, and the Boot tab lists it automatically.
- Don't `am broadcast` the package-list action by hand: it hung adb and dropped the camera off Wi-Fi.

## Environment gotchas
- Bare `python3` is a headroom shim that can fail silently. Use `/usr/bin/python3` (`-I` for firmware data).
- The rtk hook mangles long objdump output. Use `rtk proxy arm-none-eabi-objdump -M force-thumb …`.
- REA: only Hopper is configured. Set `hopper.startup_timeout_ms` ≈ 900000 for 5 MB ARM libs; the cold analysis takes ~4 min.
- Editor clang diagnostics on `pokemem.c` (r0/r7 register names) and `tweak.c` (`jni.h` not found) are host-only noise; the Makefile builds them.
- The rtk hook can swallow output or silently drop `cd` in `cd X && …` chains. Use absolute paths, `/usr/bin/grep`, or `rtk proxy`.
