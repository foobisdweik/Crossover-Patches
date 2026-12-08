# Wine patches for CrossOver Preview

These patches change CrossOver Preview's own Wine. They apply to the CrossOver source release in `reference/crossover-sources/wine` (CrossOver Preview 27.0.0.41303, Wine 11.21).

| Patch | Fixes | Installed file |
| --- | --- | --- |
| `ntdll-macos-skip-mapped-region.patch` | Slow thread creation in 32-bit games in arm64 (FEX WoW64) bottles. Divekick took 98 s to show its first 60 frames; with the patch it takes 7 s | `lib/wine/aarch64-unix/ntdll.so` |
| `ntdll-server-msync-tuning.patch` | msync waits: wake one waiter instead of all, skip wake calls when nobody waits, sleep instead of spin while the server registers a wait, fix two missed unregisters. 8 commits from dappermint/winecx `wine1119`, applied unchanged | `lib/wine/aarch64-unix/ntdll.so` and `bin/wineserver-arm64`, always together |
| `ntdll-unwind-uninit-module.patch` | `virtual_unwind()` read an unset `module` pointer after a fault in macOS code, so Wine could call a macOS personality routine as a Windows handler and overflow the stack. From dappermint/winecx d83e9752e0 | `lib/wine/x86_64-windows/ntdll.dll` only (Rosetta bottles). Not built yet |
| `win32u-apple-driver-version.patch` | Apple GPUs reported driver `35.0.10.1000`, which games decode as 010.00 and reject. Now `35.0.15.6094`. From 1ef910da17 | `lib/wine/aarch64-unix/win32u.so` |
| `win32u-d3dmetal-adapter-identity.patch` | When `D3DM_VENDOR_ID`, `D3DM_DEVICE_ID` or `D3DM_DEVICE_DESCRIPTION` is set, the registry adapter entry uses those values, so it matches what D3DMetal reports to DXGI. From e1b410a5fd | `lib/wine/aarch64-unix/win32u.so` |
| `winemac-onmainthread-reentrancy.patch` | `OnMainThread()` queued its block for the main run loop and waited, even when the caller was the main thread. `-[WineContentView viewWillDraw]` reaches it through `macdrv_update_opengl_context()`, so a window with an OpenGL context could freeze the main thread forever (seen with ReShade 6.8.0 setup, a WPF app on wine-mono). The block now runs inline on the main thread | `lib/wine/aarch64-unix/winemac.so` and `lib/wine/x86_64-unix/winemac.so` |

Apply the patches in the order of this table.

## Wine 12.0-rc1 patches

These patches apply to our Wine 12.0-rc1 tree with CrossOver 41303's changes merged in (`runtimes/wine-12.0-rc1`, branch `cx-rc1`). Apply each one with `git apply` from that tree's root.

| Patch | Fixes | Installed file |
| --- | --- | --- |
| `wineserver-mach-port-timeout.patch` | A whole bottle froze when two programs started at once, for example CrossOver's menu scan and file-type scan. When a program starts, it sends the wineserver two mach ports. Upstream commit 9b6b277d55c threw away a port message that belonged to a different process from the one the server was serving, and then waited for it with no time limit. The server now keeps such a message for its own thread and waits at most 1000 ms. A program whose ports never arrive is refused and logs `no mach port message`, and the rest of the bottle keeps running | `bin/wineserver-x86` and `bin/wineserver-arm64`. Built and installed 2026-12-07 |

Build the wineservers with `runtimes/wine-12.0-rc1-notes/build-rc1.sh x86 server` and `build-rc1.sh arm64 server`, then sign each with `codesign -f -s -`. The x86_64 linker does not sign. To replace a wineserver while a bottle runs, copy the new file next to it and rename it into place, so the running server keeps its old file. The 2026-12-07 build is recorded in `~/Ops/builds/wineserver-mach-timeout-20261207` (`wineserver-x86` sha1 `7a4f778a`, `wineserver-arm64` sha1 `eb61eb3c`). The previous rc1 wineservers are in `~/Ops/backups/crossover-preview-41303-wineserver-rc1-20261207-224045`.

## msync patch: install rules

The msync patch changes memory that `ntdll.so` and `wineserver` share. Each msync object now holds two 16-bit waiter counts instead of one 32-bit count, and a thread's slot can hold a new value 3 ("asleep while the server registers the wait"). The wire protocol does not change, but a mixed set is unsafe:

1. The new signalling code calls `__ulock_wake` only when `single_waiters` is non-zero.
2. An old `ntdll.so` never increments `single_waiters`.
3. So a thread in an old `ntdll.so` can sleep forever on an object that a new wineserver signals.

Install `aarch64-unix/ntdll.so` and `wineserver-arm64` together, and run `wineserver -k` in every bottle first. CrossOver's `bin/wine` runs `wineserver-arm64` for `WineArch = arm64` bottles and `wineserver-x86` (with `x86_64-unix`) for all other bottles. So an arm64-only set leaves x86 bottles fully stock and consistent.

`WINEMSYNC_SPINS` sets the spin count (now 0 by default) without a rebuild. The speed gain was measured by dappermint on an M4 Max, not on this machine.

