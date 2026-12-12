/* Modified by SH for libcad: dead preprocessor blocks removed (see kernel/CUTS.md). */
// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************//**
* FILE NAME --- SmGraphicsNLib.cpp
* PURPOSE: Draw NLib objects by upgrading to Sm first
*          Primarily used by Examples.
**********************************************************************/

#include <StdAfx.h>
#include <SmGraphicsNLib.h>
#include <nurbs.h>
#include <SmGraphicsExtern.h>
#include <SmBSplineCurve.h>
#include <SmBSplineSurface.h>

// Static context only for the functions below
static SmContext *s_pContext = NULL;


/**************************************************************
PURPOSE ---

USAGE NOTES ---
**************************************************************/
SM_EXPORT void smgfx_DrawNPt(NL_POINT *pnt)
{
  SmPoint3d Pt;

  if (pnt)
    {
      Pt.x = pnt->x;
      Pt.y = pnt->y;   
      Pt.z = pnt->z;
      Pt.Draw(); sm_GraphicsLoop();
    }
  return;

} // end smgfx_DrawNPnt


/**************************************************************
PURPOSE ---

USAGE NOTES ---
**************************************************************/
SM_EXPORT void smgfx_DrawNPts( int n, NL_POINT *pnts )
{
  // draw NLib 1d array of points
  SmPoint3d Pt;

  smgfx_SetLook( 2,4, 1,0,0); 
  for(int i = 0; i <= n; i++)
  {
    NL_POINT *P = &pnts[i];
    Pt.x = P->x;
    Pt.y = P->y;
    Pt.z = P->z;
    Pt.Draw(); sm_GraphicsLoop();
  }
  smgfx_SetLook( 2,3, 0,0,0);

  return;

} // end smgfx_DrawNPts

/**************************************************************
PURPOSE ---

USAGE NOTES ---
**************************************************************/
SM_EXPORT void smgfx_DrawNCrv( NL_CURVE *crv )
{
  if(crv && crv->pol == NULL)
    return;

  SmBSplineCurve sCurve( crv, N_CrvIs3d( crv ) ? 3 : 2, TRUE );
  sCurve.Draw(); sm_GraphicsLoop();
  sm_GraphicsLoop();

  return;

} // end smgfx_DrawNCrv

/*******************************************************************//**
PURPOSE: Draw CrossTangent values      

NOTES: A specialized draw routine for checking the input
  to the N_FillNSidedHole() call.

  pTangCur is a gw_Curve showe values are crossTangent vectors with
  associated base points found by evaluating pBaseCur.  The crossTangent
  curve is used to define the G1 constraint specified to the N_FillNSidedHole()
  function.
***********************************************************************/
void smgfx_DrawCrossTangentNCrv
  (
  NL_CURVE *pCrossTangCur,     // in : Curve which represents Cross Tangent values
  NL_CURVE *pBaseCur           // in : Curve which represents Cross Tangent base points
  )
{ 
  SmBSplineCurve sCrossTangentCurve(pCrossTangCur, N_CrvIs3d(pCrossTangCur) ? 3 : 2, TRUE) ;
  SmBSplineCurve sBaseCurve(pBaseCur, N_CrvIs3d(pBaseCur) ? 3 : 2, TRUE) ;
   
#ifdef SM_GFX_CODE

    smgfx_Open();
    SmExtent1d sIvl = sCrossTangentCurve.GetNaturalInterval() ;
    for (double dT=0.0; dT<=1.0; dT=dT+0.1) 
      {
        SmPoint3d sStartPnt;
        sBaseCurve.EvaluatePoint(sIvl.Evaluate(dT), sStartPnt);
        SmVector3d sTangent;
        sCrossTangentCurve.EvaluatePoint(sIvl.Evaluate(dT), sTangent);
        sTangent.Draw(&sStartPnt);
      }
  smgfx_Close() ;

#endif // end SM_GFX_CODE

} // end smgfx_DrawCrossTangentNCrv

/**************************************************************
PURPOSE ---

USAGE NOTES ---
**************************************************************/
SM_EXPORT void smgfx_DrawNCrvs(int ncrv, NL_CURVE **crvs)
{ 
    for (int i = 0; i < ncrv; i++)
    {    
        SM_ASSERT(crvs[i]->pol != NULL);
        SmBSplineCurve sCurve( crvs[i], N_CrvIs3d( crvs[i] ) ? 3 : 2, TRUE );
        sCurve.Draw(); sm_GraphicsLoop();
        sm_GraphicsLoop();  
    }
    return;

} // end smgfx_DrawNCrvs



/**************************************************************
PURPOSE ---

USAGE NOTES --- FALSE = don't run AssertValidAndHeal on New BSplineSurface
**************************************************************/
SM_EXPORT void smgfx_DrawNSrf( NL_SURFACE *pSur )
{
  if(pSur && pSur->net == NULL)
    return;

  SmBSplineSurface sSurface(pSur, TRUE, NULL) ; 
  sSurface.DrawUV(); sm_GraphicsLoop();
  sm_GraphicsLoop();
  return;

} // end smgfx_DrawNSrf


/**************************************************************
PURPOSE ---

USAGE NOTES ---
**************************************************************/
SM_EXPORT void smgfx_DrawNTri(NL_POINT *pnt1, NL_POINT *pnt2, NL_POINT *pnt3)
{
    SmPoint3d Pt1, Pt2, Pt3;

    if (pnt1)
    {
        Pt1.x = pnt1->x;
        Pt1.y = pnt1->y;   
        Pt1.z = pnt1->z;

        Pt2.x = pnt2->x;
        Pt2.y = pnt2->y;   
        Pt2.z = pnt2->z;

        Pt3.x = pnt3->x;
        Pt3.y = pnt3->y;   
        Pt3.z = pnt3->z;          
        
        smgfx_DrawTri(&Pt1, &Pt2, &Pt3);
    }
    return;

} // end smgfx_DrawNTri

/**************************************************************
PURPOSE --- Draw 2 points as a line

USAGE NOTES ---
**************************************************************/
SM_EXPORT void smgfx_DrawLine( SmPoint3d *P0, SmPoint3d *P1 )
{
  if(s_pContext == NULL)
      s_pContext = new SmContext();
  
  SmBSplineCurve *pLine = NULL;
  SmBSplineCurve::CreateLineSegment( *s_pContext, 3, *P0, *P1, pLine );
  pLine->Draw(); sm_GraphicsLoop();

} // end smgfx_DrawLine

/**************************************************************
PURPOSE --- Draw 3 points as a triangle

USAGE NOTES ---
**************************************************************/
SM_EXPORT void smgfx_DrawTri( SmPoint3d *P0, SmPoint3d *P1, SmPoint3d *P2 )
{
  if(s_pContext == NULL)
    s_pContext = new SmContext();

  SmBSplineCurve *pLine = NULL;
  SmBSplineCurve::CreateLineSegment( *s_pContext, 3, *P0, *P1, pLine );
  pLine->Draw(); sm_GraphicsLoop();

  SmBSplineCurve::CreateLineSegment( *s_pContext, 3, *P1, *P2, pLine );
  pLine->Draw(); sm_GraphicsLoop();

  SmBSplineCurve::CreateLineSegment( *s_pContext, 3, *P2, *P0, pLine );
  pLine->Draw(); sm_GraphicsLoop();

  return;

} // end smgfx_DrawTri


// These are potential functions that we may want to use from an application

