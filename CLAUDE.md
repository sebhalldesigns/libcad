# libcad

libcad is "CAD as a library": a lightweight geometry library (B-rep kernel, sketch solver, STEP/DXF/STL I/O, tessellation, mass properties) behind a plain C API. It is used by the isopad app the same way isopad uses nanokit. It must not depend on isopad or nanokit. Lightness is the core value: small binaries, fast builds, few dependencies.

## Layout and licences
- Repo root and our own code: MIT.
- `kernel/`: SMLib-derived B-rep kernel (SMLib + SM_API from NVIDIA usd-brep), Apache-2.0, see `kernel/LICENSE` and `kernel/README.md`. Keep upstream copyright headers. An upstream file we change gets a one-line "Modified by SH for libcad" comment near its header. Do not reformat upstream files.
- `checks/` regression checks (top level only), `docs/` notes (`kernel-reachability.md`), `cmake/` toolchains.

## Toolchain
- clang-cl (MSVC ABI) + Ninja + CMake presets: `cmake --preset win-clangcl` then `cmake --build --preset win-clangcl`. Web: Emscripten from an existing emsdk (`-DLC_EMSDK`, `$EMSDK`, `~/emsdk`), preset `web`. Install nothing system-wide.
- Kernel builds as a unity build with `LC_STATIC` (no dllexport, no per-TU SmTArray instantiation). SMLib is C++17, needs RTTI and exceptions.

## Style (our own C/C++ files; upstream kernel files keep their own style)
- Allman braces, 4-space indent, `/* */` comments explaining why. Always brace `if` bodies except one-line early-outs.
- File banner header (File / Module / Author SH / Created / License MIT / Description), then MARK sections in order: INCLUDES, CONSTANTS & MACROS, TYPEDEFS, STATIC VARIABLES, STATIC FUNCTION DEFS, PUBLIC FUNCTIONS. Keep empty sections.
- `snake_case`; public API prefixed `lc_`; types end in `_t`; constants `UPPER_SNAKE` with prefix. Init via `*_init(thing_t *)` on caller-owned structs. C11 `bool`/`stdint` types. Prefer plain data, static allocation, handles over pointers in our own API.
- Tests: lean. One fast check (well under a second) that guards something tricky; no test framework dependency.

## Agent workflow
- Work on a branch, never merge to `main`. Commit messages end with the Co-Authored-By line given by the harness.
- Stop and ask before big or irreversible choices (dependency strategy, deleting kernel code, scope growth). Every task ends with a short report: what was built, test results, open issues. Be token-efficient: never read big kernel files whole (use grep, wc, build errors).
