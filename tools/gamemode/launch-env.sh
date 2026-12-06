# Source this file after setting cx_root and repo. It prepares Wine's --env value.
sc6_gamemode_helper=${SC6_GAMEMODE_HELPER:-$HOME/.local/bin/crossover-gamemode}
[[ -x $sc6_gamemode_helper ]] || {
  print -u2 "The Game Mode helper is missing: $sc6_gamemode_helper"; return 1; }
# CrossOver Preview's lib/dxmt holds Mullion (~/Developer/mullion). Its DXMT
# backend slot (CX_GRAPHICS_BACKEND=dxmt) loads it. The install record lists
# what should be there, so a CrossOver update that puts its own DXMT back shows.
sc6_mullion_sums=${SC6_MULLION_SUMS:-$HOME/Ops/builds/mullion-v0.5-4-gb9b748c2/installed-lib-dxmt.SHA1SUMS}
if [[ -f $sc6_mullion_sums ]]; then
  (cd "$cx_root/lib/dxmt" && shasum -s -c "$sc6_mullion_sums") || {
    print -u2 "Preview's lib/dxmt differs from the Mullion install in $sc6_mullion_sums."
    return 1
  }
  print -u2 "Mullion: ${${sc6_mullion_sums:h}:t}"
fi

# The [launch] section of sc6vrr.ini (next to SoulcaliburVI.exe) sets most
# values below. Without the file, the defaults match the earlier fixed list.
sc6_ini=${SC6_INI:-${win64:-}/sc6vrr.ini}
source "${${(%):-%x}:A:h}/ini-env.sh"
sc6_env_list=(
  "WINEDLLOVERRIDES=d3d11,dxgi,winemetal=b"
  "CX_GRAPHICS_BACKEND=dxmt"
  "${sc6_launch_env[@]}"
)
# CrossOver resets WINELOADER for its own launches, so the Game Mode helper
# works only for launches through these scripts.
[[ $(sc6_ini_get launch GameModeHelper 1) == 1 ]] && sc6_env_list+=(
  "WINELOADER=$sc6_gamemode_helper" "CX_GAMEMODE_PROCESS=SoulcaliburVI.exe" "CX_GAMEMODE_DRY_RUN=0")

# CrossOver parses quoted assignments itself. Escape their values before passing them.
sc6_encode_env() {
  local kv key value
  sc6_env_arg=""
  for kv in "$@"; do
    key=${kv%%=*}; value=${kv#*=}
    value=${value//\\/\\\\}; value=${value//\"/\\\"}
    sc6_env_arg+="$key=\"$value\" "
  done
}
