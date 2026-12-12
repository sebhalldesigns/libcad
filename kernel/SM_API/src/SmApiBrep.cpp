// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************
FILE NAME: SmApiBrep.cpp

PURPOSE:
    Contains popular high level "C" type functions that operate on SmBreps.
    Additional functions exist in SMLib

**********************************************************************/

#include "StdAfx.h"

#include "SmApiBrep.h"
#include "SmApiGeneral.h"

#include <SmBrepCutting.h>
#include <SmCopyBrepMap.h>
#include "SmTess.h"
#include "SmHCR.h"
#include <SmMapPtrToPtr.h>
#include <SmTopologySweep.h>
#include <SmTransSweepGeometry.h>
#include <SmRotationalSweepGeometry.h>
#include <SmFilletExecutive.h>
#include <SmFilletStandardSolver.h>
#include <SmOffsetExecutive.h>
#include <SmStitch.h>
#include <SmTol.h>

#if SM_DEBUG_CODE
static const SmVector3d s_kBlack(0, 0, 0);
static const SmVector3d s_kBlue (0, 0, 1);
static const SmVector3d s_kGreen(0, 1, 0);
static const SmVector3d s_kRed  (1, 0, 0);
#endif

/*******************************************************************//**
PURPOSE --- Add zero-initialized slots for caller-owned curve outputs.

NOTES --- SmTArray::SetSize clears existing pointers if allocation fails.
          Allocate a replacement first, then transfer its buffer without
          another allocation. On failure the caller's array is unchanged.
***********************************************************************/
static SmApiStatus SmApiAddCurveOutputSlots
(
    SmTArray<SmCurve*>& rCurves,          ///< [in/out]: Existing outputs followed by new NULL slots
    ULONG               lAdditional      ///< [in ]: Number of slots to add
)
{
    const ULONG lOldSize = rCurves.GetSize();
    if( lAdditional == 0 )
        return SM_SUCCESS;
    if( lAdditional >= SM_BIG_ULONG - lOldSize )
        return SM_ERR_OUT_OF_MEMORY;
    const ULONG lNewSize = lOldSize + lAdditional;
    if( lNewSize <= rCurves.GetDataSize() )
    {
        rCurves.SetSize(lNewSize); // Already allocated; cannot fail to grow.
        return SM_SUCCESS;
    }

    SmTArray<SmCurve*> sGrown;
    if( sGrown.SetSize(lNewSize) >= SM_BIG_ULONG )
        return SM_ERR_OUT_OF_MEMORY;
    for( ULONG ii = 0; ii < lOldSize; ++ii )
        sGrown[ii] = rCurves[ii];

    // SetArray releases only owned storage, never the curves or borrowed
    // storage. The destination takes ownership of the replacement buffer.
    rCurves.SetArray(sGrown.GetDataSize(), sGrown.GetDataArray(), lNewSize);
    rCurves.SetIsBorrowed(FALSE);
    sGrown.SetIsBorrowed(TRUE);
    return SM_SUCCESS;
}

/*******************************************************************//**
PURPOSE --- Deep-copy caller-supplied profile curves into context-owned
            copies for the sweep / revolution wrappers below.

NOTES --- The sweep / revolution kernel paths
          (SmPrimitiveCreation::CreateLinearSweep, CreateRotationalSweep,
          and CreateTaperExtrude) consume - and sometimes delete - the
          SmCurve objects handed to them, stripping the internal NURB out
          of analytic inputs.  The public API and the Python bindings
          layered on top of it promise the caller's curves survive the
          call unchanged, so every consuming wrapper sweeps copies rather
          than the originals.  The copies are owned by the modeling
          context and are consumed / freed by the kernel.
***********************************************************************/
static SmApiStatus SmApiCopyCurvesForConsumingSweep
(
    const SmContext&          crContext,     ///< [in ]: Context that owns the copies
    const SmTArray<SmCurve*>& rInputCurves,  ///< [in ]: Caller-owned curves (left unchanged)
    SmTArray<SmCurve*>&       rCurveCopies   ///< [out]: Context-owned copies for the kernel to consume
)
{
    rCurveCopies.RemoveAll();
    for( ULONG ii = 0; ii < rInputCurves.GetSize(); ii++ )
    {
        SmCurve* pInput = rInputCurves[ii];
        SmCurve* pCopy = NULL;
        SmStatus stat = SM_ERR_INVALID_INPUT;
        if( pInput != NULL )
        {
            stat = pInput->Copy( crContext, pCopy );
            if( stat == SM_SUCCESS && pCopy == NULL )
                stat = SM_ERR;
        }
        if( stat != SM_SUCCESS )
        {
            for( ULONG jj = 0; jj < rCurveCopies.GetSize(); jj++ )
                delete rCurveCopies[jj];
            rCurveCopies.RemoveAll();
            return stat;
        }

        rCurveCopies.Add( pCopy );
    }
    return SM_SUCCESS;
}

