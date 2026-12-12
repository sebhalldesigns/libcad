// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************
FILE NAME: SmPrimitives.cpp

PURPOSE: 
    Contains popular high level "C" type functions that create 
    primitive objects (cube, sphere, etc).

GENERAL NOTES: 
    High level functions may assume some input parameters 
    for ease of use. For maximum flexibility, related functions 
    can be found in SmPrimitiveCreation
**********************************************************************/

#include "SmTypes.h"
#include "StdAfx.h"

#include "SmApiPrimitives.h"
#include "SmApiGeneral.h"
#include <SmApiTypes.h>
#include "SmBrep.h"
#include "SmCurve.h"
#include "SmPrimitiveCreation.h"
#include <SmLine.h>
#include <SmSurface.h>
#include <SmPlane.h>
#include <SmCone.h>
#include <SmCylinder.h>
#include <SmSphere.h>
#include <SmTorus.h>
#include <SmTol.h>
#include <NL_Nurbsdef.h>    // NL_MAXDEG

/*******************************************************************//**
PURPOSE --- True for a finite dimension (radius, length, height) above zero.
***********************************************************************/
static bool SmApiIsPositiveDim( double dValue )
{
    return SM_IS_VALID_DOUBLE( dValue ) && dValue > SM_EFF_ZERO;
}

/*******************************************************************//**
PURPOSE --- True for a finite, non-zero sphere radius. A negative radius is a
            valid inside-out (reversed parameterization) sphere.
***********************************************************************/
static bool SmApiIsNonZeroRadius( double dRadius )
{
    return SM_IS_VALID_DOUBLE( dRadius ) && smos_Fabs( dRadius ) > SM_EFF_ZERO;
}

/*******************************************************************//**
PURPOSE --- Valid cone dimensions: finite radii that are not negative and
            not both zero, and a positive height.
***********************************************************************/
static bool SmApiConeDimsValid( double dRadiusBase, double dRadiusTop, double dHeight )
{
    if( !SM_IS_VALID_DOUBLE( dRadiusBase ) || !SM_IS_VALID_DOUBLE( dRadiusTop ) )
        return false;
    if( dRadiusBase < 0.0 || dRadiusTop < 0.0 )
        return false;
    if( dRadiusBase <= SM_EFF_ZERO && dRadiusTop <= SM_EFF_ZERO )
        return false;
    return SmApiIsPositiveDim( dHeight );
}

/*******************************************************************//**
PURPOSE --- Validate the public skin-profile structure before any input
            curve is copied or passed to the consuming kernel operation.
***********************************************************************/
static SmApiStatus SmApiValidateSkinPrimitiveInputs
(
    const SmTArray<ULONG>&          rCurvesInEachProfile,
    const SmTArray<const SmCurve*>& r3DCurves,
    ULONG                           lDegree
)
{
    if( rCurvesInEachProfile.GetSize() < 2 || lDegree < 1 || lDegree > 3 )
        return SM_ERR_INVALID_INPUT;

    ULONG lCurveCount = 0;
    for( ULONG ii = 0; ii < rCurvesInEachProfile.GetSize(); ii++ )
    {
        const ULONG lProfileCurveCount = rCurvesInEachProfile[ii];
        if( lProfileCurveCount == 0 || lProfileCurveCount > r3DCurves.GetSize() - lCurveCount )
            return SM_ERR_INVALID_INPUT;
        lCurveCount += lProfileCurveCount;
    }

    if( lCurveCount != r3DCurves.GetSize() )
        return SM_ERR_INVALID_INPUT;

    for( ULONG ii = 0; ii < r3DCurves.GetSize(); ii++ )
        if( r3DCurves[ii] == NULL )
            return SM_ERR_INVALID_INPUT;

    return SM_SUCCESS;
}

/*******************************************************************//**
PURPOSE --- Deep-copy caller-owned skin profiles for the consuming legacy
            SmPrimitiveCreation::CreateSkinPrimitive operation.
***********************************************************************/
static SmApiStatus SmApiCopySkinPrimitiveCurves
(
    const SmContext&                crContext,
    const SmTArray<const SmCurve*>& rInputCurves,
    SmTArray<SmCurve*>&             rCurveCopies
)
{
    rCurveCopies.ReSet();
    for( ULONG ii = 0; ii < rInputCurves.GetSize(); ii++ )
    {
        SmCurve* pCopy = NULL;
        SmStatus eStat = rInputCurves[ii]->Copy( crContext, pCopy );
        if( eStat != SM_SUCCESS )
        {
            delete pCopy;
            return eStat;
        }
        if( pCopy == NULL )
            return SM_ERR_NULL_POINTER;
        rCurveCopies.Add( pCopy );
    }
    return SM_SUCCESS;
}


