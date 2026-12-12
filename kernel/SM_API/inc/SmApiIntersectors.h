// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************
FILE NAME: SmApiIntersectors.h

PURPOSE: 
    Contains popular, high level "C" type functions that intersect two objects.

GENERAL NOTES: 
    High level functions may assume some input parameters 
    for ease of use. For maximum flexibility, related functions 
    can be found in SMLib
**********************************************************************/

#ifndef __SmApiIntersectors_H__
#define __SmApiIntersectors_H__

#ifndef __SmApiTypes_H__
#include <SmApiTypes.h>
#endif


SMAPI_EXPORT SmApiStatus SmApiIntersectBrepWithPlane(
    SmBrep*  pBrep,                         ///< [in ]: Pointer to brep                                              <br>
    const SmVector3d& rPlanePt,             ///< [in ]: Point to define position of plane                            <br>
    const SmVector3d& rPlaneNormal,         ///< [in ]: Plane normal; must be non-zero, need not be unit             <br>
    SmTArray<SmCurve*>& rSectionCurves     ///< [out]: Resulting section curves, appended to the array              <br>
);

#endif