/*******************************************************************//**
PURPOSE --- Validate a public N-ary Boolean input list without consuming it.
***********************************************************************/
static SmBoolean SmApiMergeBrepsInputsAreValid
(
    const SmTArray<SmBrep*>& rBreps
)
{
    if( rBreps.GetSize() < 2 )
        return FALSE;

    for( ULONG ii = 0; ii < rBreps.GetSize(); ii++ )
    {
        if( rBreps[ii] == NULL )
            return FALSE;

        for( ULONG jj = 0; jj < ii; jj++ )
            if( rBreps[ii] == rBreps[jj] )
                return FALSE;
    }

    return TRUE;
}

/*******************************************************************//**
PURPOSE --- Map the public Boolean enum to SmMerge::merge_breps' legacy
            zero-based operation selector.
***********************************************************************/
static SmBoolean SmApiMergeBrepsKernelOperation
(
    SmBooleanOperationType eOperation,
    ULONG&                  rlKernelOperation
)
{
    switch( eOperation )
    {
        case SM_BO_UNION:
            rlKernelOperation = 0;
            return TRUE;
        case SM_BO_INTERSECTION:
            rlKernelOperation = 1;
            return TRUE;
        case SM_BO_DIFFERENCE:
            rlKernelOperation = 2;
            return TRUE;
        case SM_BO_MERGE:
            rlKernelOperation = 3;
            return TRUE;
        default:
            return FALSE;
    }
}

/*******************************************************************//**
PURPOSE --- Validate the operands of a two-Brep Boolean before the kernel
            modifies or deletes either of them.

NOTES ---   The kernel modifies pBrep1 in place and deletes pBrep2, so the
            same Brep cannot be both operands. SM_BO_EXTRACT_SEPARATE has no
            single result: the kernel deletes both inputs and leaves the
            pieces in SmMerge members that nothing frees.
***********************************************************************/
static SmApiStatus SmApiValidateBooleanOperands
(
    SmBrep*                pBrep1,     ///< [in ]: Primary operand
    SmBrep*                pBrep2,     ///< [in ]: Second operand
    SmBooleanOperationType eOperation, ///< [in ]: Requested operation
    SmBrep*&               rpResult    ///< [out]: Cleared
)
{
    rpResult = NULL;
    if( pBrep1 == NULL || pBrep2 == NULL || pBrep1 == pBrep2 )
        return SM_ERR_INVALID_INPUT;
    if( eOperation == SM_BO_EXTRACT_SEPARATE )
        return SM_ERR_INVALID_INPUT;
    return SM_SUCCESS;
}

/*******************************************************************//**
PURPOSE --- Boolean Union two objects.  

USAGE NOTES --- 

***********************************************************************/
SmApiStatus SmApiBooleanUnion
(
    SmBrep*  pBrep1,                  ///< [in ]: Pointer to primary brep
    SmBrep*  pBrep2,                  ///< [in ]: Pointer to second brep
    SmBrep*& rpResult                ///< [out]: Resulting SmBrep
)
{
    SER( SmApiValidateBooleanOperands( pBrep1, pBrep2, SM_BO_UNION, rpResult ) );

#if SM_DEBUG_CODE
  SmBoolean bDebugMe = FALSE;
  if(bDebugMe)
  {
    SmApiDraw( pBrep1, &s_kBlue, 0, 1 );
    SmApiDraw( pBrep2, &s_kGreen, 0, 1 );
  }
#endif // SM_DEBUG_CODE

  const SmContext* pContext = SmApiGetOrCreateContext();

  SmMerge sMerge( *pContext, pBrep1, pBrep2 );

  if(pBrep1->IsManifoldSolid() && pBrep2->IsManifoldSolid())
  {
    SER( sMerge.ManifoldBoolean( SM_BO_UNION, rpResult ) );
  }
  else
  {
    SER( sMerge.NonManifoldBoolean( SM_BO_UNION, rpResult ) );
  }


#ifdef SM_ASSERT_VALID
  SM_ASSERT_VALID( rpResult );
#endif // SM_ASSERT_VALID

#if SM_DEBUG_CODE
  if(bDebugMe)
  {
    SmApiDraw( rpResult, &s_kRed, 1, 1 );
  }
#endif // SM_DEBUG_CODE 


  return(SM_SUCCESS);

} // End SmApiBooleanUnion