/*******************************************************************//**
PURPOSE --- Create a six-sided box or cube solid.  

NOTES --- 

***********************************************************************/
SmApiStatus SmApiCreateBox
( 
    const SmVector3d& crOrigin,       ///< [in ]: Position at lower left corner of the solid
    double dLength,             ///< [in ]: Distance along the X axis
    double dWidth,              ///< [in ]: Distance along the Y axis
    double dHeight,             ///< [in ]: Distance along the Z axis
    SmBrep*& rpResult          ///< [out]: Resulting SmBrep
)
{
    rpResult = NULL;
    if( !SmApiIsPositiveDim( dLength ) || !SmApiIsPositiveDim( dWidth ) || !SmApiIsPositiveDim( dHeight ) )
        return( SM_ERR_INVALID_INPUT );

    SmVector3d sXaxis(1.0,0.0,0.0);
    SmVector3d sYaxis(0.0,1.0,0.0);
    
    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( crOrigin, sXaxis, sYaxis );

    rpResult = NULL;
    SmBrep* pBrep = new (*SmApiGetOrCreateContext()) SmBrep();
    SmObjDelete sBrepCleanup( pBrep );

    SmPrimitiveCreation sPC(pBrep->GetInfiniteRegion());
    SER( sPC.CreateBox( dLength, dWidth, dHeight, sRefFrame ) );

    sBrepCleanup.Clear();
    rpResult = pBrep;

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID(pBrep);
#endif


#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE ;
    if( bDebugMe  ) {
        SmApiDraw( pBrep, NULL, 1, 1 );
    }
#endif


    return( SM_SUCCESS );

} // SmApiCreateBox


/*******************************************************************//**
PURPOSE --- Create a solid sphere with poles.  

NOTES --- 

***********************************************************************/   
SmApiStatus SmApiCreateSphere
( 
    const SmVector3d& crOrigin,      ///< [in ]: Center of sphere
    double dRadius,            ///< [in ]: Distance radius of sphere
    SmBrep*& rpResult         ///< [out]: Resulting SmBrep
)
{
    rpResult = NULL;
    if( !SmApiIsNonZeroRadius( dRadius ) )
        return( SM_ERR_INVALID_INPUT );

    SmVector3d sXaxis(1.0,0.0,0.0);
    SmVector3d sYaxis(0.0,1.0,0.0);
    
    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( crOrigin, sXaxis, sYaxis );

    SmBrep* pBrep = new (*SmApiGetOrCreateContext()) SmBrep();
    SmObjDelete sBrepCleanup( pBrep );

    SmPrimitiveCreation sPC(pBrep->GetInfiniteRegion());
    SER( sPC.CreateSphere( dRadius, 0.0, 360.0, sRefFrame ) );

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pBrep );
#endif

    sBrepCleanup.Clear();
    rpResult = pBrep;

#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE ;
    if( bDebugMe  ) {
        SmApiDraw( rpResult, NULL, 1, 1 );
    }
#endif


    return( SM_SUCCESS );

} // SmApiCreateSphere

/*******************************************************************//**
PURPOSE --- Create a solid cylinder  

NOTES --- 

***********************************************************************/   
SmApiStatus SmApiCreateCylinder
( 
    const SmVector3d& crOrigin,        ///< [in ]: Position of center of base
    double dRadius,              ///< [in ]: Radius
    double dHeight,              ///< [in ]: Distance bewteen base and top
    SmBrep*& rpResult           ///< [out]: Resulting SmBrep
)
{
    rpResult = NULL;
    if( !SmApiIsPositiveDim( dRadius ) || !SmApiIsPositiveDim( dHeight ) )
        return( SM_ERR_INVALID_INPUT );

    SmVector3d sXaxis(1.0,0.0,0.0);
    SmVector3d sYaxis(0.0,1.0,0.0);

    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( crOrigin, sXaxis, sYaxis );

    SmBrep* pBrep = new (*SmApiGetOrCreateContext()) SmBrep();
    SmObjDelete sBrepCleanup( pBrep );

    SmPrimitiveCreation sPC(pBrep->GetInfiniteRegion());
    SER( sPC.CreateCylinder( dHeight, dRadius, sRefFrame ) );

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pBrep );
#endif

    sBrepCleanup.Clear();
    rpResult = pBrep;
    return( SM_SUCCESS );

} // SmApiCreateCylinder

