# Mullion i386 (32-bit) build

From 2026-12-06, this project uses Mullion (`~/Developer/mullion`, https://github.com/dttdrv/mullion) for all Direct3D 10 and 11 work. Our DXMT fork (`dxmt/`) was archived and deleted. This note keeps the 32-bit part of that work.

## Why the 32-bit set matters

32-bit Direct3D 10 and 11 games load the `i386-windows` DLLs (`d3d10core.dll`, `d3d11.dll`, `dxgi.dll`). These DLLs talk to the 64-bit `winemetal.so` in `aarch64-unix` or `x86_64-unix`. Both sides must agree on the layout of every structure they pass across.

1. In DXMT 9a4efb8b, `WMTWindowPlacement` (passed by `CreateMetalViewFromHWND`) gained `window_width`, `window_height` and `screen_height`.
2. An i386 set built before that change passes a smaller structure than a newer `winemetal.so` reads.
3. Then `CreateMetalViewFromHWND` fails ("Failed to create metal view").

So always install the `i386-windows` DLLs and the `*-unix/winemetal.so` files from one build of one source tree. Never mix sets.

The 8-byte alignment fix for `WMTMemoryPointer` and `WMTConstMemoryPointer` on i386 is in Mullion as PR #385.

## Build recipe

The i386 set is built with the `build-win32.txt` cross file (i686 MinGW GCC). Direct3D 12 is not built for i386.

```
meson setup --cross-file build-win32.txt -Dwine_install_path=toolchains/wine build32 --buildtype release --prefix "$PWD/install32" --strip
meson compile -C build32 && meson install -C build32
```

This matches Mullion's CI (`.github/workflows/ci.yml`, job `gcc-release-x86-windows-cross`). The release archive takes `install32/i386-windows` as its `i386-windows` folder.

## Archive

The full DXMT fork, its build folders, its branches and its staged builds are in `~/Ops/archive/dxmt-20261206.tar.zst` (zstd `--ultra -22 --long=31`, so decompress with `zstd -d --long=31`).
