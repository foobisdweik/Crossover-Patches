#!/bin/zsh
# Compile RenoDX HLSL (Shader Model 5) for the SC6 HDR hooks.
#
# Usage: tools/shader-compile/compile.sh [-o DIR]
#   Compiles the shaders listed in $here/shaders.txt from the RenoDX checkout
#   ($RENODX, default ~/Developer/renodx) to DIR/<name>.cso, default
#   data/sc6vrr-renohdr, which links to C:\sc6vrr-renohdr in the bottle. The
#   DLL loads them from there at run time (SC6VRR_RENOHDR_DIR).
#
# Why this way: RenoDX builds these with fxc.exe on Windows. This Mac has no
# fxc, so compile.exe calls D3DCompileFromFile from the Microsoft
# d3dcompiler_47.dll in the SC6-FEX bottle, under CrossOver Wine, with the
# same flags as RenoDX's CMake rule.
set -euo pipefail
here=${0:A:h}
repo=${here:h:h}
renodx=${RENODX:-$HOME/Developer/renodx}
bottle=${SC6_BOTTLE:-SC6-FEX}
bottle_dir="$HOME/Library/Application Support/CrossOver/Bottles/$bottle"
wine=${CROSSOVER_APP:-/Applications/CrossOver Preview.app}/Contents/SharedSupport/CrossOver/bin/wine
cc=$repo/toolchains/llvm-mingw-20260908-ucrt-macos-universal/bin/x86_64-w64-mingw32-clang
build=$here/build
out=$repo/data/sc6vrr-renohdr
to_windows() { print -r -- "Z:${1//\//\\}"; }
[[ ${1:-} == -o ]] && out=${2:A}

mkdir -p $build $out
[[ -f $build/d3dcompiler_47.dll ]] || cp "$bottle_dir/drive_c/windows/system32/d3dcompiler_47.dll" $build/
if [[ ! -f $build/compile.exe || $here/compile.c -nt $build/compile.exe ]]; then
  $cc -O2 -o $build/compile.exe $here/compile.c
fi

fails=0
# Each line: <output name> <target> <path in the RenoDX checkout>
while read -r name target src; do
  [[ -z $name || $name == \#* ]] && continue
  if WINEDEBUG=-all "$wine" --bottle $bottle --workdir "$(to_windows $build)" "$(to_windows $build/compile.exe)" \
      $target "$(to_windows $renodx/$src)" "$(to_windows $out/$name.cso)" 2>&1 | grep -v '^msync:'; then :; fi
  if [[ -f $out/$name.cso && $out/$name.cso -nt $renodx/$src ]]; then print "$out/$name.cso"
  else print -u2 "FAILED: $src"; fails=1; fi
done < $here/shaders.txt
exit $fails
