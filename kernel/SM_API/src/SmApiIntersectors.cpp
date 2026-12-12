// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************
FILE NAME: SmIntersectors.cpp

PURPOSE: 
    Contains popular high level "C" type functions that intersect two objects.

GENERAL NOTES: 
    High level functions may assume some input parameters 
    for ease of use. For maximum flexibility, related functions 
    can be found in SMLib
**********************************************************************/

#include "StdAfx.h"

#include "SmApiIntersectors.h"
#include "SmApiGeneral.h"
#include <SmApiTypes.h>
#include <SmCurve.h>
#include <SmSurface.h>
#include <SmFace.h>
#include <SmBrep.h>
#include <SmTol.h>
#include <SmPointClass.h>

#if SM_DEBUG_CODE
static const SmVector3d s_kBlack(0, 0, 0);
static const SmVector3d s_kBlue (0, 0, 1);
static const SmVector3d s_kGreen(0, 1, 0);
static const SmVector3d s_kRed  (1, 0, 0);
#endif

/*******************************************************************//**
PURPOSE --- Intersect a brep with a plane  

USAGE NOTES --- The result is an array of section curves

***********************************************************************/
SmApiStatus SmApiIntersectBrepWithPlane
(
    SmBrep*  pBrep,                         ///< [in ]: Pointer to brep
    const SmVector3d& rPlanePt,             ///< [in ]: Point to define position of plane
    const SmVector3d& rPlaneNormal,         ///< [in ]: Normal to define direction of plane
    SmTArray<SmCurve*>& rSectionCurves     ///< [out]: Resulting section curves
)
{
#if SM_DEBUG_CODE
  SmBoolean bDebugMe = FALSE;
  if(bDebugMe)
  {
    SmApiDraw( pBrep, NULL, 1, 1 );
  }
#endif

  if( pBrep == NULL )
    return( SM_ERR_INVALID_INPUT );

  const SmContext* pContext = SmApiGetOrCreateContext();

  SmVector3d sPlaneNormal = rPlaneNormal;
  if( sPlaneNormal.Unitize() != SM_SUCCESS )
    return( SM_ERR_INVALID_INPUT );

  // The kernel resets the array it is given, so collect into a local one and
  // append, keeping any curves already in the caller's array.
  SmTArray<SmCurve*> sSectionCurves;
  SmStatus stat = pBrep->CreatePlanarSectionCurves( *pContext, rPlanePt, sPlaneNormal, NULL, NULL, &sSectionCurves, NULL, NULL, false );
  if( stat != SM_SUCCESS )
    return( stat );
  for( ULONG ii = 0; ii < sSectionCurves.GetSize(); ii++ )
    rSectionCurves.Add( sSectionCurves[ii] );

#ifdef SM_ASSERT_VALID
  for(ULONG ii = 0; ii < rSectionCurves.GetSize(); ii++)
    SM_ASSERT_VALID( rSectionCurves[ii] );
#endif

#if SM_DEBUG_CODE
  if(bDebugMe)
  {
    SmApiDraw( rSectionCurves, &s_kBlue, 0, 0 );
  }
#endif


  return(SM_SUCCESS);

} // End SmApiIntersectBrepWithPlane

/*******************************************************************//**
PURPOSE --- Append the intersections of a curve with a surface, optionally
            restricted to a trimmed face.

NOTES ---   With pOptFace, hits whose surface UV lies outside the face's trim
            loops (holes, trimmed-away regions) are dropped; overlap ranges are
            classified at their UV midpoint.  With bSkipDuplicates, a point
            within dTol of one already appended by this call is skipped, so a
            curve crossing a shared edge is reported once; likewise an overlap
            whose ends match one already appended (a curve lying along a shared
            edge).
***********************************************************************/
static SmStatus sm_HasOwnCurveWithEnds
(
    const SmTArray<SmCurve*>& crCurves,
    ULONG                     lFirstOwnCurve,
    const SmPoint3d&          crStart,
    const SmPoint3d&          crEnd,
    double                    dTol,
    SmBoolean&                rbFound
)
{
    rbFound = FALSE;
    for( ULONG ii = lFirstOwnCurve; ii < crCurves.GetSize(); ii++ )
    {
        SmExtent1d sIvl = crCurves[ii]->GetNaturalInterval();
        SmPoint3d sStart, sEnd;
        SER( crCurves[ii]->EvaluatePoint( sIvl.GetMin(), sStart ) );
        SER( crCurves[ii]->EvaluatePoint( sIvl.GetMax(), sEnd ) );
        if(    ( sStart.DistanceBetween( crStart ) <= dTol && sEnd.DistanceBetween( crEnd ) <= dTol )
            || ( sStart.DistanceBetween( crEnd ) <= dTol && sEnd.DistanceBetween( crStart ) <= dTol ) )
        {
            rbFound = TRUE;
            break;
        }
    }
    return SM_SUCCESS;
}

