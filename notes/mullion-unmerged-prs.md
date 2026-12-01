# Mullion pull requests merged here before upstream merged them

On 2026-11-30, `dxmt/` took 12 open pull requests (PRs) from upstream Mullion (`dttdrv/mullion`). Upstream had not merged any of them. Ten of them were drafts at that time. A draft PR can still change: its author can push new commits, rewrite or squash them, or close the PR.

## What was merged

The source was the local branch `merge-prep` in `~/Developer/mullion`, at `f4dafa93`. That branch is upstream `main` at `1947a526` (the merge of PR #386), plus these PRs, merged in this order. `~/Developer/mullion/HANDOFF.md` explains how `merge-prep` was made, including how #244's conflicts were resolved.

| PR | Head merged | Draft on 2026-11-30 | What it changes |
| --- | --- | --- | --- |
| #388 | `80a99031` | no | d3d12: zeroes pipeline statistics in bulk |
| #390 | `89c5d7f8` | yes | install: installs the DLL set that matches each Wine prefix |
| #391 | `693244b4` | yes | install: stages the CrossOver overlay and rewrites the bottle config safely |
| #392 | `878601ef` | yes | d3d12: renames the core to `mullion_d3d12core.dll` |
| #393 | `cc3852a1` | yes | d3d12: clears output pointers, handles an empty experimental-feature array |
| #394 | `df2bff6d` | yes | dxgi: sets the Metal shader cache path at the first factory, not in `DllMain` |
| #395 | `d993e588` | yes | dxgi: rejects null outputs before writing through them |
| #396 | `9e93607c` | yes | d3d10: rejects feature levels below 10_0 |
| #397 | `7a0c78cf` | yes | winemetal: keeps the cache writer and its blob alive through the write |
| #398 | `90da9e39` | yes | util: sizes environment and executable path buffers from the Windows API answer |
| #399 | `f55d6d01` | yes | router: reads `MULLION_ROUTER_*` values without case sensitivity |
| #244 | `1f25dde1` | no | Direct3D 9 over Direct3D 11, through shader model 3 |

`gh pr view` gave the draft states and heads on 2026-11-30. All 12 PRs were open.

## What to do at the next upstream merge

1. Check each PR's state with `gh pr view <number> -R dttdrv/mullion --json state,isDraft,headRefOid`.
2. If a PR was merged upstream with the same commits, the next `git merge -X subtree=dxmt mullion/main` brings nothing new for it.
3. If a PR got new commits, or was rewritten or squashed before upstream merged it, then the next merge meets the same change twice. Expect conflicts in that PR's files, and compare against the PR's final version.
4. If a PR was closed without a merge, its change stays here until someone reverts it. Decide whether to keep it.

## Known gaps in these PRs

- #244: the tests `d3d9_lifecycle_lost` and `d3d9_lifecycle_reset` fail, because no source file reads `MULLION_D3D11_FAULT_DEVICE`. That test hook exists only in closed PR #74.
- #244: `enable_d3d9` is off by default (`meson.options`), so D3D9 builds only with `-Denable_d3d9=true`.
- #392: the D3D12 core DLL is now `mullion_d3d12core.dll`. SC6 uses D3D11, so this changes only which files an install copies.

## Merge of 2026-11-30 (evening)

`dxmt/` moved to Mullion `main` at `467dd437` (merge `f61a3614`). Upstream had merged #388, #393, #395, #397, #398 and #399 by then, with the same commits, so they merged cleanly.

| PR or branch | State on 2026-11-30 | What happened here |
| --- | --- | --- |
| #419 `forced-sample-count` (`26769b13`) | open, not a draft | Merged (`3ec37572`). Packed varyings (SC6) now split for a forced sample count. |
| #420 `raster-rules` (`5767b8e4`) | draft | Not merged. It conflicts with #419 in 24 places, mostly `dxbc_converter_gs.cpp`. Wait for its rebase onto #419. |
| #396 (`9e93607c`) | closed, not merged | Reverted (`fcd59e37`). D3D10.1 accepts 9_x feature levels. |
| #389 (`b299ac99`) | open | Not merged. It needs `MemoryEffects`, which LLVM 16 added, and `toolchains/llvm` here is LLVM 15.0.7. |
| #390, #391, #392, #394, #244 | open | Already here since `24a1bedd`, heads unchanged. |
| #160 | open | Not merged. It is a second D3D9 front end, and #244 is already here. |
| branch `d3d12-counter-heap-limit` (`eb561000`) | no PR | Not merged. Mullion `main` already caps counter samples at 4096 (`30784fd9`). |

Upstream DXMT (`3Shain/dxmt`) `main` at `f0f90000` was not merged. It has 28 commits after `0df86108`, the last upstream commit here, and they include `feat/d3d12-10`. A trial merge gave about 80 conflict hunks and three files that Mullion deleted. Mullion implements the same D3D12 features its own way (ExecuteIndirect, occlusion queries, mesh draws, `simd_ballot`). Its D3D12 buffer already refuses a DSV, and its D3D11 shared textures already wait for initialization. Only `faa73e4a` (D3D11 reports `D3D11_SHARED_RESOURCE_TIER_3`) applied cleanly, and it was left out: Mullion reports tier 0, and nobody has checked whether Mullion's sharing supports tier 3.
