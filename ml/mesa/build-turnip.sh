#!/bin/bash
# Build turnip (Mesa freedreno Vulkan, msm KMD) for Android as standalone
# vendor libraries, the way Mesa's CI does: NDK, android-stub, libdrm as a
# meson subproject, NDK libc++ linked statically. Output:
#   out/lib64/vulkan.freedreno.so, out/lib/vulkan.freedreno.so
#
# usage: build-turnip.sh [aarch64|arm|all]   (default all)
# Mesa source: MESA_SRC (default mesa-main/, a clone of upstream Mesa main;
# the tree's external/mesa3d snapshot lacks Android deferred swapchain image
# binding, which the Android 17 loader uses).
set -e
W=$(dirname "$(readlink -f "$0")")
SRC=${MESA_SRC:-$W/mesa-main}
TAG=$(basename "$SRC")
NDK=${NDK:-$HOME/Android/Sdk/ndk/27.3.13750724}
BIN=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
API=31

cross() { # $1 triple prefix, $2 cpu_family, $3 cpu, $4 file
	cat > "$4" <<EOF
[binaries]
c = '$BIN/${1}${API}-clang'
cpp = '$BIN/${1}${API}-clang++'
ar = '$BIN/llvm-ar'
strip = '$BIN/llvm-strip'
pkg-config = '/bin/false'

[built-in options]
cpp_link_args = ['-static-libstdc++']

[host_machine]
system = 'android'
cpu_family = '$2'
cpu = '$3'
endian = 'little'
EOF
}

build() { # $1 name, $2 triple prefix, $3 cpu_family, $4 cpu, $5 out lib dir
	local B=$W/build-$TAG-$1
	cross "$2" "$3" "$4" "$W/android-$1.ini"
	if [ ! -f "$B/build.ninja" ]; then
		(cd "$SRC" && meson setup "$B" --cross-file "$W/android-$1.ini" \
			--buildtype=release \
			-Dallow-fallback-for=libdrm \
			-Dlibdrm:intel=disabled -Dlibdrm:radeon=disabled \
			-Dlibdrm:amdgpu=disabled -Dlibdrm:nouveau=disabled \
			-Dlibdrm:vmwgfx=disabled -Dlibdrm:freedreno=enabled \
			-Dlibdrm:tests=false -Dlibdrm:cairo-tests=disabled \
			-Dlibdrm:valgrind=disabled \
			-Dplatforms=android -Dplatform-sdk-version=$API \
			-Dandroid-stub=true -Dandroid-libbacktrace=disabled \
			-Dgallium-drivers= -Dvulkan-drivers=freedreno \
			-Dfreedreno-kmds=msm \
			-Degl=disabled -Dgles1=disabled -Dgles2=disabled \
			-Dopengl=false -Dgbm=disabled -Dglx=disabled \
			-Dllvm=disabled -Dxmlconfig=disabled -Dzstd=disabled \
			-Dvalgrind=disabled -Dexpat=disabled)
	fi
	nice -n 10 ninja -C "$B" -j16 src/freedreno/vulkan/libvulkan_freedreno.so
	mkdir -p "$W/out/$5"
	"$BIN/llvm-strip" --strip-unneeded -o "$W/out/$5/vulkan.freedreno.so" \
		"$B/src/freedreno/vulkan/libvulkan_freedreno.so"
	"$BIN/llvm-readelf" -d "$W/out/$5/vulkan.freedreno.so" | grep NEEDED
}

case "${1:-all}" in
aarch64) build aarch64 aarch64-linux-android aarch64 armv8 lib64 ;;
arm) build arm armv7a-linux-androideabi arm armv7 lib ;;
all)
	build aarch64 aarch64-linux-android aarch64 armv8 lib64
	build arm armv7a-linux-androideabi arm armv7 lib
	;;
esac
