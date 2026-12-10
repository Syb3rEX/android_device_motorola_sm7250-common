#!/bin/bash
# Build upstream libcamera (tag v0.8.0) for Android arm64 with the NDK, outside
# of AOSP, as standalone binaries/libraries for nairo (SM7250, mainline kernel,
# Qualcomm CAMSS -> simple pipeline handler + software ISP).
#
# usage: build-libcamera.sh [deps|core|hal|all]   (default all)
#   deps  third-party libraries, static, installed into sysroot-aarch64/:
#         libevent (cam), libjpeg-turbo + libexif (HAL), a libhardware link
#         stub (HAL) and pkg-config files for the NDK EGL/GLESv3 stubs
#   core  libcamera + libcamera-base + simple pipeline + softisp IPA + cam,
#         prefix /data/local/tmp/lc -> out/stage-core/
#   hal   the same libcamera configured for /vendor plus the Android camera3
#         HAL module (camera.libcamera.so) -> out/stage-hal/
#
# Everything comes from: SRC (git clone of libcamera v0.8.0, patched from
# patches/*.patch at build time, never committed to), deps-src/ (pinned
# tarballs, sha256 checked), the NDK, and meson wraps already in the libcamera
# tree (libyaml, libyuv). Host pkg-config only sees sysroot-aarch64/.
set -e
W=$(dirname "$(readlink -f "$0")")
SRC=${LIBCAMERA_SRC:-$W/src}
NDK=${NDK:-$HOME/Android/Sdk/ndk/27.3.13750724}
BIN=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
NDK_SYSROOT=$NDK/toolchains/llvm/prebuilt/linux-x86_64/sysroot
API=31
TRIPLE=aarch64-linux-android
PFX=$W/sysroot-aarch64
JOBS=${JOBS:-16}
# C++ runtime. libcamera is several C++ libraries (libcamera-base, libcamera,
# the IPA module, the proxy worker, cam, the HAL) that pass std:: objects
# across their boundaries, so the NDK's rule applies: one shared runtime
# (libc++_shared.so, shipped next to the libraries) rather than one static
# copy per library. STL=static gives -static-libstdc++ everywhere instead
# (like build-turnip.sh, which is a single library).
STL=${STL:-shared}
LIBCXX_SHARED=$NDK_SYSROOT/usr/lib/$TRIPLE/libc++_shared.so

# libcamera's code generators need jinja2, yaml and ply; keep them in a venv
# under the work dir instead of the system python.
if [ ! -x "$W/venv/bin/python3" ]; then
	python3 -m venv "$W/venv"
	"$W/venv/bin/pip" install -q jinja2 pyyaml ply
fi
export PATH=$W/venv/bin:$PATH

fetch() { # $1 url, $2 sha256
	local f=$W/deps-src/$(basename "$1")
	mkdir -p "$W/deps-src"
	[ -f "$f" ] || curl -fsSL -o "$f" "$1"
	echo "$2  $f" | sha256sum -c --quiet -
}

unpack() { # $1 tarball name, $2 dir name -> echoes source dir
	local d=$W/build-deps/src/$2
	if [ ! -d "$d" ]; then
		mkdir -p "$W/build-deps/src"
		tar -C "$W/build-deps/src" -xf "$W/deps-src/$1"
	fi
	echo "$d"
}

cmake_dep() { # $1 source dir, $2 build name, $@ extra cmake args
	local S=$1 B=$W/build-deps/$2
	shift 2
	cmake -S "$S" -B "$B" -G Ninja \
		-DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake \
		-DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=$API \
		-DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PFX" \
		-DCMAKE_INSTALL_LIBDIR=lib \
		-DCMAKE_POSITION_INDEPENDENT_CODE=ON \
		-DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
		-DCMAKE_HAVE_LIBC_PTHREAD=ON "$@"
	# (CMake's FindThreads probe calls pthread_cancel, which bionic lacks;
	# pthreads are in bionic's libc, so pre-seed the answer.)
	nice -n 10 ninja -C "$B" -j$JOBS install
}

