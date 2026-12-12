# libcad

CAD as a library: a lightweight geometry library (B-rep kernel, sketch solver, STEP/DXF/STL I/O, tessellation, mass properties) behind a plain C API, built to be linked by apps such as isopad. It has no dependency on any UI toolkit. Currently the B-rep kernel is vendored and building; the rest is to come.

## Build

```
cmake --preset win-clangcl && cmake --build --preset win-clangcl   # Windows, clang-cl (MSVC ABI) + Ninja
cmake --preset web         && cmake --build --preset web           # Emscripten (emsdk via -DLC_EMSDK, $EMSDK or ~/emsdk)
build/win-clangcl/kernel_check.exe                                 # regression check (native)
node build/web/kernel_check.js                                     # same check under wasm
```

The kernel is a static library target `lc_kernel` (also usable via `add_subdirectory`).

## Licence

Root: MIT. `kernel/`: Apache-2.0, derived from SMLib in NVIDIA's usd-brep (https://github.com/NVIDIA-Omniverse/usd-brep, Apache-2.0); see `kernel/README.md`.