/*******************************************************************//**
PURPOSE --- Boolean Union two objects.  

USAGE NOTES --- 

***********************************************************************/
SmApiStatus SmApiBooleanDifference
(
    SmBrep*  pBrep1,                  ///< [in ]: Pointer to primary brep
    SmBrep*  pBrep2,                  ///< [in ]: Pointer to second brep
    SmBrep*& rpResult                ///< [out]: Resulting SmBrep
)
{
    SER( SmApiValidateBooleanOperands( pBrep1, pBrep2, SM_BO_DIFFERENCE, rpResult ) );

#if SM_DEBUG_CODE
  SmBoolean bDebugMe = FALSE;
  if(bDebugMe)
  {
    SmApiDraw( pBrep1, &s_kBlue, 0, 1 );
    SmApiDraw( pBrep2, &s_kGreen, 0, 1 );
  }
#endif // SM_DEBUG_CODE 

  const SmContext* pContext = SmApiGetOrCreateContext();

  SmMerge sMerge( *pContext, pBrep1, pBrep2 );

  if(pBrep1->IsManifoldSolid() && pBrep2->IsManifoldSolid())
  {
    SER( sMerge.ManifoldBoolean( SM_BO_DIFFERENCE, rpResult ) );
  }
  else
  {
    SER( sMerge.NonManifoldBoolean( SM_BO_DIFFERENCE, rpResult ) );
  }


#ifdef SM_ASSERT_VALID
  SM_ASSERT_VALID( rpResult );
#endif // SM_ASSERT_VALID

#if SM_DEBUG_CODE
  if(bDebugMe)
  {
    SmApiDraw( rpResult, &s_kRed, 1, 1 );
  }
#endif // SM_DEBUG_CODE


  return(SM_SUCCESS);

} // End SmApiBooleanDifference

/*******************************************************************//**
PURPOSE --- Boolean Intersection two objects.  

USAGE NOTES --- 

***********************************************************************/
SmApiStatus SmApiBooleanIntersection
(
    SmBrep*  pBrep1,                  ///< [in ]: Pointer to primary brep
    SmBrep*  pBrep2,                  ///< [in ]: Pointer to second brep
    SmBrep*& rpResult                ///< [out]: Resulting SmBrep
)
{
    SER( SmApiValidateBooleanOperands( pBrep1, pBrep2, SM_BO_INTERSECTION, rpResult ) );

#if SM_DEBUG_CODE
  SmBoolean bDebugMe = FALSE;
  if(bDebugMe)
  {
    SmApiDraw( pBrep1, &s_kBlue, 0, 1 );
    SmApiDraw( pBrep2, &s_kGreen, 0, 1 );
  }
#endif // SM_DEBUG_CODE

  const SmContext* pContext = SmApiGetOrCreateContext();

  SmMerge sMerge( *pContext, pBrep1, pBrep2 );

  if(pBrep1->IsManifoldSolid() && pBrep2->IsManifoldSolid())
  {
    SER( sMerge.ManifoldBoolean( SM_BO_INTERSECTION, rpResult ) );
  }
  else
  {
    SER( sMerge.NonManifoldBoolean( SM_BO_INTERSECTION, rpResult ) );
  }


#ifdef SM_ASSERT_VALID
  SM_ASSERT_VALID( rpResult );
#endif // SM_ASSERT_VALID

#if SM_DEBUG_CODE
  if(bDebugMe)
  {
    SmApiDraw( rpResult, &s_kRed, 1, 1 );
  }
#endif // SM_DEBUG_CODE


  return(SM_SUCCESS);

} // End SmApiBooleanIntersection


