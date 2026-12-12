// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************
FILE NAME: SmCurves.h

PURPOSE: 
   Contains popular high level "C" type functions that create/modify curves.
    Additional functions exist in SMLib

GENERAL NOTES: 
    High level functions may assume some input parameters 
    for ease of use. For maximum flexibility, related functions 
    can be found in SMLib
**********************************************************************/


#ifndef __SmApiCurves_H__
#define __SmApiCurves_H__

#ifndef __SmApiTypes_H__
#include <SmApiTypes.h>
#endif

#include <SmTArray.h>
#include <SmCurveTypes.h>

class SmContext;
class SmPoint3d;
class SmLine;
class SmCircle;
class SmCurve;


SMAPI_EXPORT SmApiStatus SmApiCreateLineSegment(
    const SmPoint3d& crStartPt,           ///< [in ]: Start Point                                               <br>
    const SmPoint3d& crEndPt,             ///< [in ]: End Point                                                 <br>
    SmLine*&  rpResult                   ///< [out]: Resulting SmLine                                          <br>
);                                       
                                         
/// Center coordinates and radius must be valid doubles in [-1e18, 1e18]
/// (SM_IS_VALID_DOUBLE / SM_BIG_DOUBLE/100). The radius must exceed SM_EFF_ZERO
/// (1e-12), and the center/radius combination must be representable: a center
/// whose magnitude dwarfs the radius (e.g. (1e18,0,0) with radius 1) collapses
/// the circle's extents in double precision and is rejected. Any violation
/// returns SM_ERR_INVALID_INPUT with rpResult == NULL; rpResult is only valid on
/// SM_SUCCESS.
SMAPI_EXPORT SmApiStatus SmApiCreateCircle(                                       
    const SmPoint3d& crCenterPt,          ///< [in ]: Start Point                                                 <br>
    double dRadius,                       ///< [in ]: Radius                                                      <br>
    SmBSplineCurve*&  rpResult           ///< [out]: Resulting SmBSplineCurve                                    <br>
);

/// Center coordinates and radius must be valid doubles in [-1e18, 1e18]
/// (SM_IS_VALID_DOUBLE / SM_BIG_DOUBLE/100). The radius must exceed SM_EFF_ZERO
/// (1e-12), and the center/radius combination must be representable: a center
/// whose magnitude dwarfs the radius (e.g. (1e18,0,0) with radius 1) collapses
/// the circle's extents in double precision and is rejected. Any violation
/// returns SM_ERR_INVALID_INPUT with rpResult == NULL; rpResult is only valid on
/// SM_SUCCESS.
SMAPI_EXPORT SmApiStatus SmApiCreateCircle( 
    const SmPoint3d& crCenterPt,          ///< [in ]: Start Point                                                 <br>
    double dRadius,                       ///< [in ]: Radius                                                      <br>
    SmCircle*&  rpResult                 ///< [out]: Resulting SmCircle                                          <br>
);

SMAPI_EXPORT SmApiStatus SmApiCreateArc( 
    const SmPoint3d& crCenterPt,                 ///< [in ]: Start Point                                               <br>
    double dRadius,                        ///< [in ]: Radius                                                    <br>
    double dStartAngleDeg,                 ///< [in ]: Start Angle in Degrees                                    <br>
    double dEndAngleDeg,                   ///< [in ]: End Angle in Degrees                                      <br>
    SmBSplineCurve*& rpResult             ///< [out]: Resulting SmBSplineCurve                                  <br>
);

#endif
