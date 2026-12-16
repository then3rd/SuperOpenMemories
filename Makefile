# a6000 Tweak: Android app (API 10) + native code for the camera + host tools.
#
#   make            build build/a6000tweak.apk
#   make install    adb install it over Wi-Fi (CAM=camera-ip, required)
#   make test       host tests (Python + boot.sh)
#   make lint       ruff on host/
#   make ci         everything CI runs (no camera needed)
#   make stubs      regenerate native/stubs/*.syms from fw_unpacked/ (local only)
#
# Needs: Android SDK (build-tools, a platform, NDK) at $SDK, arm-none-eabi-gcc, JDK, zip, uv.
# No Gradle: modern AGP fights minSdk 10, armeabi and v1-only signing.

SDK ?= $(or $(ANDROID_HOME),$(HOME)/Android/Sdk)
NDK ?= $(lastword $(sort $(wildcard $(SDK)/ndk/*)))
BT ?= $(shell ls -d $(SDK)/build-tools/* | sort -V | tail -1)
JAR ?= $(shell ls -d $(SDK)/platforms/android-*/android.jar | sort -V | tail -1)
CAM ?=

TC := $(NDK)/toolchains/llvm/prebuilt/linux-x86_64
BUILTINS = $(firstword $(wildcard $(TC)/lib/clang/*/lib/linux/libclang_rt.builtins-arm-android.a))

B := build
APK := $(B)/a6000tweak.apk
KS := app/debug.keystore

# --- native code for the camera (Android 2.3.7 bionic) ---
# API 9 headers so nothing newer is referenced; -nostdlib against stubs of the camera's real
# libraries so anything 2.3 lacks fails here, not on the camera.
# No FPU/NEON: the NDK's armv7a target uses NEON by default (even for inlined memset), and
# executing it kills the process on the camera (back to live view). Upstream Tweak was ARMv5.
CC := $(TC)/bin/clang --target=armv7a-linux-androideabi9 -march=armv7-a -mthumb -mfloat-abi=soft -mfpu=none
CFLAGS := -Os -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0 -include native/compat.h
# make TRACE=1: libtweak.so logs each native step to /sdcard/A6KTRACE.TXT (fsync'd).
TWEAK_DEFS := $(if $(TRACE),-DA6K_TRACE)
LDFLAGS := -nostdlib -L$(B)/stubs -Wl,--no-undefined -Wl,--hash-style=sysv -Wl,--no-rosegment \
	-Wl,-z,norelro -Wl,-z,noexecstack -Wl,--build-id=none

STUB_LIBS := c cutils osal_uipc
STUBS := $(STUB_LIBS:%=$(B)/stubs/lib%.so)
FW_LIB := fw_unpacked/l1/firmware.tar_unpacked/0700_part_image/dev/nflasha16_unpacked_unpacked/lib

ADB_SRCS := $(addprefix native/adbd/adb/,adb.c fdevent.c transport.c transport_local.c transport_usb.c \
	sockets.c services.c file_sync_service.c jdwp_service.c framebuffer_service.c remount_service.c \
	usb_linux_client.c log_service.c utils.c)
ADB_OBJS := $(ADB_SRCS:native/adbd/adb/%.c=$(B)/adbd/%.o)

# Everything under lib/armeabi/ in the apk. The installer only unpacks lib*.so, so the
# executables and text files are named that way.
MODS_MENU_HELPER := libmodsmenu.so
LIBS := $(addprefix $(B)/apk/lib/armeabi/,libtweak.so libadbd.so libpokemem.so $(MODS_MENU_HELPER) libboot.so libwatch.so libpatches.so)
LIB_FILES := $(patsubst $(B)/apk/%,%,$(LIBS))
MM_BUILD := $(B)/mods_menu

JAVA_SRCS := $(shell find app/src -name '*.java')
RES := $(shell find app/res -type f)
PATCHES := $(sort $(wildcard app/patches/*.patch))

.PHONY: all native install test lint ci stubs clean
all: $(APK)
native: $(LIBS)

$(B)/stubs/lib%.so: native/stubs/lib%.syms native/mkstubs.py
	@mkdir -p $(@D)
	/usr/bin/python3 -I native/mkstubs.py gen $< $(@:.so=.c)
	$(CC) -w -fno-builtin -nostdlib -shared -Wl,-soname,$(@F) -o $@ $(@:.so=.c)

$(B)/apk/lib/armeabi/libtweak.so: app/jni/tweak.c native/compat.h $(STUBS)
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) $(TWEAK_DEFS) -std=c11 -Wall -Wextra -Wno-unused-parameter -fPIC -fvisibility=hidden -shared \
		$(LDFLAGS) -Wl,-soname,libtweak.so -o $@ $< -losal_uipc -lc $(BUILTINS)

$(B)/adbd/%.o: native/adbd/adb/%.c native/compat.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -w -std=gnu89 -fcommon -fno-pie -Inative/adbd/adb -Inative/adbd/include \
		-include arch/linux-arm/AndroidConfig.h -U__linux__ -DADB_HOST=0 -c $< -o $@

$(B)/crt0.o: native/crt0.S
	@mkdir -p $(@D)
	$(CC) -c $< -o $@

# Gingerbread's linker can't load PIE executables.
$(B)/apk/lib/armeabi/libadbd.so: $(B)/crt0.o $(ADB_OBJS) $(STUBS)
	@mkdir -p $(@D)
	$(CC) -no-pie $(LDFLAGS) -Wl,--dynamic-linker=/system/bin/linker -o $@ $(B)/crt0.o $(ADB_OBJS) \
		-lcutils -lc $(BUILTINS)

# Freestanding (no libc at all): runs outside the chroot, where the libc differs.
$(B)/apk/lib/armeabi/libpokemem.so: native/pokemem.c
	@mkdir -p $(@D)
	arm-none-eabi-gcc -march=armv7-a -marm -Os -nostdlib -static -ffreestanding -fno-builtin -e _start \
		-Wl,--build-id=none -o $@ $<

$(MM_BUILD)/payload.bin: native/mods_menu/payload/build.sh native/mods_menu/payload/mods_menu.c \
		native/mods_menu/payload/mods_menu.h native/mods_menu/payload/payload.ld \
		native/mods_menu/payload/look_logc3.inc native/mods_menu/payload/look_slog2.inc
	sh native/mods_menu/payload/build.sh $(TC) $(MM_BUILD)

$(MM_BUILD)/payload_offsets.h: $(MM_BUILD)/payload.bin
	@test -f $@

$(MM_BUILD)/payload_bytes.h: $(MM_BUILD)/payload.bin native/mods_menu/embed_payload.py
	/usr/bin/python3 -I native/mods_menu/embed_payload.py $< $@

$(B)/apk/lib/armeabi/$(MODS_MENU_HELPER): native/mods_menu/installer.c native/mods_menu/payload/mods_menu.h \
		native/mods_menu/menu_layout.h \
		$(MM_BUILD)/payload_offsets.h $(MM_BUILD)/payload_bytes.h
	@mkdir -p $(@D)
	arm-none-eabi-gcc -std=gnu11 -march=armv7-a -marm -mfloat-abi=soft -msoft-float -Os \
		-nostdlib -static -ffreestanding -fno-builtin -fno-pic -fno-pie -fno-stack-protector \
		-fomit-frame-pointer -Wall -Wextra -Werror -I$(MM_BUILD) -Inative/mods_menu \
		-Wl,-e,_start -Wl,--no-undefined -Wl,--build-id=none -o $@ $<
	$(TC)/bin/llvm-objdump -d $@ > $(MM_BUILD)/installer.dis
	! grep -E '\b(v[a-z]+\.(f32|f64|i32|32|64)|vpush|vpop|vldr|vstr|vmov)\b' $(MM_BUILD)/installer.dis

$(B)/apk/lib/armeabi/libboot.so: app/root/boot.sh
	@mkdir -p $(@D)
	cp $< $@

$(B)/apk/lib/armeabi/libwatch.so: app/root/watch.sh
	@mkdir -p $(@D)
	cp $< $@

$(B)/apk/lib/armeabi/libpatches.so: $(PATCHES)
	@mkdir -p $(@D)
	cat $^ > $@

# --- apk ---
$(B)/classes.dex: $(JAVA_SRCS) $(B)/res.apk
	rm -rf $(B)/classes $(B)/dex && mkdir -p $(B)/classes $(B)/dex
	javac -nowarn --release 11 -cp $(JAR) -d $(B)/classes $(JAVA_SRCS) $(shell find $(B)/gen -name '*.java')
	$(BT)/d8 --min-api 10 --lib $(JAR) --output $(B)/dex $$(find $(B)/classes -name '*.class')
	cp $(B)/dex/classes.dex $@

$(B)/res.apk: app/AndroidManifest.xml $(RES)
	rm -rf $(B)/res $(B)/gen && mkdir -p $(B)/res $(B)/gen
	$(BT)/aapt2 compile --dir app/res -o $(B)/res/res.zip
	$(BT)/aapt2 link --manifest app/AndroidManifest.xml -I $(JAR) --min-sdk-version 10 --target-sdk-version 10 \
		--java $(B)/gen -o $@ $(B)/res/res.zip

$(KS):
	keytool -genkeypair -keystore $@ -storepass android -keypass android -alias a6000tweak \
		-keyalg RSA -keysize 2048 -validity 10000 -dname "CN=a6000tweak" >/dev/null 2>&1

# Android 2.3 only understands v1 (JAR) signatures.
$(APK): $(B)/res.apk $(B)/classes.dex $(LIBS) $(KS)
	cp $(B)/res.apk $(B)/unsigned.apk
	cp $(B)/classes.dex $(B)/apk/classes.dex
	cd $(B)/apk && zip -q ../unsigned.apk classes.dex $(LIB_FILES)
	$(BT)/zipalign -f 4 $(B)/unsigned.apk $(B)/aligned.apk
	$(BT)/apksigner sign --ks $(KS) --ks-pass pass:android --key-pass pass:android --min-sdk-version 10 \
		--v1-signing-enabled true --v2-signing-enabled false --v3-signing-enabled false --out $@ $(B)/aligned.apk
	$(BT)/apksigner verify --min-sdk-version 10 $@
	@ls -l $@

install: $(APK)
	@test -n "$(CAM)" || { echo "usage: make install CAM=<camera-ip>"; exit 1; }
	adb connect $(CAM):5555
	adb -s $(CAM):5555 install -r $(APK)

# --- host ---
test: $(MM_BUILD)/payload.bin
	uv run --project host --group dev python -m pytest host/tests

lint:
	uv run --project host ruff check host

ci: all test lint

stubs:
	/usr/bin/python3 -I native/mkstubs.py extract $(STUB_LIBS:%=$(FW_LIB)/lib%.so) -o native/stubs

clean:
	rm -rf $(B)
