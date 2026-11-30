#!/bin/zsh
# Disassemble captured SC6 shaders (DXBC, Shader Model 5) to text.
#
# Usage: tools/shader-disasm/disasm.sh <hash-prefix or .dxbc path>... [-o DIR]
#   A hash prefix is looked up in data/sc6vrr-shaders/dxbc (the F10 frame logs
#   print 16-hex prefixes). Output: DIR/<sha256>.asm, default
#   data/sc6vrr-shaders/asm (outside Git, because it is game material).
#
# Why this way: RenoDX's decompiler reads only Shader Model 6 (DXIL), and
# Wine's own d3dcompiler_47 is not Microsoft's disassembler. So disasm.exe
# calls D3DDisassemble from the Microsoft d3dcompiler_47.dll in the SC6-FEX
# bottle, under CrossOver Wine. The text uses RenoDX's flags (instruction
# numbers and offsets), and NUL and CR bytes are removed.
set -euo pipefail
here=${0:A:h}
repo=${here:h:h}
bottle=${SC6_BOTTLE:-SC6-FEX}
bottle_dir="$HOME/Library/Application Support/CrossOver/Bottles/$bottle"
wine=${CROSSOVER_APP:-/Applications/CrossOver Preview.app}/Contents/SharedSupport/CrossOver/bin/wine
cc=$repo/toolchains/llvm-mingw-20260908-ucrt-macos-universal/bin/x86_64-w64-mingw32-clang
dxbc_dir=$repo/data/sc6vrr-shaders/dxbc
build=$here/build
out=$repo/data/sc6vrr-shaders/asm
to_windows() { print -r -- "Z:${1//\//\\}"; }

inputs=()
while (( $# )); do
  case $1 in
    -o) out=${2:A}; shift 2 ;;
    *) inputs+=($1); shift ;;
  esac
done
(( ${#inputs} )) || { sed -n '2,6p' $0; exit 1; }

mkdir -p $build $out
# The DLL is Microsoft's and stays out of Git (build/ is ignored).
[[ -f $build/d3dcompiler_47.dll ]] || cp "$bottle_dir/drive_c/windows/system32/d3dcompiler_47.dll" $build/
if [[ ! -f $build/disasm.exe || $here/disasm.c -nt $build/disasm.exe ]]; then
  $cc -O2 -o $build/disasm.exe $here/disasm.c
fi

# Copy the inputs into a work folder, so that the .asm files land there.
work=$(mktemp -d "$build/work.XXXXXX")
trap 'rm -rf $work' EXIT
for i in $inputs; do
  if [[ -f $i ]]; then cp $i $work/
  else
    matches=($dxbc_dir/$i*.dxbc(N))
    (( ${#matches} == 1 )) || { print -u2 "$i: ${#matches} matches in $dxbc_dir"; exit 1; }
    cp $matches[1] $work/
  fi
done
files=($work/*.dxbc)
WINEDEBUG=-all "$wine" --bottle $bottle --workdir "$(to_windows $build)" "$(to_windows $build/disasm.exe)" \
  ${(f)"$(for f in $files; do to_windows $f; done)"} 2>&1 | grep -v '^msync:'
for f in $files; do
  [[ -f $f.asm ]] && LC_ALL=C tr -d '\000\r' < $f.asm > $out/${f:t:r}.asm && print "$out/${f:t:r}.asm"
done
