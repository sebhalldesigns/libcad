// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0


/**********************************************************************
FILE NAME: SmBrep.h

PURPOSE: 
    Contains high level "C" type functions that operate on SmBreps.

GENERAL NOTES: 
    High level functions may assume some input parameters 
    for ease of use. For maximum flexibility, related functions 
    can be found in SmMerge, etc
**********************************************************************/


#ifndef __SmApiBrep_H__
#define __SmApiBrep_H__

#ifndef __SmApiTypes_H__
#include <SmApiTypes.h>
#endif

#include <SmMerge.h>
#include <SmPrimitiveCreation.h>
#include <SmFilletSolver.h>
#include <SmTArray.h>
#include <SmApiTessellationParams.h>

class SmContext;
class SmBrep;
class SmPolyBrep;
class SmEdge;
class SmFace;
class SmVertex;
class SmSurface;
class SmBSplineCurve;
class SmSweepOptions;


SMAPI_EXPORT SmApiStatus SmApiBooleanUnion( 
    SmBrep*  pBrep1,                      ///< [in/out]: Modified in place and returned as rpResult on success;      <br>
                                           ///<           remains allocated but may be modified on failure           <br>
    SmBrep*  pBrep2,                      ///< [in ]: Deleted on success; remains allocated but may be modified      <br>
                                           ///<        on failure                                                     <br>
    SmBrep*& rpResult                    ///< [out]: Aliases pBrep1 on success; NULL on failure                      <br>
);

SMAPI_EXPORT SmApiStatus SmApiBooleanDifference( 
    SmBrep*  pBrep1,                      ///< [in/out]: Modified in place and returned as rpResult on success;      <br>
                                           ///<           remains allocated but may be modified on failure           <br>
    SmBrep*  pBrep2,                      ///< [in ]: Deleted on success; remains allocated but may be modified      <br>
                                           ///<        on failure                                                     <br>
    SmBrep*& rpResult                    ///< [out]: Aliases pBrep1 on success; NULL on failure                      <br>
);

SMAPI_EXPORT SmApiStatus SmApiBooleanIntersection( 
    SmBrep*  pBrep1,                       ///< [in/out]: Modified in place and returned as rpResult on success;      <br>
                                            ///<           remains allocated but may be modified on failure           <br>
    SmBrep*  pBrep2,                       ///< [in ]: Deleted on success; remains allocated but may be modified      <br>
                                            ///<        on failure                                                     <br>
    SmBrep*& rpResult                     ///< [out]: Aliases pBrep1 on success; NULL on failure                      <br>
);

SMAPI_EXPORT SmApiStatus SmApiMergeBreps(                                           
    SmTArray<SmBrep*>& rBreps,              ///< [in/out]: Two or more unique, non-NULL Breps; consumed after validation <br>
    SmBooleanOperationType lOperation,      ///< [in ]: UNION, INTERSECTION, DIFFERENCE, or MERGE                       <br>
    SmBrep*& rpResult                      ///< [out]: Resulting SmBrep; NULL on failure                               <br>
); 

/// Tessellate a brep into a SmPolyBrep mesh using the supplied quality controls.
/// Rejects failed faces unless bAllowPartial is TRUE and pFailures or pReport is supplied.
/// Output errors always fail. The caller owns successful output; errors leave it null.
/// pFailures is cleared on entry and retained on error, using input GetFaces() indices.
SMAPI_EXPORT SmApiStatus SmApiTessellate(
    SmBrep* pBrep,                          ///< [in ]: Pointer to brep
    SmPolyBrep*& rpResult,                  ///< [out]: Resulting SmPolyBrep
    const SmTessellationParams& rParams = SmTessellationParams(), ///< [in ]: Quality controls
    SmBoolean bAllowPartial = FALSE,        ///< [in ]: Retain partial meshes when some faces fail
    SmTArray<SmTessellationFailure>* pFailures = nullptr, ///< [out]: First failure per original face
    SmTessellationReport* pReport = nullptr ///< [out]: Nonfatal output topology diagnostics
);

/// Sample trimmed edges; finite, positive angle in degrees. Brep is unchanged.
/// Replaces flat points, counts and borrowed edges.
/// Missing/failed curves: zero counts and SM_ERR; valid samples are retained.
/// Degenerate curves retain one point.
SMAPI_EXPORT SmApiStatus SmApiTessellateBoundaries(
    SmBrep* pBrep,
    double dAngleTolDeg,
    SmTArray<SmPoint3d>& rPoints,
    SmTArray<ULONG>& rVertexCounts,
    SmTArray<SmEdge*>& rEdges
);

// Family of Sweep Functions
// These all create SmBrep.
// For simple sweep functions that create a single surface, refer to SmSurfaces

/// rCurvesToSweep are copied, not consumed: the caller keeps ownership and the
/// curves are unchanged. The caller owns the new rpResult.
/// The result is built in a new SmBrep with the default tolerance; there is no
/// parameter to set it.
SMAPI_EXPORT SmApiStatus SmApiCreateLinearSweep( 
    const SmTArray<SmCurve*>& rCurvesToSweep,  ///< [in ]: Curves to sweep                                           <br>
    const SmVector3d& rSweepDir,               ///< [in ]: Sweep direction                                           <br>
    double dSweepDist,                   ///< [in ]: Sweep distance                                            <br>
    SmBoolean bCapEnds,                  ///< [in ]: Cap the ends of the result                                <br>
    SmBrep*& rpResult                   ///< [out]: Resulting SmBrep                                          <br>
) ;