/*******************************************************************//**
PURPOSE --- Create a cylinder surface

NOTES ---   Caps not created

***********************************************************************/   
SmApiStatus SmApiCreateCylinder
( 
    const SmVector3d& crOrigin,        ///< [in ]: Position of center of base
    double dRadius,              ///< [in ]: Radius
    double dHeight,              ///< [in ]: Distance bewteen base and top
    SmSurface*& rpResult        ///< [out]: Resulting Cylinder 
)
{
    rpResult = NULL;
    if( !SmApiIsPositiveDim( dRadius ) || !SmApiIsPositiveDim( dHeight ) )
        return( SM_ERR_INVALID_INPUT );

    SmVector3d sXaxis(1.0,0.0,0.0);
    SmVector3d sYaxis(0.0,1.0,0.0);
    
    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( crOrigin, sXaxis, sYaxis );

    SmCylinder* pCylinder = NULL;
    long status = SmCylinder::CreateCanonical(*SmApiGetOrCreateContext(), sRefFrame, dRadius, pCylinder); 

    if( status != SM_SUCCESS || pCylinder == NULL ) {
        delete pCylinder;
        rpResult = NULL;
        return ( status != SM_SUCCESS ) ? status : SM_ERR;
    }

    SmExtent2d sExtent;
    sExtent.SetMinMax( 0, 0, 360.0, dHeight );
    status = pCylinder->AdjustSTEPUVDomain( sExtent );
    if( status != SM_SUCCESS ) {
        delete pCylinder;
        rpResult = NULL;
        return status;
    }

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pCylinder );
#endif

    rpResult = pCylinder;

#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE ;
    if( bDebugMe  ) {
        SmApiDraw( rpResult, NULL, 1, 1 );
    }
#endif


    return( SM_SUCCESS );

} // SmApiCreateCylinder

/*******************************************************************//**
PURPOSE --- Create a solid cone  

NOTES --- 

***********************************************************************/   
SmApiStatus SmApiCreateCone
( 
    const SmVector3d& crOrigin,        ///< [in ]: Position of center of base
    double dRadiusBase,          ///< [in ]: Radius of base
    double dRadiusTop,           ///< [in ]: Radius of top
    double dHeight,              ///< [in ]: Distance bewteen base and top
    SmBrep*& rpResult           ///< [out]: Resulting SmBrep
)
{
    rpResult = NULL;
    if( !SmApiConeDimsValid( dRadiusBase, dRadiusTop, dHeight ) )
        return( SM_ERR_INVALID_INPUT );

    SmVector3d sXaxis(1.0,0.0,0.0);
    SmVector3d sYaxis(0.0,1.0,0.0);
    
    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( crOrigin, sXaxis, sYaxis );

    SmBrep* pBrep = new (*SmApiGetOrCreateContext()) SmBrep();
    SmObjDelete sBrepCleanup( pBrep );

    SmPrimitiveCreation sPC(pBrep->GetInfiniteRegion());
    SER( sPC.CreateCone( dHeight, dRadiusBase, dRadiusTop, 0.0, 360.0, sRefFrame ) );
    // CreateCone leaves edit mode on, in which face caches ignore the trim loops
    pBrep->m_bEditingEnabled = FALSE;

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pBrep );
#endif

    sBrepCleanup.Clear();
    rpResult = pBrep;

#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE ;
    if( bDebugMe  ) {
        SmApiDraw( rpResult, NULL, 1, 1 );
    }
#endif


    return( SM_SUCCESS );

} // SmApiCreateCone