/*******************************************************************//**
PURPOSE --- Apply one Boolean operation across a list of at least two Breps.

USAGE NOTES --- Inputs are consumed only after validation succeeds.

***********************************************************************/
SmApiStatus SmApiMergeBreps
(
    SmTArray<SmBrep*>& rBreps,         ///< [in/out]: Input Breps; consumed after validation
    SmBooleanOperationType lOperation, ///< [in ]: UNION, INTERSECTION, DIFFERENCE, or MERGE
    SmBrep*& rpResult                 ///< [out]: Resulting SmBrep; NULL on failure
)
{
  // The output is valid only on success.  Reject every unsafe list shape
  // before the debug draw or kernel has a chance to dereference/consume it.
  rpResult = NULL;
  ULONG lKernelOperation = 0;
  if (   !SmApiMergeBrepsInputsAreValid(rBreps)
      || !SmApiMergeBrepsKernelOperation(lOperation, lKernelOperation))
  {
    return SM_ERR_INVALID_INPUT;
  }

#if SM_DEBUG_CODE
  SmBoolean bDebugMe = FALSE;
  if(bDebugMe)
  {
    for(ULONG ii = 0; ii < rBreps.GetSize(); ii++)
    {
      SmApiDraw( rBreps[ii], &s_kBlue, 0, 1 );
    }
  }
#endif // SM_DEBUG_CODE

  SER( SmMerge::merge_breps( rBreps, lKernelOperation, rpResult ) );
  if (rpResult == NULL)
  {
    SER(SM_ERR);
  }

#ifdef SM_ASSERT_VALID
  SM_ASSERT_VALID( rpResult );
#endif // SM_ASSERT_VALID

#if SM_DEBUG_CODE
  if(bDebugMe)
  {
    SmApiDraw( rpResult, &s_kRed, 1, 1 );
  }
#endif // SM_DEBUG_CODE


  return(SM_SUCCESS);

} // End SmApiMergeBreps


/*******************************************************************//**
PURPOSE --- Tesselate given brep.  

USAGE NOTES --- We could offer different ways to tessellate

***********************************************************************/
SmApiStatus SmApiTessellateBoundaries(
    SmBrep* pBrep,
    double dAngleTolDeg,
    SmTArray<SmPoint3d>& rPoints,
    SmTArray<ULONG>& rVertexCounts,
    SmTArray<SmEdge*>& rEdges)
{
    if (!pBrep)
    {
        rPoints.RemoveAll();
        rVertexCounts.RemoveAll();
        rEdges.RemoveAll();
        return SM_ERR_INVALID_INPUT;
    }
    return pBrep->TessellateBoundaries(dAngleTolDeg, rPoints, rVertexCounts, rEdges);
}

