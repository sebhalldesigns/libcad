// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************
FILE NAME: SmCurves.cpp

PURPOSE: 
    Contains popular high level "C" type functions that create/modify curves.
    Additional functions exist in SMLib

GENERAL NOTES: 
    High level functions may assume some input parameters 
    for ease of use. For maximum flexibility, related functions 
    can be found in SMLib
**********************************************************************/

#include "StdAfx.h"

#include "SmApiCurves.h"
#include "SmApiGeneral.h"
#include <SmApiTypes.h>
#include <SmAssertArray.h>
#include <SmMapPtrToPtr.h>
#include <SmLine.h>
#include <SmBSplineCurve.h>
#include <SmCurveTypes.h>
#include <SmSurface.h>
#include <SmCircle.h>
#include <SmTrimmingTools.h>
#include <SmMath.h>
#include <SmMessages.h>
#include <cmath>

#if SM_DEBUG_CODE
static const SmVector3d s_kBlack(0, 0, 0);
static const SmVector3d s_kBlue (0, 0, 1);
static const SmVector3d s_kRed  (1, 0, 0);
#endif


/*******************************************************************//**
PURPOSE --- Create a line segment given two points.  

NOTES --- Result is analytical SmLine

***********************************************************************/
SmApiStatus SmApiCreateLineSegment
(
    const SmPoint3d& crStartPt,           ///< [in ]: Start Point
    const SmPoint3d& crEndPt,             ///< [in ]: End Point
    SmLine*&  rpResult                   ///< [out]: Resulting SmLine
)
{

#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE;
    if( bDebugMe  ) {
        SmApiDraw( crStartPt, &s_kRed, 1, 0 );
        SmApiDraw( crEndPt, &s_kRed, 0, 0 );
    }
#endif // SM_DEBUG_CODE

    SmLine* pLine = NULL;
    SmApiStatus status = SmLine::CreateLineSegment(*SmApiGetOrCreateContext(), 3, crStartPt, crEndPt, pLine);
    if( status != SM_SUCCESS )
        return( status );

    rpResult = pLine;

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( rpResult );
#endif // SM_ASSERT_VALID

#if SM_DEBUG_CODE
    if( bDebugMe  ) {
        SmApiDraw( rpResult, &s_kBlue, 1, 1 );
    }
#endif // SM_DEBUG_CODE

    return( SM_SUCCESS );

} // end SmApiCreateLineSegment


/*******************************************************************//**
PURPOSE --- Shared input validation for the SmApiCreateCircle overloads.

NOTES ---   A circle is built in the xy plane centered at crCenterPt with the
            given radius.  Beyond rejecting non-finite inputs, two boundary
            cases must be caught here rather than deep in the kernel (which
            would otherwise return a generic SM_ERR, or worse, a degenerate
            zero-length circle):

              * Radius at or below SM_EFF_ZERO (1e-12): SmCircle::CreateCanonical
                requires radius > SM_EFF_ZERO, so smaller radii are invalid
                input rather than a kernel failure.
              * Large-center / small-radius combinations whose derived extents
                are not representable in double precision, e.g.
                center=(1e18,0,0), radius=1 yields 1e18 + 1 == 1e18, collapsing
                the start point onto the center (radius()==1 but length()==0).

            SM_IS_VALID_DOUBLE accepts the finite range [-1e18, 1e18]
            (SM_BIG_DOUBLE/100); center coordinates and every derived extent
            must lie within it.
***********************************************************************/
// Validates a circle or ellipse: dRadiusX spans the X axis, dRadiusY the Y axis.
static bool SmApiConicInputsValid( const SmPoint3d& crCenterPt, double dRadiusX, double dRadiusY )
{
    if( crCenterPt.IsUndef() )
        return( false );

    // Center coordinates and radius must be valid, in-range doubles.
    if( !SM_IS_VALID_DOUBLE( crCenterPt.x ) ||
        !SM_IS_VALID_DOUBLE( crCenterPt.y ) ||
        !SM_IS_VALID_DOUBLE( crCenterPt.z ) ||
        !SM_IS_VALID_DOUBLE( dRadiusX ) ||
        !SM_IS_VALID_DOUBLE( dRadiusY ) )
        return( false );

    // Explicit minimum radius, matching SmCircle::CreateCanonical.
    if( dRadiusX <= SM_EFF_ZERO || dRadiusY <= SM_EFF_ZERO )
        return( false );

    // Derived extents must be representable and must not collapse onto the
    // center in double precision (which would yield a zero-length circle).
    const double dExtentXHi = crCenterPt.x + dRadiusX;
    const double dExtentXLo = crCenterPt.x - dRadiusX;
    const double dExtentYHi = crCenterPt.y + dRadiusY;
    const double dExtentYLo = crCenterPt.y - dRadiusY;
    if( !SM_IS_VALID_DOUBLE( dExtentXHi ) || !SM_IS_VALID_DOUBLE( dExtentXLo ) ||
        !SM_IS_VALID_DOUBLE( dExtentYHi ) || !SM_IS_VALID_DOUBLE( dExtentYLo ) )
        return( false );
    if( dExtentXHi == crCenterPt.x || dExtentXLo == crCenterPt.x ||
        dExtentYHi == crCenterPt.y || dExtentYLo == crCenterPt.y )
        return( false );

    return( true );
}

static bool SmApiCircleInputsValid( const SmPoint3d& crCenterPt, double dRadius )
{
    return SmApiConicInputsValid( crCenterPt, dRadius, dRadius );
}