/*******************************************************************//**
PURPOSE --- Create a cone surface

NOTES --- 

***********************************************************************/   
SmApiStatus SmApiCreateCone
( 
    const SmVector3d& crOrigin,      ///< [in ]: Position of center of base
    double dRadiusBase,        ///< [in ]: Radius at base
    double dRadiusTop,         ///< [in ]: Radius at top (for truncated cones)
    double dHeight,            ///< [in ]: Height
    SmSurface*& rpResult      ///< [out]: Resulting SmCone
)
{
    rpResult = NULL;
    if( !SmApiConeDimsValid( dRadiusBase, dRadiusTop, dHeight ) )
        return( SM_ERR_INVALID_INPUT );

    SmVector3d sXaxis(1.0,0.0,0.0);
    SmVector3d sYaxis(0.0,1.0,0.0);
    
    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( crOrigin, sXaxis, sYaxis );

    SmCone* pCone = NULL;
    long status = SmCone::CreateCanonical(*SmApiGetOrCreateContext(), sRefFrame, dRadiusBase, dRadiusTop, dHeight, pCone); 

    if( status != SM_SUCCESS || pCone == NULL ) {
        delete pCone;
        rpResult = NULL;
        return ( status != SM_SUCCESS ) ? status : SM_ERR;
    }

    SmExtent2d sExtent;
    sExtent.SetMinMax( 0, 0, 360.0, dHeight );
    status = pCone->AdjustSTEPUVDomain( sExtent );
    if( status != SM_SUCCESS ) {
        delete pCone;
        rpResult = NULL;
        return status;
    }

    rpResult = pCone;

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( rpResult );
#endif

#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE;
    if( bDebugMe  ) {
        SmApiDraw( rpResult, NULL, 1, 1 );
    }
#endif


    return( SM_SUCCESS );

} // SmApiCreateCone

/*******************************************************************//**
PURPOSE --- Create a solid torus   

NOTES ---

***********************************************************************/   
SmApiStatus SmApiCreateTorus 
(
    const SmVector3d& crOrigin,        ///< [in ]: Position of center of torus
    double dRadiusMajor,         ///< [in ]: Major Radius
    double dRadiusMinor,         ///< [in ]: Minor Radius
    SmBrep*& rpResult           ///< [out]: Resulting SmBrep
)
{
    rpResult = NULL;
    SmVector3d sXaxis(1.0,0.0,0.0);
    SmVector3d sYaxis(0.0,1.0,0.0);
    
    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( crOrigin, sXaxis, sYaxis );

    SmBrep* pBrep = new (*SmApiGetOrCreateContext()) SmBrep();
    SmObjDelete sBrepCleanup( pBrep );

    SmPrimitiveCreation sPC(pBrep->GetInfiniteRegion());
    SER( sPC.CreateTorus( dRadiusMajor, dRadiusMinor, 0.0, 360.0, sRefFrame ) );

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pBrep );
#endif

    sBrepCleanup.Clear();
    rpResult = pBrep;

#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE;
    if( bDebugMe  ) {
        SmApiDraw( rpResult, NULL, 1, 1 );
    }
#endif


    return( SM_SUCCESS );

} // SmApiCreateTorus

/*******************************************************************//**
PURPOSE --- Create a surface torus   

NOTES --- 

***********************************************************************/   
SmApiStatus SmApiCreateTorus 
(
    const SmVector3d& crOrigin,        ///< [in ]: Position of center of torus
    double dRadiusMajor,         ///< [in ]: Major Radius
    double dRadiusMinor,         ///< [in ]: Minor Radius
    SmSurface*& rpResult        ///< [out]: Resulting SmTorus
)
{
    SmVector3d sXaxis(1.0,0.0,0.0);
    SmVector3d sYaxis(0.0,1.0,0.0);
    
    SmAxis2Placement sRefFrame;
    sRefFrame.SetCanonical( crOrigin, sXaxis, sYaxis );

    SmTorus* pTorus = NULL;
    SmApiStatus status = SmTorus::CreateCanonical(*SmApiGetOrCreateContext(), sRefFrame, dRadiusMajor, dRadiusMinor, pTorus);
    if( status != SM_SUCCESS || pTorus == NULL ) {
        delete pTorus;
        rpResult = NULL;
        return ( status != SM_SUCCESS ) ? status : SM_ERR;
    }

    rpResult = pTorus;

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( rpResult );
#endif

#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE;
    if( bDebugMe  ) {
        SmApiDraw( rpResult, NULL, 1, 1 );
    }
#endif


    return( status );

} // SmApiCreateTorus