// Remove only this call's outputs; preserve caller-owned entries on failure.
static void sm_RestoreCurveSurfaceHits
(
    SmTArray<SmCurve*>&  rCurves,
    SmTArray<SmPoint3d>& rPoints,
    ULONG                lFirstOwnCurve,
    ULONG                lFirstOwnPoint
)
{
    for( ULONG ii = lFirstOwnCurve; ii < rCurves.GetSize(); ++ii )
        delete rCurves[ii];
    rCurves.SetSize(lFirstOwnCurve);
    rPoints.SetSize(lFirstOwnPoint);
}

static SmStatus sm_AppendCurveSurfaceHits
(
    const SmContext&     crContext,
    SmCurve*             pCurve,
    SmSurface*           pSurface,
    const SmExtent2d&    crUVDomain,
    SmFace*              pOptFace,
    double               dTol,
    SmBoolean            bSkipDuplicates,
    ULONG                lFirstOwnCurve,
    ULONG                lFirstOwnPoint,
    SmTArray<SmCurve*>&  rCurves,
    SmTArray<SmPoint3d>& rPoints
)
{
    SmSolutionArray sSolutions;
    SmStatus stat = pSurface->GlobalCurveIntersect(
        crUVDomain, *pCurve, pCurve->GetNaturalInterval(), dTol, sSolutions );
    if( stat != SM_SUCCESS )
        return stat;

    SmPoint3d sPt;
    for( ULONG ii = 0; ii < sSolutions.GetSize(); ii++ )
    {
        SmSolution& rSol = sSolutions[ii];
        SmBoolean bRange = ( rSol.m_eSolutionType == SM_ST_RANGE_OF_VALUES );

        if( pOptFace )
        {
            SmPoint2d sUV( rSol.m_vStart[1], rSol.m_vStart[2] );
            if( bRange )
                sUV = SmPoint2d( 0.5 * ( rSol.m_vStart[1] + rSol.m_vEnd[1] ),
                                 0.5 * ( rSol.m_vStart[2] + rSol.m_vEnd[2] ) );
            SmPointClassification sPC;
            SmStatus classStat = pOptFace->PointClassify(
                sUV, SmTol::GetZoneTol3d( pOptFace ), FALSE, TRUE, sPC );
            if( classStat != SM_SUCCESS )
                return classStat;
            if( sPC.GetPointClass() == SM_PC_UNKNOWN )
                continue;
        }

        if( bRange )
        {
            if( bSkipDuplicates )
            {
                SmPoint3d sStart, sEnd;
                SER( pCurve->EvaluatePoint( rSol.m_vStart[0], sStart ) );
                SER( pCurve->EvaluatePoint( rSol.m_vEnd[0], sEnd ) );
                SmBoolean bDuplicate = FALSE;
                SER( sm_HasOwnCurveWithEnds( rCurves, lFirstOwnCurve, sStart, sEnd, dTol, bDuplicate ) );
                if( bDuplicate )
                    continue;
            }

            SmCurve* pTrimmedCurve = NULL;
            SmStatus copyStat = pCurve->Copy( crContext, pTrimmedCurve );
            if( copyStat != SM_SUCCESS || pTrimmedCurve == NULL )
            {
                delete pTrimmedCurve;
                return copyStat != SM_SUCCESS ? copyStat : SM_ERR;
            }
            SmExtent1d sIvl( rSol.m_vStart[0], rSol.m_vEnd[0] );
            SmStatus trimStat = pTrimmedCurve->Trim( sIvl );
            if( trimStat != SM_SUCCESS )
            {
                delete pTrimmedCurve;
                return trimStat;
            }
            rCurves.Add( pTrimmedCurve );
            continue;
        }

        SER( pCurve->EvaluatePoint( rSol.m_vStart[0], sPt ) );
        SmBoolean bDuplicate = FALSE;
        if( bSkipDuplicates )
            for( ULONG jj = lFirstOwnPoint; jj < rPoints.GetSize() && !bDuplicate; jj++ )
                bDuplicate = ( rPoints[jj].DistanceBetween( sPt ) <= dTol );
        if( !bDuplicate )
            rPoints.Add( sPt );
    }
    return SM_SUCCESS;
}