## Full build (ntdll.so, win32u.so, wineserver)

`win32u.so` and `wineserver` need features the ntdll-only tree below turns off: Vulkan (`win32u.so` must `dlopen` `libMoltenVK.dylib`), FreeType (`libfreetype.6.dylib`), and inotify (`wineserver` links `libinotify.0.dylib`). This tree links them against CrossOver's own copies in `lib/aarch64`.

1. Make a space-free link to CrossOver's libraries, because `-L` flags break on the space in `CrossOver Preview.app`:
   `ln -sfn "/Applications/CrossOver Preview.app/Contents/SharedSupport/CrossOver/lib/aarch64" runtimes/crossover-wine-41303/cx-lib-aarch64`
2. Apply all patches to `runtimes/crossover-wine-41303/src`, in table order.
3. Configure in `runtimes/crossover-wine-41303/build-aarch64-full`, with `PATH` and `MACOSX_DEPLOYMENT_TARGET` as in step 3 below. Homebrew's `freetype` and `vulkan-headers` provide headers. `patches/wine/inotify-include/sys/inotify.h` is a minimal header for CrossOver's libinotify-kqueue, which copies the Linux inotify ABI. `ac_cv_lib_soname_vulkan` forces the MoltenVK name, because configure otherwise picks Homebrew's `libvulkan.1.dylib`, which CrossOver does not ship:

   ```
   L=$PWD/../cx-lib-aarch64; ac_cv_lib_soname_vulkan=libMoltenVK.dylib ../src/configure --prefix=/opt/cxoffice --enable-archs=aarch64 --without-x --without-gnutls --without-gstreamer --without-sdl --without-opencl --without-cups --without-sane --without-usb --without-pcap --without-krb5 --without-netapi --without-gphoto --without-v4l2 --without-pulse --without-oss --without-alsa --without-capi --without-dbus --without-ffmpeg --without-wayland --without-udev --without-unwind --without-fontconfig --without-opengl CFLAGS='-O2 -g' CPPFLAGS=-I/opt/homebrew/include LDFLAGS="-L$L" INOTIFY_CFLAGS="-I$HOME/Developer/Crossover-Patches/patches/wine/inotify-include" INOTIFY_LIBS="-L$L -linotify" FREETYPE_CFLAGS=-I/opt/homebrew/include/freetype2 FREETYPE_LIBS="-L$L -lfreetype"
   ```

4. Check `include/config.h`: `SONAME_LIBVULKAN` is `"libMoltenVK.dylib"`, `SONAME_LIBFREETYPE` is `"libfreetype.6.dylib"`, and `HAVE_SYS_INOTIFY_H` is 1.
5. Build. The two `make` runs need different run paths, because `wineserver` sits in `bin/`:
   - `make -j10 dlls/ntdll/ntdll.so dlls/win32u/win32u.so LDFLAGS='-Wl,-rpath,@loader_path/../../../lib/aarch64'`
   - `make -j10 server/wineserver LDFLAGS='-Wl,-rpath,@loader_path/../lib/aarch64 -Wl,-rpath,@loader_path/../../../lib/aarch64'`
6. Check against the stock files: exports 305 (`ntdll.so`), 508 (`win32u.so`), 1 (`wineserver`); the same run paths; `wineserver` links `@rpath/libinotify.0.dylib`; `strings win32u.so` lists `libMoltenVK.dylib` and `libfreetype.6.dylib`.

`winemac.so` builds in the same tree with `make -j10 dlls/winemac.drv/winemac.so LDFLAGS='-Wl,-rpath,@loader_path/../../../lib/aarch64'`. Rosetta bottles load `x86_64-unix/winemac.so`, so it is also built in `runtimes/crossover-wine-41303/build-x86_64`. That tree uses the step-3 configure line below plus `--host=x86_64-apple-darwin CC="clang -arch x86_64" OBJC="clang -arch x86_64" --enable-archs=x86_64`, and the run path `@loader_path/../../../lib/x86_64`. The x86_64 linker does not sign, so run `codesign -s - -f` on the result. The 2026-12-01 builds are staged with `SHA1SUMS` in `~/Ops/builds/winemac-20261201`.

The 2026-11-30 build of all five patches is staged with `SHA1SUMS` in `~/Ops/builds/wine-patches-20261130`.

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
   PATH=$HOME/Developer/Crossover-Patches/toolchains/llvm-mingw-20260908-ucrt-macos-universal/bin:/opt/homebrew/opt/bison/bin:$PATH MACOSX_DEPLOYMENT_TARGET=14.0 ../src/configure --prefix=/opt/cxoffice --enable-archs=aarch64 --without-x --without-freetype --without-gnutls --without-gstreamer --without-sdl --without-vulkan --without-opencl --without-cups --without-sane --without-usb --without-pcap --without-krb5 --without-netapi --without-gphoto --without-v4l2 --without-pulse --without-oss --without-alsa --without-capi --without-dbus --without-ffmpeg --without-wayland --without-inotify --without-udev --without-unwind --without-fontconfig --without-opengl CFLAGS='-O2 -g'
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