/// rCurvesToSweep are copied, not consumed: the caller keeps ownership and the
/// curves are unchanged. The caller owns the new rpResult.
SMAPI_EXPORT SmApiStatus SmApiCreateRotationalSweep( 
    const SmTArray<SmCurve*>& rCurvesToSweep,  ///< [in ]: Curves to sweep                                            <br>
    const SmPoint3d& rBasePt,                  ///< [in ]: Base point of axis                                         <br>
    const SmVector3d& rAxis,                   ///< [in ]: Direction of axis                                          <br>
    double dAngleDeg,                    ///< [in ]: Angle of rotation                                          <br>
    SmBoolean bCapEnds,                  ///< [in ]: Cap the ends of the result                                 <br>
    SmBrep*& rpResult                   ///< [out]: Resulting SmBrep                                           <br>
);

/**
 * Pure producer that sweeps profile boundary curves along a planar path.
 *
 * Simple, coplanar closed profile loops define planar regions by even/odd
 * nesting.  For an open path, BOTH endpoint caps request a nested solid;
 * NONE, START, or END leave a sheet or open shell.  A closed path has no
 * endpoint caps and requests a nested solid when the swept boundary closes.
 * Completed manifold boundaries are classified from the infinite void region
 * inward, alternating bounded material and void regions at each shell.
 * Open profile wires remain sheet geometry.  Tangent-discontinuous path joins
 * use sharp, mitered transitions; this function does not add rounded corners.
 */
SMAPI_EXPORT SmApiStatus SmApiCreateSweepAlongPlanarPath( 
    SmTArray<SmCurve*>& rProfileCurves, ///< [in ]: Coplanar profile boundary curves                         <br>
    SmTArray<SmCurve*>& rPathCurves,    ///< [in ]: Ordered, endpoint-connected curves forming an open or     <br>
                                        ///<        closed planar path                                         <br>
    SmBoolean           bMoveProfile,   ///< [in ]: TRUE anchors the profile bounding-box center to the path  <br>
                                        ///<        start; FALSE anchors the first profile-curve point there   <br>
    int iCapEnds,                       ///< [in ]: 0 = none, 1 = profile/start, 2 = far/path, 3 = both ends; <br>
                                        ///<        ignored for closed paths; other values return             <br>
                                        ///<        SM_ERR_INVALID_INPUT                                      <br>
    SmBrep*& rpResult                  ///< [out]: New SmBrep; inputs unchanged; NULL on failure               <br>
);

// Advanced Sweep Functions

// Advanced Fillet Functions

SMAPI_EXPORT SmApiStatus SmApiFilletEdges(
    SmBrep* pBrep,                        ///< [in/out]: Brep to fillet                                      <br>
    SmTArray<SmEdge*>& rEdges,            ///< [in ]: Edges to fillet                                        <br>
    double dRadius,                       ///< [in ]: Fillet radius                                          <br>
    ULONG lXSectType,                     ///< [in ]: 0=linear, 1=circular, 2=blend curve                    <br>
    ULONG lContinuity,                    ///< [in ]: 1=G1, 2=G2, 3=G3 for blend curves; three-edge corner   <br>
                                          ///<        boundaries guarantee only G1 regardless of this value  <br>
    double dThumbweight                  ///< [in ]: Thumbweight for blend (default 1.0)                    <br>
);

// Advanced Offset / Shell Functions

SMAPI_EXPORT SmApiStatus SmApiShellBrepFull(
    const SmBrep* pBrep,                  ///< [in ]: Brep to shell; left unchanged                          <br>
    double dOffsetDistance,                ///< [in ]: Offset distance                                        <br>
    SmBoolean bDoExtendedOffset,          ///< [in ]: TRUE = extend/intersect convex edges                   <br>
    SmBoolean bDoSelfInt,                 ///< [in ]: TRUE = handle self-intersections                       <br>
    SmBoolean bCreateOffsetSolid,         ///< [in ]: For sheet bodies, TRUE = ruled surfaces between lamina  <br>
                                          ///<        edges; manifold inputs always return Boolean wall volume <br>
    const SmTArray<const SmFace*>& rFacesToShell, ///< [in ]: Faces from pBrep to shell; left unchanged        <br>
    SmBrep*& rpResult                    ///< [out]: New shell, or NULL on failure. Fails with SM_ERR when    <br>
                                          ///<        pBrep is a solid and the shell would not be one        <br>
);

// Advanced Stitching Functions

SMAPI_EXPORT SmApiStatus SmApiStitchIntoSolid(
    SmBrep* pBrep,                        ///< [in/out]: Brep to stitch                                      <br>
    SmBoolean& rbProducesASolid,          ///< [out]: TRUE if result is manifold solid                       <br>
    ULONG& rlStitchedEdges,               ///< [out]: Number of edges stitched                               <br>
    double& rdMaxVertexGap,               ///< [out]: Max vertex gap                                         <br>
    double& rdMaxEdgeGap                 ///< [out]: Max edge gap                                           <br>
);


#endif