/****************************************************************************************
PURPOSE: Tessellate with the quality controls supplied as a struct.

NOTES: Rejects failed faces unless bAllowPartial is TRUE and pFailures or pReport is
       supplied. Output errors always fail. The caller owns successful output; errors
       leave it null. pFailures is cleared on entry and retained on error, using input
       GetFaces() indices.
****************************************************************************************/
SmApiStatus SmApiTessellate
(
    SmBrep* pBrep,                              ///< [in ]: Pointer to brep
    SmPolyBrep*& rpResult,                      ///< [out]: Resulting SmPolyBrep
    const SmTessellationParams& rParams,        ///< [in ]: Quality controls
    SmBoolean bAllowPartial,                    ///< [in ]: Retain partial meshes when some faces fail
    SmTArray<SmTessellationFailure>* pFailures, ///< [out]: First failure per original face
    SmTessellationReport* pReport               ///< [out]: Nonfatal output topology diagnostics
)
{
  const double dChordHeightTol     = rParams.dChordHeightTol;
  const double dCurveAngleTolDeg   = rParams.dCurveAngleTolDeg;
  const double dSurfaceAngleTolDeg = rParams.dSurfaceAngleTolDeg;
  double       dMaxEdgeLength      = rParams.dMaxEdgeLength;  // mutable: negative selects an auto cap below
  const double dMaxAspectRatio     = rParams.dMaxAspectRatio;
  rpResult = nullptr;
  SmBoolean rbFailedFaces = FALSE;
  SmTArray<SmTessellationFailure> failures;
  if (pReport) *pReport = SmTessellationReport();
  if (pFailures) pFailures->SetSize(0);
  if (bAllowPartial && !pFailures && !pReport)
  {
    SER_MSG(SM_ERR_INVALID_INPUT, _T("Partial tessellation requires per-face diagnostics"));
  }
#if SM_DEBUG_CODE
  SmBoolean bDebugMe = FALSE;
  if(bDebugMe)
  {
    SmApiDraw( pBrep, NULL, 1, 1 );
  }
#endif // SM_DEBUG_CODE
  
  // Validate non-null input
  NER_MSG(pBrep, _T("Null Brep input"));

  // when asked - pick a max 3DEdge size from model size
  if(dMaxEdgeLength < 0.0)
  {
    SmExtent3d brepBBox;
    pBrep->CalculateBoundingBox( brepBBox );
    double size = brepBBox.GetSize().Length();
    if(size >= 1.0e15 || size <= 0.0) size = 1.0;
    dMaxEdgeLength = -0.025 * size * dMaxEdgeLength;
  }
  
  ULONG rlNumLamina = 0;
  SmStatus eStatus = pBrep->ConvertToPolyBrep( rpResult, 
                                              rbFailedFaces, 
                                              rlNumLamina, 
                                              dChordHeightTol, 
                                              dCurveAngleTolDeg,
                                              dSurfaceAngleTolDeg,
                                              dMaxEdgeLength, 
                                              dMaxAspectRatio,
                                              FALSE,
                                              FALSE,
                                              TRUE, FALSE, &failures, pReport);

  if (pFailures) *pFailures = failures;

  // Discard unusable or unrequested partial output.
  if (eStatus != SM_SUCCESS || (!failures.IsEmpty() && !bAllowPartial) || rpResult == nullptr)
  {
    if (rpResult)
    {
      rpResult->SetOKBackPtrs(FALSE);
      delete rpResult;
      rpResult = nullptr;
    }
    if (eStatus != SM_SUCCESS)
      return eStatus;
    SER_MSG(SM_ERR, _T("Tessellation failed to produce a complete mesh"));
  }

#ifdef SM_ASSERT_VALID
  SM_ASSERT_VALID( rpResult );
#endif // SM_ASSERT_VALID

#if SM_DEBUG_CODE
  if(bDebugMe)
  {
    SmApiDraw( pBrep, &s_kBlue, 1, 0 );
  }
#endif // SM_DEBUG_CODE

  return(eStatus);

} // End SmApiTessellate



/*******************************************************************//**
PURPOSE --- Sweep a set of curves along a vector creating a brep  

NOTES --- 

***********************************************************************/   
SmApiStatus SmApiCreateLinearSweep
( 
    const SmTArray<SmCurve*>& rCurvesToSweep,  ///< [in ]: Curves to sweep
    const SmVector3d& rSweepDir,               ///< [in ]: Sweep direction
    double dSweepDist,                   ///< [in ]: Sweep distance
    SmBoolean bCapEnds,                  ///< [in ]: Cap the ends of the result
    SmBrep*& rpResult                   ///< [out]: Resulting SmBrep
)
{
    rpResult = NULL;

 #if SM_DEBUG_CODE
SmBoolean bDebugMe = FALSE ;
    if( bDebugMe  ) {
        SmApiDraw( rCurvesToSweep, NULL, 1, 1 );
       
        SmPoint3d sStart, sEnd;
        rCurvesToSweep[0]->GetEnds( sStart, sEnd );
        SmApiDraw( sStart, rSweepDir, NULL, 0, 0 );
    }
#endif // SM_DEBUG_CODE
    
    SmContext* pContext = SmApiGetOrCreateContext();

    // Sweep copies of the inputs: CreateLinearSweep consumes the curves.
    SmTArray<SmCurve*> sCurveCopies;
    SER( SmApiCopyCurvesForConsumingSweep( *pContext, rCurvesToSweep, sCurveCopies ) );

    SmBrep* pBrep = new (*pContext) SmBrep();
    SmObjDelete sBrepCleanup( pBrep );

    SmPrimitiveCreation pPrimitive( pBrep->GetInfiniteRegion(), 0, true );
    SER( pPrimitive.CreateLinearSweep( sCurveCopies, rSweepDir, dSweepDist, 1, bCapEnds ) );

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pBrep );
#endif // SM_ASSERT_VALID

    sBrepCleanup.Clear();
    rpResult = pBrep;

