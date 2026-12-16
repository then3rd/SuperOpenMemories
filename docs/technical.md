# Technical notes

How the HDMI → playback jump works on the ILCE-6000 v3.21, how the fix works, and what we know about the camera's runtime. All addresses are for firmware 3.21.

## Root cause (`/usr/lib/viewUnified2.so`, v3.21, sha256 7fbfa853…5588)
- The `DefRootView` "AlwaysExec" event map dispatches at `0x177290`. **Event 84** runs actions 3, 16 and 19.
- Action 19 is `DefRootView::ActionOneTouchPlay`: execute at `0x179120`, vtable `0x451740`, object = {vptr, impl*, fired flag byte}.
- The action reads `model/DISPLAY` param `0x12006007`. If the output type is 4 (HDMI) and the flag is clear, it injects key event `0x15070132` through `InputService::pushFilterEvent`. That key is almost certainly the Playback button, though no table names it. It then sets the flag; the flag clears when the output isn't HDMI.
- It is not gated on HDMI-CEC: with CTRL FOR HDMI = Off the camera still jumps.
- Menus and Android apps ignore the injected key. Only live view reacts to it.
- Dead end: `ActionOpenPlayIfHdmiLineout` is never constructed.
- The boot checker list (`CheckerBootKey`, check at `0x172194` → action #2 `ActionSinglePbViewOpen`) is a separate path and not involved.

## The patch
File offset = vaddr `0x17912E`: `73 b9` (`cbnz r3`) → `0e e0` (`b 0x17914e`).

Context bytes at `0x17912C`: stock `237a73b9fff7baff`, patched `237a0ee0fff7baff`. Only the key injection is skipped; the flag bookkeeping still runs.

The app does not change the file. At power-on, `app/root/boot.sh` runs as root, finds the process that maps `viewUnified2.so` (`im.elf`) in `/proc/*/maps`, and writes the two bytes into its memory with `native/pokemem.c` via `/proc/PID/mem`. It writes only if the 8 context bytes are exactly the stock ones, so other firmware versions are left alone. Patch definitions live in `app/patches/*.patch`; the format is documented in `hdmi_onetouchplay.patch`.

`patch/patch_onetouchplay.py` applies the same change to a copy of the file, for anyone going the flash route.

## Firmware and update process
- **Updater exe:** ma1co's `fwtool.py` can't parse the newer wrapper. Carve out the DAT (magic `\x89UFU\r\n\x1a\n`, at exe offset `0x80242`), then run `fwtool unpack -f FirmwareData*.dat`.
- **FDAT:** CXD90014 crypter, model `0x41030035`. It is encrypted but **not signed**. The updater checks CRC32 and size per image against `0701_part_image_sum/part_image.sum`, plus model/region and a **strictly higher version**.
- **Partitions:**
  - nflasha1 = factory updater, never rewritten (don't ship `loader_sum`)
  - nflasha3 = kernel
  - nflasha5 = WBI RAM snapshot
  - nflasha7 = rootfs
  - nflasha15 = `/usr` (ext2 read-only, LZPT/"TPZL" container, 2373 × 64 KiB blocks)
  - nflasha16 = Android system
  - nflasha17 = Android `/data` (vfat, writable, persists)
- The patched bytes are in ext2 offset `0x43E792E`, which is in **LZPT block #1086** only.

### Flash route (assessed, not used)
nicolvus's `a6000-fw-decomp`: `scripts/gui/build_nflasha15.py` + `build_package_nflasha15.py --base-tar <stock 3.21 firmware.tar> --version 3.22 --sin-wbi`, then flash with `pmca-console firmware`.
- `--sin-wbi` (drop nflasha5) is mandatory: a modified `/usr` with Sony's snapshot never boots.
- The hardware decompressor is stricter than software decoders; a bad recompress bricked their 3.25.
- Recovery when the UI dies means opening the camera, soldering to the SWD pads R4911/R4912 and booting the nflasha1 updater.

The memory patch avoids all of this.

## Hardware
Source: https://openmemories.readthedocs.io/hardware.html
- **SoC:** CXD90014 "Musashi" (BIONZ X, 4× Cortex-A5). It runs Linux and µITRON and has an on-chip SA DSP that runs "sabin" programs. The same SoC is in the ILCE-7, RX100M3 and ILCE-6500.
- **Power IC:** "Darwin" MB9AF004BGL (Cortex-M3). It boots the SoC and runs the RTC.
- **DFE:** "Regulus" CXD90027 (ARM core inside, firmware in `dfe.bin`).
- DRAM and NAND are stacked on the SoC as one package (PoP).

## Camera runtime
- **UI process:** `im.elf`, running as root. So far it has been pid 148 with `viewUnified2.so` at `0x1667c000` on every boot, but always look it up in `/proc/*/maps`.
- **Power-off suspends; power-on resumes.** Android is not booted again (`SyncAndroidService :Resume: im_type=N`, same pids), so **BOOT_COMPLETED never fires**.
  - At power-off (`SyncAndroidService.SUSPEND`) app processes are killed and `wpa_supplicant` exits, but the camera's Linux side keeps running: im.elf, root processes and root `logcat` continue, and uptime keeps counting. **Memory patches in im.elf persist across power-off.**
  - `im_type=8` (only the first power-on after an app install or upgrade): PackageManager re-registers every app ("syncAppsFromFilesystemToRam") and broadcasts `PACKAGE_ADDED` for each app plus Sony's `PackageManagerService.intent.action.ACTION_PACKAGE_LIST_ADDED`, about 1.9 s in.
  - `im_type=4` (every normal power-on): **no broadcast an app can receive** until the app menu opens (`com.android.server.DAConnectionManagerService.BootCompleted`). The app's root `watch.sh` follows logcat for `:Resume:` and sends `io.github.a6000.tweak.POWER_ON`. With that, Wi-Fi, telnet and ADB are up about 20 s after power-on, while the camera is in live view.
  - `/data/data` is a RAM disk, so SharedPreferences are lost. The app keeps its settings in `/data/local/a6000tweak/boot.conf` instead.
  - Don't `am broadcast` the package-list action by hand: it hung adb and dropped the camera off Wi-Fi.
- **The CPU can't run NEON/VFP code from apps.** Executing it kills the process; the camera drops to live view and Wi-Fi goes down, which looks like a camera reset.
- **Busybox 1.13.4** (`/bin/busybox`, nflasha7): call applets as `busybox X`. It has no `head`, `tr`, `awk` or `ps`, its `grep -x`/`-F` don't work, and `dd` has no `conv=notrunc`. The full applet list is in `host/tests/test_boot_sh.py`, which checks that the root scripts use only those.
- **Telnet clients must send CRLF.** With bare LF the shell never sees `exit` and stays alive; repeated probes leaked 150+ shells. Port-probing :23 (`</dev/tcp/…/23`) leaks one shell per probe.
- **Root from an app:** Sony's `shell_exec_async` sends an OSAL message (`0x94020A`, payload `0x940005` + command, ≤255 bytes) to a root daemon, which runs the command outside the Android chroot. It is fire-and-forget, and the daemon appears to run one command at a time, so anything slow should be backgrounded (`&`). Any app can use it.
- **Settings store:** Backup.bin access uses OSAL messages too (`0x3E014D` backup, `0x3E0166` backup_senser). The message layouts are from OpenMemories-Platform; our C version is `app/jni/tweak.c`.
- **Paths:**
  - App libraries as root sees them: `/android/data/lib/<pkg>/lib/`. `/data/data/<pkg>/lib` is a symlink that only resolves inside the chroot.
  - App data: `/android/data/local/a6000tweak/` (`boot.conf`, `boot.log`, `status`, `android.env`). `boot.conf` is written through root shells. `boot.log` is appended to by both `boot.sh` (root) and the app, and the Logs tab shows it.
  - HDMI Fix's log: `/android/data/local/tmp/hdmifix.log`.

## AlphaPrism Look (experimental)

The Developer tab can manually install a single native MENU row, `Look`, with `Off`, `LogC3` and `S-Log2` choices. This implementation is restricted to the ILCE-6000 firmware 3.21 layout. It does not change `boot.sh`, `watch.sh`, the Boot tab, or the `.patch` bundle.

`libmodsmenu.so` runs as root outside the Android chroot. Before writing, it checks mapped firmware file hashes, the live menu layout and vtable targets, the resource strings, and the two physical ISP-writer instructions. The read-only probe checks stock option-property descriptors and reports the failing descriptor, list address, or observed count without relaxing the check. For an installed menu, its debug status includes selection-call counters, ISP application error flags, `/dev/mem` open checks from the helper and through the target process's root, and the target process's effective `CAP_SYS_RAWIO` capability. The copied payload uses PC-relative references for its runtime context and constant data. Fixed-offset ranges in verified libraries may use an anonymous mapping only when it starts exactly at the end of that library's file-backed mappings. Installation writes the reduced ARM payload, state, menu nodes, labels, and five handler slots to runtime memory; the new page child pointer and count are committed last. The installer rediscovers the camera process without reusing stale image bases and binds rollback to the PID receiving the writes. Every write is read back, and a failed transaction is rolled back where possible. The app switch is based on live process inspection, not a saved preference or the status file. The payload has no ELF relocations; its runtime state pointer is populated by the installer.

Keep the camera's native MENU closed during installation. The app asks for confirmation but cannot independently detect whether the camera MENU is open. After installation, close the native MENU all the way back to viewfinder/live view, then reopen it; this is required for the `Look` entry to appear. The S-Log2 option uses the 96-point curve from AlphaPrism's a6000 look kit, but this app build's S-Log2 option has not been tested on-camera. On-camera testing reports that LogC3 can be selected and works, with a noisier image than Off; output has not been independently measured or graded.

The hook is stored in `im.elf` memory, and the ISP writer hooks use runtime physical memory. A normal camera power-off may suspend `im.elf` rather than restart it, so it may retain this modification. To force a full restart and remove the hook, switch the camera off, remove and reinsert the battery, then power it on again. Choosing `Look → Off` restores the saved ISP values but leaves the menu hooks installed.

## Testing with an HDMI capture card
- A UVC capture card shows up as `/dev/video0` (MJPEG 1080p). The camera sees "HDMI connected" **when a host starts streaming**, not when the cable goes in.
- The first ~2 frames are junk. Playback frames are ~45 KB JPEGs; live view is 50–250 KB.
- The jump to playback closes Android apps, so telnet and adb drop. Apply patches or read state **before** triggering.
- **Repro:** live view → `ffmpeg -f v4l2 -input_format mjpeg -video_size 1920x1080 -i /dev/video0 -t 20 -vf fps=1 f_%02d.jpg`. `a6k cam shot FILE.jpg` saves a single frame.

## Build details
- `make`: aapt2 (res + R.java) → javac → d8 `--min-api 10` → zip with `lib/armeabi/` → zipalign → apksigner, **v1 signature only** (Android 2.3 understands nothing else). No Gradle: current AGP doesn't support minSdk 10, armeabi and v1-only signing together.
- `lib/armeabi/` holds `libtweak.so` (JNI), `libadbd.so`, `libpokemem.so`, `libboot.so` (= `boot.sh`), `libwatch.so` (= `watch.sh`) and `libpatches.so` (all `.patch` files). The installer only unpacks `lib*.so`, hence the names.
- **Camera native code:** NDK clang with `--target=armv7a-linux-androideabi9 -mfloat-abi=soft -mfpu=none`, `-nostdlib`, linked against stubs (`build/stubs/*.so`) generated from `native/stubs/*.syms`, the export lists of the camera's own libraries. Any symbol the camera's Android 2.3 bionic lacks is a link error instead of a crash on the camera.
  - **No NEON/VFP:** the NDK's armv7a default emits NEON even for an inlined `memset`. Check with `llvm-objdump -d` that the `.so` files contain no `v*` instructions.
  - Executables are non-PIE (`-no-pie`) with `native/crt0.S` as the entry point (Gingerbread's `__libc_init` takes a different structors array).
  - Shared libraries use `--hash-style=sysv --no-rosegment -z norelro`.
  - `native/compat.h` (force-included) maps `signal` → `bsd_signal` and restores the plain `FD_*` macros.
  - adbd links the camera's own `libcutils.so`.
- `pokemem` is freestanding (no libc at all) because it runs outside the chroot, where the libc differs.