deps() {
	mkdir -p "$PFX/lib/pkgconfig" "$PFX/include"

	# libevent 2.1.12 (what AOSP external/libevent carries): cam's event
	# loop. Static, no TLS backends.
	fetch https://github.com/libevent/libevent/releases/download/release-2.1.12-stable/libevent-2.1.12-stable.tar.gz \
		92e6de1be9ec176428fd2367677e61ceffc2ee1cb119035037a27d346b0403bb
	[ -f "$PFX/lib/pkgconfig/libevent_pthreads.pc" ] ||
		cmake_dep "$(unpack libevent-2.1.12-stable.tar.gz libevent-2.1.12-stable)" libevent \
			-DEVENT__LIBRARY_TYPE=STATIC \
			-DEVENT__DISABLE_OPENSSL=ON -DEVENT__DISABLE_MBEDTLS=ON \
			-DEVENT__DISABLE_TESTS=ON -DEVENT__DISABLE_REGRESS=ON \
			-DEVENT__DISABLE_SAMPLES=ON -DEVENT__DISABLE_BENCHMARK=ON \
			-DEVENT__DISABLE_DEBUG_MODE=ON

	# libjpeg-turbo: JPEG encoder of the HAL (and libyuv's MJPEG code).
	fetch https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.3/libjpeg-turbo-3.1.3.tar.gz \
		075920b826834ac4ddf97661cc73491047855859affd671d52079c6867c1c6c0
	[ -f "$PFX/lib/pkgconfig/libjpeg.pc" ] ||
		cmake_dep "$(unpack libjpeg-turbo-3.1.3.tar.gz libjpeg-turbo-3.1.3)" libjpeg-turbo \
			-DENABLE_SHARED=OFF -DENABLE_STATIC=ON -DWITH_TURBOJPEG=OFF \
			-DWITH_TOOLS=OFF -DWITH_TESTS=OFF

	# libexif: EXIF writer of the HAL JPEG post-processor. Autotools.
	fetch https://github.com/libexif/libexif/releases/download/v0.6.25/libexif-0.6.25.tar.xz \
		62f74cf3bf673a6e24d2de68f6741643718541f83aca5947e76e3978c25dce83
	if [ ! -f "$PFX/lib/pkgconfig/libexif.pc" ]; then
		local S
		S=$(unpack libexif-0.6.25.tar.xz libexif-0.6.25)
		mkdir -p "$W/build-deps/libexif"
		(cd "$W/build-deps/libexif" &&
			CC=$BIN/$TRIPLE$API-clang AR=$BIN/llvm-ar RANLIB=$BIN/llvm-ranlib \
			CFLAGS="-O2 -fPIC" "$S/configure" --host=$TRIPLE --prefix="$PFX" \
				--disable-shared --enable-static --with-pic \
				--disable-nls --disable-docs --disable-internal-docs &&
			nice -n 10 make -j$JOBS -C libexif install &&
			make install-pkgconfigDATA)
	fi

	# libhardware: the HAL's generic platform calls hw_get_module() (gralloc).
	# Link against a stub with the real soname; the device's
	# /vendor or /system libhardware.so provides it at runtime.
	cat > "$W/build-deps/libhardware_stub.c" <<'EOF'
struct hw_module_t;
int hw_get_module(const char *id, const struct hw_module_t **module)
{ (void)id; (void)module; return -1; }
int hw_get_module_by_class(const char *c, const char *i, const struct hw_module_t **m)
{ (void)c; (void)i; (void)m; return -1; }
EOF
	"$BIN/$TRIPLE$API-clang" -shared -fPIC -Wl,-soname,libhardware.so \
		-o "$PFX/lib/libhardware.so" "$W/build-deps/libhardware_stub.c"
	cat > "$PFX/lib/pkgconfig/libhardware.pc" <<EOF
Name: libhardware
Description: Android libhardware (link stub, real library on the device)
Version: 1.0
Libs: -L$PFX/lib -lhardware
EOF

	# NDK EGL / GLES 3 stubs for the software ISP GPU debayer. libcamera
	# includes GLES2/ and GLES3/ headers, both in the NDK sysroot.
	for pc in egl:EGL glesv2:GLESv3; do
		cat > "$PFX/lib/pkgconfig/${pc%%:*}.pc" <<EOF
Name: ${pc%%:*}
Description: NDK lib${pc#*:} stub
Version: 1.5
Libs: -l${pc#*:}
EOF
	done
}

cross_file() { # $1 file
	cat > "$1" <<EOF
[binaries]
c = '$BIN/$TRIPLE$API-clang'
cpp = '$BIN/$TRIPLE$API-clang++'
ar = '$BIN/llvm-ar'
strip = '$BIN/llvm-strip'
pkg-config = 'pkg-config'
cmake = 'cmake'

[properties]
# Only our sysroot's .pc files, never the host's.
pkg_config_libdir = ['$PFX/lib/pkgconfig']
cmake_toolchain_file = '$NDK/build/cmake/android.toolchain.cmake'
cmake_defaults = false

[cmake]
ANDROID_ABI = 'arm64-v8a'
ANDROID_PLATFORM = '$API'

[built-in options]
# -L: libyuv's CMake subproject links with a bare -ljpeg (src/meson.build).
c_link_args = ['-L$PFX/lib']
cpp_link_args = ['-L$PFX/lib'$([ "$STL" = static ] && echo ", '-static-libstdc++'")]

[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8'
endian = 'little'
EOF
}

patch_src() {
	# Reset the tracked sources to v0.8.0 and apply patches/*.patch in
	# order. (Checking each patch for being applied breaks once later
	# patches change its context.) Subprojects stay as they are.
	git -C "$SRC" checkout -q -- src include meson.build meson_options.txt
	git -C "$SRC" clean -qfd src include
	for p in "$W"/patches/*.patch; do
		[ -f "$p" ] || continue
		git -C "$SRC" apply "$p"
		echo "applied $(basename "$p")"
	done
}

# Options common to both stages: only the simple pipeline handler (CAMSS) and
# its software ISP IPA; no udev (Android has none: libcamera falls back to the
# sysfs device enumerator, no hotplug), no tracing/docs/bindings/compat layers.
COMMON_OPTS=(
	--buildtype=release -Dwerror=false -Ddefault_library=shared
	-Dpipelines=simple -Dipas=softisp -Dsoftisp-gpu=enabled
	-Dudev=disabled -Dtracing=disabled -Ddocumentation=disabled
	-Dgstreamer=disabled -Dpycamera=disabled -Dqcam=disabled
	-Dv4l2=disabled -Dlc-compliance=disabled -Dtest=false
	-Dlibdw=disabled -Dlibunwind=disabled -Dapps-output-dng=disabled
	-Dcam-output-kms=disabled -Dcam-output-sdl2=disabled -Dcam-jpeg=disabled
)

setup() { # $1 build dir, $@ meson args
	local B=$1
	shift
	cross_file "$W/android-aarch64.ini"
	if [ ! -f "$B/build.ninja" ]; then
		(cd "$SRC" && meson setup "$B" --cross-file "$W/android-aarch64.ini" \
			"${COMMON_OPTS[@]}" "$@")
	fi
}

strip_into() { # $1 file, $2 dest
	mkdir -p "$(dirname "$2")"
	"$BIN/llvm-strip" --strip-unneeded -o "$2" "$1"
}

needed() { # $@ ELF files
	for f in "$@"; do
		printf '%s (%s):' "${f#$W/}" "$(du -h "$f" | cut -f1)"
		"$BIN/llvm-readelf" -d "$f" | sed -n 's/.*NEEDED.*\[\(.*\)\]/ \1/p' | tr -d '\n'
		echo
	done
}

core() {
	local B=$W/build-core D=$W/out/stage-core
	local P=/data/local/tmp/lc
	setup "$B" --prefix=$P --libdir=lib --libexecdir=libexec \
		--datadir=share --sysconfdir=etc \
		-Dcam=enabled -Dandroid=disabled
	nice -n 10 ninja -C "$B" -j$JOBS
	rm -rf "$W/out/destdir-core" "$D"
	DESTDIR="$W/out/destdir-core" meson install -C "$B" --no-rebuild --quiet
	mv "$W/out/destdir-core$P" "$D"
	# Not needed on the phone: headers, .pc, libyaml's static archive, and
	# libcamera-bug-report (a bash script).
	rm -rf "$W/out/destdir-core" "$D/include" "$D/lib/pkgconfig" "$D"/lib/*.a \
		"$D/bin/libcamera-bug-report"
	[ "$STL" = static ] || cp "$LIBCXX_SHARED" "$D/lib/"
	# Strip everything except the IPA module: its .so.sign is a signature
	# of the unstripped file (only checked if libcamera has a crypto lib,
	# which this build has not, see the report: IPA runs isolated).
	find "$D" -type f \( -name '*.so' -o -perm -u+x \) ! -name '*.sh' |
		while read -r f; do
			case "$f" in */lib/libcamera/ipa/*) continue ;; esac
			if file -b "$f" | grep -q ELF; then
				"$BIN/llvm-strip" --strip-unneeded "$f"
			fi
		done
	cp "$W/run-on-device.sh" "$D/run-on-device.sh"
	chmod 755 "$D/run-on-device.sh"
	(cd "$D" && find . -type f | sort)
	needed $(find "$D" -type f | while read -r f; do if file -b "$f" | grep -q ELF; then echo "$f"; fi; done)
}

hal() {
	local B=$W/build-hal D=$W/out/stage-hal
	# Vendor paths compiled in: IPA modules /vendor/lib64/libcamera/ipa,
	# proxy workers /vendor/bin/libcamera, data and HAL config
	# /vendor/etc/libcamera.
	# Vendor partition layout Soong prebuilts can install: the IPA proxy
	# worker in /vendor/bin/libcamera, data files under /vendor/etc.
	setup "$B" --prefix=/vendor --libdir=lib64 --libexecdir=bin \
		--datadir=etc --sysconfdir=etc \
		-Dcam=disabled -Dandroid=enabled -Dandroid_platform=generic
	nice -n 10 ninja -C "$B" -j$JOBS
	rm -rf "$W/out/destdir-hal" "$D"
	DESTDIR="$W/out/destdir-hal" meson install -C "$B" --no-rebuild --quiet
	mkdir -p "$D"
	mv "$W/out/destdir-hal/vendor" "$D/vendor"
	# Drop headers/.pc, libcamera-bug-report and what the libyuv CMake
	# subproject installs (libyuv is linked statically into the HAL).
	rm -rf "$W/out/destdir-hal" "$D/vendor/include" "$D/vendor/lib64/pkgconfig" \
		"$D"/vendor/lib64/*.a "$D/vendor/lib" "$D/vendor/bin/libcamera-bug-report"
	# The HAL module goes where the camera provider looks for
	# camera.<name>.so: /vendor/lib64/hw.
	mkdir -p "$D/vendor/lib64/hw"
	mv "$D/vendor/lib64/libcamera-hal.so" "$D/vendor/lib64/hw/camera.libcamera.so"
	[ "$STL" = static ] || cp "$LIBCXX_SHARED" "$D/vendor/lib64/"
	find "$D" -type f | while read -r f; do
		case "$f" in */lib64/libcamera/ipa/*) continue ;; esac
		if file -b "$f" | grep -q ELF; then
			"$BIN/llvm-strip" --strip-unneeded "$f"
		fi
	done
	(cd "$D" && find . -type f | sort)
	needed $(find "$D" -type f | while read -r f; do if file -b "$f" | grep -q ELF; then echo "$f"; fi; done) |
		tee "$D/NEEDED.txt"
}

patch_src
case "${1:-all}" in
deps) deps ;;
core) deps; core ;;
hal) deps; hal ;;
all) deps; core; hal ;;
*) echo "usage: $0 [deps|core|hal|all]" >&2; exit 1 ;;
esac
