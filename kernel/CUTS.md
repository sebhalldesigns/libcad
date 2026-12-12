# Kernel cuts

Dead-code removals applied to the vendored SMLib / SM_API sources. Behaviour is unchanged: `checks/kernel_check.cpp` passes with the same golden values natively and under node.

## Deleted files
- SMLib/src: SmBlendSurface.cpp, SmDirectedSilhouette.cpp, SmFaceGrid.cpp, SmFilletCustomSolver.cpp, SmSLC.cpp
- SMLib/inc: SmBlendSurface.h, SmDirectedSilhouette.h, SmFaceGrid.h, SmFilletCustomSolver.h, SmSLC.h, SmRelationMM.h, SmRelationV.h
- SM_API/src: SmApiPolygons.cpp, SmApiSurfaces.cpp; SM_API/inc: SmApiSurfaces.h

The other 31 files listed as "NOTHING linked" had to stay: dead code that cannot be removed under the safety rules (virtual methods, constructors, destructors, the SM_API entry layer, vtable data) still references them, so the native static-library link fails without them.

## Dead preprocessor blocks removed
`#if 0`, `#if SM_GRAPHICS_CALLBACKS` and `#ifdef NL_DEBUG_CODE` blocks (the `#else` branch is kept). Platform branches are untouched. Files carry a "Modified by SH for libcad" note.
