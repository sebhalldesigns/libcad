# Brief: continue trimming the libcad kernel (round 2)

**Goal:** remove as much statically unreachable SMLib/SM_API code as possible from `kernel/` with behaviour unchanged, so the source is leaner and builds faster. Binary size does not matter.

## Where things stand
- Repo: https://github.com/sebhalldesigns/libcad. Branch `kernel-import` (unpushed), last commit `940f232`.
- Existing clone: `C:\agents\2026-12-12\libcad`. Do not use `C:\Users\sebam\libcad`; it is the user's own clone. Either work in the existing clone on a new branch from `kernel-import`, or clone into `C:\agents\<today>\libcad-trim` (check that the path doesn't exist first).
- Read first: `CLAUDE.md`, `kernel/CUTS.md`, `docs/kernel-reachability.md`, `tools/kernel_reach.py`.
- Done so far: about 26k lines removed (unreached files, dead `#if` blocks, 94 unused SM_API entry points). A clean native build takes about 1 min.
- Branch `kernel-round2-wip`: a failed scripted attempt (-60k lines in 139 files) that does not compile. It is for reference only; do not build on it.

## Why round 2 failed
The pass deleted every function and class that the gc'd wasm link (`web-reach` preset) reported unreachable, then fixed compile errors by restoring names one at a time. That doesn't converge:
1. live functions reference dead code inside branches that never run;
2. about 100 "dead" classes are still used as types (members, parameters, casts, `sizeof`) by live code;
3. virtual methods, constructors, destructors and vtables are reached through vtables, which the linker's "kept" list hides.

## Approach to use
Restore by **closure**, not by error list:
- Work from a symbol/reference graph (for example `clang -Xclang -ast-dump=json`, or libclang via a script in `tools/`) rather than from the link map alone.
- Keep set = everything the linker keeps, plus every type referenced by a kept declaration (transitively), plus all virtual methods of kept classes.
- Delete only what falls outside the keep set, and delete whole files where possible.
- Work file by file in batches. Commit each batch only once it builds natively and `kernel_check` passes.

## Rules
- The behaviour check is `build/win-clangcl/kernel_check.exe` (rc=0, golden values unchanged). Do not edit golden values, and do not shrink the root set in `checks/kernel_check.cpp`.
- Build with `cmake --build --preset win-clangcl`. Run the web build and node check once, at the end only.
- Files you modify get a "Modified by SH for libcad" note (Apache-2.0). Keep the licence headers.
- Commit messages end with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Don't push and don't merge to `main`.

## Budget (strict)
- At most **60 minutes and about 100k tokens**. Each rebuild costs real time, so batch your deletions.
- **Check in after the graph tool works and the first batch is committed.** Report the lines removed and your projection for the rest, then stop and wait to be told whether to continue.
- Stop early if a batch removes less than 2k lines.

## Report (at most 8 lines)
Commits, lines removed (per batch and in total), clean-build time before and after, `kernel_check` native and web results, what's left and why.
