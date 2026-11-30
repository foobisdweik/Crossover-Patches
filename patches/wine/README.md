# Wine patches for CrossOver Preview

These patches change CrossOver Preview's own Wine. They apply to the CrossOver source release in `reference/crossover-sources/wine` (CrossOver Preview 27.0.0.41303, Wine 11.21).

| Patch | Fixes | Installed file |
| --- | --- | --- |
| `ntdll-macos-skip-mapped-region.patch` | Slow thread creation in 32-bit games in arm64 (FEX WoW64) bottles. Divekick took 98 s to show its first 60 frames; with the patch it takes 7 s | `lib/wine/aarch64-unix/ntdll.so` |

## ntdll-macos-skip-mapped-region.patch

Wine places each new thread's 64-bit stack above 4 GB. To find free space, `try_map_free_area` tries one fixed map every 64 KB. macOS has system memory there (dyld's shared cache and system libraries), and Wine has no record of it. So each new thread made about 3.2 million failed `mach_vm_map` calls, which took about 5 s.

The patch asks the kernel with `mach_vm_region` where the occupied region ends, and jumps past it. Every address the jump skips would also have failed, so Wine still picks the same address as before. The change applies only on macOS (`__APPLE__`).

## Build

1. Copy the source, because `reference/` is for reading only:
   `rsync -a reference/crossover-sources/wine/ runtimes/crossover-wine-41303/src/`
2. Apply the patch inside `runtimes/crossover-wine-41303/src`:
   `git apply ../../../patches/wine/ntdll-macos-skip-mapped-region.patch`
3. Configure in `runtimes/crossover-wine-41303/build-aarch64`. llvm-mingw must be on `PATH`, because configure needs a PE cross compiler for aarch64:

   ```
   PATH=$HOME/Developer/SoulCalibur-VI-DXMT-Patches/toolchains/llvm-mingw-20260908-ucrt-macos-universal/bin:/opt/homebrew/opt/bison/bin:$PATH MACOSX_DEPLOYMENT_TARGET=14.0 ../src/configure --prefix=/opt/cxoffice --enable-archs=aarch64 --without-x --without-freetype --without-gnutls --without-gstreamer --without-sdl --without-vulkan --without-opencl --without-cups --without-sane --without-usb --without-pcap --without-krb5 --without-netapi --without-gphoto --without-v4l2 --without-pulse --without-oss --without-alsa --without-capi --without-dbus --without-ffmpeg --without-wayland --without-inotify --without-udev --without-unwind --without-fontconfig --without-opengl CFLAGS='-O2 -g'
   ```

4. Build only `ntdll.so`, with the same `PATH` and `MACOSX_DEPLOYMENT_TARGET`:
   `make -j10 dlls/ntdll/ntdll.so LDFLAGS='-Wl,-rpath,@loader_path/../../../lib/aarch64'`

The `LDFLAGS` run path is required. CrossOver's `cxcompatdb.so` is loaded by `ntdll.so` and finds `libgnutls.30.dylib` through this run path. Without it, `cxcompatdb.so` fails to load, CrossOver does not apply the bottle's graphics backend, and games fall back to wined3d instead of DXMT. `install_name_tool -add_rpath` cannot add it afterwards, because the Mach-O header has no free space.

## Check and install

1. Check that the build has 305 exported symbols (`nm -gU dlls/ntdll/ntdll.so | wc -l`), the same as the stock file.
2. Check that `otool -l` lists both run paths: `@loader_path/` and `@loader_path/../../../lib/aarch64`.
3. Quit every Wine program, then back up the stock `ntdll.so` with its SHA-1.
4. Copy the build to `/Applications/CrossOver Preview.app/Contents/SharedSupport/CrossOver/lib/wine/aarch64-unix/ntdll.so`. The linker signs it ad hoc, and `codesign -v` passes.

The installed file serves every bottle of CrossOver Preview, including x86-64 bottles that run through FEX. A CrossOver update puts the stock `ntdll.so` back.
