/* Modified by SH for libcad: dead preprocessor blocks removed (see kernel/CUTS.md). */
// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************
FILE NAME: SmTrimmedSurfaces.cpp

PURPOSE: 
    Contains popular, high level "C" type functions that create 
    primitive objects (cube, sphere, etc).

GENERAL NOTES: 
    High level functions may assume some input parameters 
    for ease of use. For maximum flexibility, related functions 
    can be found in SmPrimitiveCreation
**********************************************************************/

#include "StdAfx.h"

#include "SmApiTrimmedSurfaces.h"
#include "SmApiGeneral.h"
#include <SmApiTypes.h>
#include "SmBrep.h"
#include "SmEdge.h"
#include "SmFace.h"
#include "SmSurface.h"
#include "SmTrimmingTools.h"
#include "SmMapPtrToPtr.h"

#if SM_DEBUG_CODE
static const SmVector3d s_kBlack(0, 0, 0);
static const SmVector3d s_kBlue (0, 0, 1);
static const SmVector3d s_kGreen(0, 1, 0);
#endif

/*******************************************************************//**
PURPOSE --- Trim a surface with model space curves  

NOTES ---  Assume all curves are oriented correctly
           The outer loop of curves must be first
           All loops must be head to tail

***********************************************************************/
SmApiStatus SmApiTrimSurfaceWith3dCurves
( 
    SmSurface* pSurface,             ///< [in ]: Surface to trim (consumed)
    const SmTArray<ULONG>& crCurveLoops,   ///< [in ]: Number of curves in each loop
    const SmTArray<SmCurve*>& cr3DCurves,  ///< [in ]: Trimming curves in head to tail order
    SmBrep*& rpResult               ///< [out]: Resulting SmBrep
)
{
    rpResult = NULL;

#if SM_DEBUG_CODE
SmBoolean bDebugMe = FALSE ;
    if( bDebugMe  ) {
        SmApiDraw( pSurface, &s_kBlack, 1, 1 );
        SmApiDraw( cr3DCurves, &s_kGreen, 1, 1 );
    }
#endif

    SmBrep* pBrep = NULL;

    SmBoolean bFirstLoopIsOuterLoop = TRUE;
    SmBoolean bLoopsAreOrientedCorrectly = TRUE;
    SmBoolean bLoopMayCrossASeam = TRUE;

    double dTol = 0.01;

    ULONG lNumCurves = cr3DCurves.GetSize();

    // Require all curves to already be in the right direction
    SmTArray<SmOrientType> sCurveOrientations;
    for( ULONG ii = 0; ii < lNumCurves; ii++ ) {
        sCurveOrientations.Add(SM_OT_SAME); 
    }

    SmTArray<SmPoint3d> loopPoints;

    SmExtent2d domain = pSurface->GetNaturalUVDomain();

    SER( SmTrimmingTools::TrimSurfaceWithModelSpaceCurves( *SmApiGetOrCreateContext(), dTol, crCurveLoops, cr3DCurves, sCurveOrientations, 
        loopPoints, pSurface, domain, SM_OT_SAME, bFirstLoopIsOuterLoop, bLoopsAreOrientedCorrectly, bLoopMayCrossASeam, pBrep ) );


#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pBrep );
#endif

    rpResult = pBrep;

#if SM_DEBUG_CODE
    if( bDebugMe  ) {
        SmApiDraw( rpResult, &s_kBlue, 1, 1 );
    }
#endif


    return( SM_SUCCESS );

} // SmApiTrimSurfaceWith3dCurves