#if SM_DEBUG_CODE
    if( bDebugMe  ) {
        SmApiDraw( rpResult, NULL, 0, 0 );
    }
#endif // SM_DEBUG_CODE

    return( SM_SUCCESS );

} // end SmApiCreateLinearSweep


/*******************************************************************//**
PURPOSE --- Revolve a set of curves creating a brep  

NOTES --- 

***********************************************************************/   
SmApiStatus SmApiCreateRotationalSweep
( 
    const SmTArray<SmCurve*>& rCurvesToSweep,  ///< [in ]: Curves to sweep
    const SmPoint3d& rBasePt,                  ///< [in ]: Base point of axis
    const SmVector3d& rAxis,                   ///< [in ]: Direction of axis
    double dAngleDeg,                    ///< [in ]: Angle of rotation
    SmBoolean bCapEnds,                  ///< [in ]: Cap the ends of the result
    SmBrep*& rpResult                   ///< [out]: Resulting SmBrep
)
{
    rpResult = NULL;

#if SM_DEBUG_CODE
    SmBoolean bDebugMe = FALSE;
    if( bDebugMe  ) {
        SmApiDraw( rCurvesToSweep, NULL, 1, 1 );
        SmApiDraw( rBasePt, rAxis, NULL, 0, 0 );
    }
#endif // SM_DEBUG_CODE
    
    SmContext* pContext = SmApiGetOrCreateContext();

    // Sweep copies of the inputs: CreateRotationalSweep consumes the curves.
    SmTArray<SmCurve*> sCurveCopies;
    SER( SmApiCopyCurvesForConsumingSweep( *pContext, rCurvesToSweep, sCurveCopies ) );

    SmBrep* pBrep = new (*pContext) SmBrep();
    SmObjDelete sBrepCleanup( pBrep );

    SmPrimitiveCreation pPrimitive( pBrep->GetInfiniteRegion(), 0, true );
    SER( pPrimitive.CreateRotationalSweep( sCurveCopies, rBasePt, rAxis, dAngleDeg, 1, bCapEnds ) );

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pBrep );
#endif // SM_ASSERT_VALID

    sBrepCleanup.Clear();
    rpResult = pBrep;

#if SM_DEBUG_CODE
    if( bDebugMe  ) {
        SmApiDraw( rpResult, &s_kBlue, 0, 0 );
    }
#endif // SM_DEBUG_CODE

    return( SM_SUCCESS );

} // end SmApiCreateRotationalSweep


/*******************************************************************//**
PURPOSE --- Sweep profile boundary curves along a planar path.

NOTES --- Closed profile loops use even/odd nesting.  An open path with
  both endpoint caps, or a closed path, classifies a completed manifold
  boundary as a nested solid.  Other open-path cap selections leave sheet
  or open-shell geometry.  Tangent-discontinuous joins use sharp, mitered
  transitions rather than inserted rounded corners.
***********************************************************************/
SmApiStatus SmApiCreateSweepAlongPlanarPath
( 
    SmTArray<SmCurve*>& rProfileCurves, ///< [in ]: Profile boundary curves                                 <br>
    SmTArray<SmCurve*>& rPathCurves,    ///< [in ]: Ordered, endpoint-connected open or closed planar path    <br>
    SmBoolean           bMoveProfile,   ///< [in ]: Anchor profile center (TRUE) or first point (FALSE)       <br>
                                        ///<        to the path start                                         <br>
    int iCapEnds,                       ///< [in ]: 0 = none, 1 = profile/start, 2 = far/path, 3 = both ends; <br>
                                        ///<        ignored for closed paths; other values return             <br>
                                        ///<        SM_ERR_INVALID_INPUT                                      <br>
    SmBrep*& rpResult                  ///< [out]: New SmBrep; inputs unchanged; NULL on failure             <br>
)
{
    rpResult = NULL;

    if( rProfileCurves.GetSize() == 0 || rPathCurves.GetSize() == 0 )
        return SM_ERR_INVALID_INPUT;
    if( iCapEnds < 0 || iCapEnds > 3 )
        return SM_ERR_INVALID_INPUT;

    SmBrep* pBrep = NULL;
    double dTol = SM_ZONE_TOL_3D;
    SmBoolean bCapStart = ( iCapEnds & 1 ) ? TRUE : FALSE;
    SmBoolean bCapEnd = ( iCapEnds & 2 ) ? TRUE : FALSE;

    SmStatus stat = SmPrimitiveCreation::CreateSweepAlongPlanarPath(
        *SmApiGetOrCreateContext(),
        rProfileCurves,
        rPathCurves,
        dTol,
        bCapStart,
        bCapEnd,
        bMoveProfile,
        pBrep );

    if( stat != SM_SUCCESS || pBrep == NULL )
    {
        delete pBrep;
        return ( stat != SM_SUCCESS ) ? stat : SM_ERR;
    }

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pBrep );
#endif

    rpResult = pBrep;

    return SM_SUCCESS;
} // End SmApiCreateSweepAlongPlanarPath


