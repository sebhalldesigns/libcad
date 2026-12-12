# kernel/

B-rep modelling kernel for libcad. Licensed Apache-2.0 (see `LICENSE` in this folder), unlike the MIT repo root.

Derived from SMLib in NVIDIA's usd-brep (https://github.com/NVIDIA-Omniverse/usd-brep, Apache-2.0), upstream commit 9701dd0cf4b8f4fe379290b3032e9407deb220df.

- `SMLib/` : the kernel (`source/SMLib`, `inc/` + `src/`).
- `SM_API/` : its C-style API layer (`source/SM_API`).

Upstream copyright headers are kept. Upstream files changed by libcad carry a one-line "Modified by SH for libcad" comment near the header. The upstream `premake5.lua` build scripts are not carried over (libcad has its own CMake).

## Modified upstream files

Each carries a "Modified by SH for libcad" comment (all are `LC_STATIC` switches for static-library builds):

- `SMLib/inc/SmTArray.h`: skip the per-translation-unit explicit `SmTArray<T>` instantiation.
- `SMLib/inc/SmTypes.h`: empty `SM_EXPORT` (no `__declspec(dllexport)`).
- `SM_API/inc/SmApiTypes.h`: empty `SMAPI_EXPORT`.
