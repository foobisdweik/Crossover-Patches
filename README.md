# SoulCalibur VI DXMT Patches

This repository holds all the work on running SoulCalibur VI (SC6) well on Apple silicon Macs through CrossOver Preview. It combines two earlier repositories, with their full histories:

- **SC6-VRR** (the files at the top level): the `dinput8.dll` hook DLL, test and profiling tools, configuration, notes and specifications.
- **dxmt-SC6**: the SC6 fork of DXMT. It was deleted on 2026-12-06 and replaced by Mullion (`~/Developer/mullion`), which translates Direct3D 10, 11 and 12 to Metal.

## Layout

| Path | Contents | In git |
| --- | --- | --- |
| `dll/` | The hook DLL (`dinput8.dll`), its `sc6vrr.ini` and the scripts that install them | yes |
| `tools/` | Profiling, cache warming, Game Mode, prewarm and `build-mullion.sh` (builds a Mullion release archive) | yes |
| `tests/` | The test harness (`tests/run.sh`) and shader conversion tests. Run output goes to `tests/runs/` | yes, except `tests/runs/` |
| `notes/`, `specs/`, `PLAN.md`, `handoff.md` | Findings, the renderer's frame structure and the work plan | yes |
| `config/`, `mods/`, `re/` | Engine settings, mod pak builds and reverse-engineering notes | yes, except built and machine-local files |
| `toolchains/` | LLVM, llvm-mingw and Wine toolchains for the Mullion build (about 5.5 GB). `~/Developer/mullion/toolchains` links here | no; `deps.lock` pins them |
| `patches/wine/` | Patches to CrossOver Preview's own Wine, with build and install steps | yes |
| `runtimes/` | Other Wine builds to test DXMT in, such as MetalSharp-Wine | no; `deps.lock` pins them |
| `reference/crossover-sources/` | The source code of the installed CrossOver Preview, for reading only | no |
| `data/` | Links to folders outside the repository: `bottle`, `game`, `sc6vrr-shaders` (the shader dump) and `app-support` (staged builds, backups and logs) | no |

The game, the CrossOver bottle and the data folder stay where CrossOver and the hook DLL expect them. The links in `data/` only make them easy to reach.

## Dependencies

The repository holds each dependency in one of three ways, by how the work uses it:

| How it is used | How it is held | Dependencies |
| --- | --- | --- |
| Changed and shipped | A separate checkout, `~/Developer/mullion` (https://github.com/dttdrv/mullion). Our changes sit on local branches there | Mullion, for all Direct3D 10 and 11 work |
| Used unchanged and small | A git submodule, which pins one commit of another repository | `third_party/minhook`, `SC6-docs` |
| Large toolchains and Wine builds | Not in git. `deps.lock` pins each one's version and SHA-256 hash, and `tools/fetch-deps.sh` downloads it and checks the hash | llvm-mingw, Wine for ARM64EC, LLVM 15, MetalSharp-Wine, CrossOver Preview sources |

To get the submodules and the toolchains that the Mullion build needs after a fresh clone:

```bash
git submodule update --init --recursive
```

```bash
tools/fetch-deps.sh
```

`tools/fetch-deps.sh --check all` reports the state of every dependency without downloading anything. To fetch one that is not in the `build` group, give its name, for example `tools/fetch-deps.sh metalsharp-wine`. To move to a new version, change its line in `deps.lock`, then run the script with `--force`. The script moves the old folder aside, and you delete it when the new version works.

## Build Mullion

`tools/build-mullion.sh` builds `~/Developer/mullion` (or `$MULLION`) with the same options as Mullion's CI release: x86_64 and i386 with Homebrew's `mingw-w64` GCC, and aarch64 as ARM64X with llvm-mingw. It fetches missing toolchains first, and it builds LLVM 15 for arm64 if `toolchains/llvm-darwin-arm64` does not exist yet (about 20–30 minutes). It writes `mullion-<git describe>.tar.gz` in the release layout to `~/Downloads` (or `$OUT`).

CrossOver Preview's `lib/dxmt` holds a Mullion build, because CrossOver's DXMT backend (`CX_GRAPHICS_BACKEND=dxmt`) loads that folder. To update it, quit every game, back up the folder, then copy the archive's `*-windows` and `*-unix` files over the files already there. `~/Ops/KNOWN.md` records what is installed. The 32-bit (i386) rules are in `notes/mullion-i386.md`.

Our old DXMT fork (`dxmt/`), its build folders and its `archive/dxmt/*` branches were deleted on 2026-12-06. They are kept in `~/Ops/archive/dxmt-20261206.tar.zst`.

## Branches and remotes

- `main` is the working branch. It was SC6-VRR's `native-metal-capture` branch.
- `archive/vrr/*` keeps the other branches of SC6-VRR. The `archive/dxmt/*` branches are in the archive's git bundle.
- Remotes:
  - `origin` (`foobisdweik/SoulCalibur-VI-DXMT-Patches`): this repository.
  - `mullion` (`dttdrv/mullion`): the upstream project.
  - `sc6vrr` (`foobisdweik/SC6-VRR`) and `dxmt-sc6` (`foobisdweik/dxmt-SC6`): the two old repositories. They are archived on GitHub, so they are read-only.
- Mullion work happens in `~/Developer/mullion`. Its branch `picks/2026-12-06` is upstream `main` plus two SC6 changes ported from the old fork: `dxgi.scaledModes` and `dxgi.presentSharpness`. Read `notes/mullion-unmerged-prs.md` before taking open upstream PRs.

Upstream DXMT's `AGENTS.md` does not accept AI-generated contributions, so changes from this repository do not go upstream.

Mirror backups of the old repositories from before the merge are in `data/app-support/backups/git-20261114/`.