/*******************************************************************//**
PURPOSE --- Verify a non-manifold sweep selection references only live topology
            owned by the Brep being swept

NOTES ---   A null entry is dereferenced unconditionally by the sweep helpers, an
            entry owned by another Brep is swept into pBrepToSweep and silently
            corrupts it, and a handle left over from an earlier mutation is freed
            memory. Reject all three before anything is touched.

            IsLiveTopologyMember, not GetBrep(): it compares pointer identity
            against the Brep's live topology lists and never dereferences the
            candidate, so it is safe on a stale or already-freed handle. Testing
            pItem->GetBrep() would take the use-after-free path this guard exists
            to prevent. It also returns FALSE for null, covering that case too.
***********************************************************************/
template<class TOPOLOGY>
static SmBoolean smApiSweepSelectionIsOwnedBy( const SmTArray<TOPOLOGY*>* pSelection, const SmBrep* pBrepToSweep )
{
    if( !pSelection )
        return TRUE;

    for( ULONG ii = 0; ii < pSelection->GetSize(); ++ii )
    {
        if( !pBrepToSweep->IsLiveTopologyMember( (*pSelection)[ii] ) )
            return FALSE;
    }

    return TRUE;

} // smApiSweepSelectionIsOwnedBy

/*******************************************************************//**
PURPOSE --- Fillet specified edges with same radius and cross-section type

NOTES ---   Wraps SmFilletExecutive::SetFilletParameters + DoFillet
***********************************************************************/
SmApiStatus SmApiFilletEdges
(
    SmBrep* pBrep,
    SmTArray<SmEdge*>& rEdges,
    double dRadius,
    ULONG lXSectType,
    ULONG lContinuity,
    double dThumbweight
)
{
    if( !pBrep || rEdges.GetSize() < 1 )
        return SM_ERR_INVALID_INPUT;

    if( !SmFilletExecutive::IsRadiusSupported( dRadius, pBrep->GetTolerance() ) )
        return SM_ERR_INVALID_INPUT;

    const SmContext* pContext = SmApiGetOrCreateContext();

    SmFilletSurfaceGeneratorType eFSGType = SM_FSG_CIRCULAR;
    if( lXSectType == 0 ) eFSGType = SM_FSG_LINEAR;
    else if( lXSectType == 2 ) eFSGType = SM_FSG_BLEND_CURVE;

    SmFilletExecutive sFilExec( *pContext, pBrep );
    sFilExec.SetDoGlobalMerge( TRUE );

    SER( sFilExec.SetFilletParameters( pBrep, rEdges,
                                       eFSGType, SM_FS_CONST_RADIUS,
                                       dRadius, NULL,
                                       -1.0, -1.0, -1.0, -1.0,
                                       lContinuity, dThumbweight ) );

    SER( sFilExec.DoFillet() );

    pBrep->StitchAndOrient();

#ifdef SM_ASSERT_VALID
    SM_ASSERT_VALID( pBrep );
#endif

    return SM_SUCCESS;

} // SmApiFilletEdges

