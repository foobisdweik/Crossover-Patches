#!/bin/zsh
# Build Mullion (~/Developer/mullion, or $MULLION) the way its CI release does:
# x86_64 and i386 with MinGW GCC (Homebrew mingw-w64), aarch64 as ARM64X with
# llvm-mingw. Packs mullion-<git describe>.tar.gz in the release layout into
# $OUT (default ~/Downloads). Installs nothing.
set -euo pipefail
root=${0:A:h:h}
src=${MULLION:-$HOME/Developer/mullion}
out=${OUT:-$HOME/Downloads}
# deps.lock pins the toolchains; this downloads any that are missing and checks their hashes.
$root/tools/fetch-deps.sh build
cd $src
# Mullion's .gitignore ignores toolchains/, so it links to this repository's folder
[[ -e toolchains ]] || ln -s $root/toolchains toolchains
T=toolchains
MINGW=llvm-mingw-20260908-ucrt-macos-universal
if [[ ! -x $T/llvm-darwin-arm64/bin/llvm-config ]]; then
  cmake -G Ninja -B $T/llvm-darwin-arm64-build -S $T/llvm-project/llvm \
    -DCMAKE_INSTALL_PREFIX="$PWD/$T/llvm-darwin-arm64" \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DLLVM_HOST_TRIPLE=arm64-apple-darwin \
    -DLLVM_ENABLE_ASSERTIONS=On -DLLVM_ENABLE_ZSTD=Off -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_FLAGS="-D_LIBCPP_KEEP_TRANSITIVE_INCLUDES_LLVM23" \
    -DLLVM_TARGETS_TO_BUILD="" -DLLVM_BUILD_TOOLS=Off -DLLVM_INCLUDE_BENCHMARKS=Off \
    -DPACKAGE_VENDOR="Mullion" -DLLVM_VERSION_PRINTER_SHOW_HOST_TARGET_INFO=Off
  cmake --build $T/llvm-darwin-arm64-build
  cmake --install $T/llvm-darwin-arm64-build
fi
rm -rf build64 build32 build-release install64 install32 install-release

meson setup --cross-file build-win64.txt -Denable_nvapi=true -Denable_nvngx=true \
  -Dnative_llvm_path=$T/llvm-darwin -Dwine_install_path=$T/wine \
  build64 --buildtype release --prefix "$PWD/install64" --strip
meson compile -C build64 && meson install -C build64

# i386: 32-bit Direct3D 10 and 11 games (see notes/mullion-i386.md)
meson setup --cross-file build-win32.txt -Dwine_install_path=$T/wine \
  build32 --buildtype release --prefix "$PWD/install32" --strip
meson compile -C build32 && meson install -C build32

export PATH="$PATH:$PWD/$T/$MINGW/bin"
meson setup --cross-file build-arm64ec.txt -Denable_nvapi=true -Denable_nvngx=true \
  -Dnative_llvm_path=$T/llvm-darwin-arm64 -Dwine_install_path=$T/wine-arm64ec \
  build-release --buildtype release --prefix "$PWD/install-release" --strip
meson compile -C build-release && meson install -C build-release

tag=$(git describe --tags)
stage=$(mktemp -d)
mkdir $stage/$tag
cp -R install64/. install32/. install-release/. $stage/$tag/
python3 -I .github/check-arm64x.py $stage/$tag/aarch64-windows/*.dll
cp install.sh README.md LICENSE $stage/$tag/
cp -R docs/licenses $stage/$tag/licenses
cp $T/llvm-project/llvm/LICENSE.TXT $stage/$tag/LICENSE-LLVM.txt
tar -czf $out/mullion-$tag.tar.gz -C $stage --exclude='*.a' $tag
rm -rf $stage
print "BUILD_OK $out/mullion-$tag.tar.gz"
