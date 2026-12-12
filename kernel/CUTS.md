# Kernel cuts

Dead-code removals applied to the vendored SMLib / SM_API sources. Behaviour is unchanged: `checks/kernel_check.cpp` passes with the same golden values natively and under node.

## Deleted files
- SMLib/src: SmBlendSurface.cpp, SmDirectedSilhouette.cpp, SmFaceGrid.cpp, SmFilletCustomSolver.cpp, SmSLC.cpp
- SMLib/inc: SmBlendSurface.h, SmDirectedSilhouette.h, SmFaceGrid.h, SmFilletCustomSolver.h, SmSLC.h, SmRelationMM.h, SmRelationV.h
- SM_API/src: SmApiPolygons.cpp, SmApiSurfaces.cpp; SM_API/inc: SmApiSurfaces.h

The other 31 files listed as "NOTHING linked" had to stay: dead code that cannot be removed under the safety rules (virtual methods, constructors, destructors, the SM_API entry layer, vtable data) still references them, so the native static-library link fails without them.

## Dead preprocessor blocks removed
`#if 0`, `#if SM_GRAPHICS_CALLBACKS` and `#ifdef NL_DEBUG_CODE` blocks (the `#else` branch is kept). Platform branches are untouched. Files carry a "Modified by SH for libcad" note.

## Round 1 (SM_API entry points) and round 2 (not applied)
- Round 1: deleted every SM_API entry point not called by `checks/kernel_check.cpp` (94 functions; about 6,300 lines), plus SmApiHeal.cpp/.h, SmApiImportExport.cpp/.h and SmApiPolygons.h. SmApiBrepMaterialCensus stays because SmApiBrepRelationship calls it.
- Round 2 (dead classes and functions found by the gc'd web-reach link) was tried with a scripted pass and not committed. A first pass removed about 80,000 lines but did not compile. Live functions reference deleted code in statically dead branches, and about 100 classes are still used as types by live code. Making it build meant keeping back more and more names, and the pass shrank to about 47,000 lines with errors still left. It was reverted. The kernel/ tree is as of round 1.
- To continue: restore dead code in call-graph closure (a kept function keeps everything it references) rather than by error-driven name lists.