/*******************************************************************//**
PURPOSE --- Full ShellBrep with face selection and options

NOTES ---   Wraps the ownership-reporting SmOffsetExecutive::ShellBrep overload
***********************************************************************/
SmApiStatus SmApiShellBrepFull
(
    const SmBrep* pBrep,
    double dOffsetDistance,
    SmBoolean bDoExtendedOffset,
    SmBoolean bDoSelfInt,
    SmBoolean bCreateOffsetSolid,
    const SmTArray<const SmFace*>& rFacesToShell,
    SmBrep*& rpResult
)
{
    rpResult = NULL;

    if( !pBrep )
        return SM_ERR_INVALID_INPUT;

    const SmContext* pContext = SmApiGetOrCreateContext();

    // The kernel shell operation consumes, returns, or retains its input on
    // different paths.  The public API is pure, so validate the selected
    // faces before copying and run the kernel only on private working data.
    SmTArray<SmFace*> sSourceFaces;
    pBrep->GetFaces( sSourceFaces );
    for( ULONG ii = 0; ii < rFacesToShell.GetSize(); ii++ )
    {
        const SmFace* pFace = rFacesToShell[ii];
        SmBoolean bFaceIsFromSource = FALSE;
        for( ULONG jj = 0; jj < sSourceFaces.GetSize(); jj++ )
        {
            if( sSourceFaces[jj] == pFace )
            {
                bFaceIsFromSource = TRUE;
                break;
            }
        }
        if( pFace == NULL || !bFaceIsFromSource )
            return SM_ERR_INVALID_INPUT;
    }

    SmCopyBrepMap sOriginalToCopyMap;
    SmBrep* pWorkingBrep = new (*pContext) SmBrep( *pBrep, NULL, &sOriginalToCopyMap );
    if( pWorkingBrep == NULL )
        return SM_ERR;
    SmObjDelete sWorkingBrepCleanup( pWorkingBrep );

    SmTArray<SmFace*> sWorkingFaces;
    for( ULONG ii = 0; ii < rFacesToShell.GetSize(); ii++ )
    {
        // SmCopyBrepMap's read-only lookup retains a legacy mutable key type.
        SmTopology* pMappedTopology = sOriginalToCopyMap.GetAt(
            SM_CONST_CAST(SmFace*, rFacesToShell[ii]) );
        if( pMappedTopology == NULL || !pMappedTopology->IsKindOf( SmFace_TYPE ) )
            return SM_ERR;
        sWorkingFaces.Add( (SmFace*)pMappedTopology );
    }

    SmBrep* pWorkingResult = NULL;
    SmBoolean bInputOwnershipTransferred = FALSE;
    SmStatus eStat = SmOffsetExecutive::ShellBrep(
        *pContext, pWorkingBrep, dOffsetDistance,
        bDoExtendedOffset, bDoSelfInt, bCreateOffsetSolid,
        sWorkingFaces, pWorkingResult, bInputOwnershipTransferred );

    if( bInputOwnershipTransferred || pWorkingResult == pWorkingBrep )
        sWorkingBrepCleanup.Clear();

    if( eStat != SM_SUCCESS )
        { SER( eStat ); }

    if( pWorkingResult == NULL )
        return SM_ERR;

    // The shell of a solid must be a solid.
    if( pBrep->IsManifoldSolid() && !pWorkingResult->IsManifoldSolid() )
    {
        delete pWorkingResult;
        return SM_ERR;
    }

    rpResult = pWorkingResult;

#ifdef SM_ASSERT_VALID
    if( rpResult )
        SM_ASSERT_VALID( rpResult );
#endif

    return SM_SUCCESS;

} // SmApiShellBrepFull

/*******************************************************************//**
PURPOSE --- Goal-directed stitching into a solid

NOTES ---   Wraps SmStitch::StitchIntoSolid
***********************************************************************/
SmApiStatus SmApiStitchIntoSolid
(
    SmBrep* pBrep,
    SmBoolean& rbProducesASolid,
    ULONG& rlStitchedEdges,
    double& rdMaxVertexGap,
    double& rdMaxEdgeGap
)
{
    if( !pBrep )
        return SM_ERR_INVALID_INPUT;

    SER( SmStitch::StitchIntoSolid( pBrep, rbProducesASolid,
                                    rlStitchedEdges, rdMaxVertexGap, rdMaxEdgeGap ) );

    return SM_SUCCESS;

} // SmApiStitchIntoSolid