/*******************************************************************//**
PURPOSE --- Create a bspline circle.  

NOTES ---   Assume circle is oriented on the x and y plane
            See associated SmCreateCircle for SmCircle
***********************************************************************/
SmApiStatus SmApiCreateCircle
(
    const SmPoint3d& crCenterPt, ///< [in ]: Start Point
    double dRadius,              ///< [in ]: Radius
    SmBSplineCurve*&  rpResult  ///< [out]: Resulting SmBSplineCurve
)
{
    // rpResult is only valid on SM_SUCCESS; guarantee a deterministic null on
    // every failure path.  Reject non-finite/out-of-range center, radius at or
    // below SM_EFF_ZERO, and center/radius combinations whose extents collapse
    // (see SmApiCircleInputsValid) so bad input cannot yield a degenerate circle.
    rpResult = NULL;
    if( !SmApiCircleInputsValid( crCenterPt, dRadius ) )
        return( SM_ERR_INVALID_INPUT );

#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE;
    if( bDebugMe  ) {
        SmApiDraw( crCenterPt, &s_kRed, 1, 0 );
    }
#endif // SM_DEBUG_CODE

    SmVector3d xAxis( 1,0,0 );
    SmVector3d yAxis( 0,1,0 );
    
    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( crCenterPt, xAxis, yAxis );

    SmBSplineCurve* pCircle = NULL;
    SmApiStatus status = SmBSplineCurve::CreateCircleSegment( *SmApiGetOrCreateContext(), 3, sRefFrame, dRadius, 0.0, 360.0, SM_CO_QUADRATIC, pCircle );
    if( status != SM_SUCCESS )
        return( status );

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pCircle );
#endif // SM_ASSERT_VALID

    rpResult = pCircle;

#if SM_DEBUG_CODE
    if( bDebugMe  ) {
        SmApiDraw( rpResult, &s_kBlue, 0, 1 );
    }
#endif // SM_DEBUG_CODE

    return( SM_SUCCESS );

} // end SmApiCreateCircle


/*******************************************************************//**
PURPOSE --- Create an analytic circle.  

NOTES ---   Assume circle is oriented on the x and y plane
            See associated SmCreateCircle for SmBSplineCurve
***********************************************************************/
SmApiStatus SmApiCreateCircle
(
    const SmPoint3d& crCenterPt, ///< [in ]: Start Point
    double dRadius,              ///< [in ]: Radius
    SmCircle*&  rpResult        ///< [out]: Resulting SmCircle
)
{
    // rpResult is only valid on SM_SUCCESS; guarantee a deterministic null on
    // every failure path.  Reject non-finite/out-of-range center, radius at or
    // below SM_EFF_ZERO, and center/radius combinations whose extents collapse
    // (see SmApiCircleInputsValid) so bad input cannot yield a degenerate circle.
    rpResult = NULL;
    if( !SmApiCircleInputsValid( crCenterPt, dRadius ) )
        return( SM_ERR_INVALID_INPUT );

#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE;
    if( bDebugMe ) {
        SmApiDraw( crCenterPt, &s_kRed, 1, 0 );
    }
#endif // SM_DEBUG_CODE

    SmVector3d xAxis( 1,0,0 );
    SmVector3d yAxis( 0,1,0 );
    
    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( crCenterPt, xAxis, yAxis );

    SmCircle* pCircle = NULL;
    SmApiStatus status = SmCircle::CreateCanonical(*SmApiGetOrCreateContext(), sRefFrame, dRadius, pCircle);
    if( status != SM_SUCCESS )
        return( status );

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pCircle );
#endif // SM_ASSERT_VALID

    rpResult = pCircle;

#if SM_DEBUG_CODE
    if( bDebugMe  ) {
        SmApiDraw( rpResult, &s_kBlue, 0, 1 );
    }
#endif // SM_DEBUG_CODE

    return( SM_SUCCESS );

} // end SmApiCreateCircle


/*******************************************************************//**
PURPOSE --- Create an bspline arc.  

NOTES ---   Assume arc is oriented on the x and y plane
            A similar function could create an SmCircle given three points
            A similar function could create an SmCircle with domain interval
***********************************************************************/
SmApiStatus SmApiCreateArc
( 
    const SmPoint3d& rCenterPt,        ///< [in ]: Start Point
    double dRadius,              ///< [in ]: Radius
    double dStartAngleDeg,       ///< [in ]: Start Angle in Degrees
    double dEndAngleDeg,         ///< [in ]: End Angle in Degrees
    SmBSplineCurve*&  rpResult  ///< [out]: Resulting SmBSplineCurve
)     
{

 #if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE;
    if( bDebugMe  ) {
        SmApiDraw( rCenterPt, &s_kRed, 1, 0 );
    }
#endif // SM_DEBUG_CODE
    
    SmVector3d xAxis( 1,0,0 );
    SmVector3d yAxis( 0,1,0 );
    
    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( rCenterPt, xAxis, yAxis );

    SmBSplineCurve* pArc = NULL;
    SmApiStatus status = SmBSplineCurve::CreateCircleSegment( *SmApiGetOrCreateContext(), 3, sRefFrame, dRadius, dStartAngleDeg, dEndAngleDeg, SM_CO_QUADRATIC, pArc );
    if( status != SM_SUCCESS )
        return( status );

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pArc );
#endif // SM_ASSERT_VALID

    rpResult = pArc;

#if SM_DEBUG_CODE
    if( bDebugMe  ) {
        SmApiDraw( rpResult, &s_kBlue, 0, 1 );
    }
#endif // SM_DEBUG_CODE

    return( SM_SUCCESS );

} // end SmApiCreateArc






