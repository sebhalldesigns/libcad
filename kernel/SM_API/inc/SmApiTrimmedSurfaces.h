// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************
FILE NAME: SmApiTrimmedSurfaces.h

PURPOSE:
    Contains API-level functions and utilities for creating and
    manipulating trimmed surfaces (surface trimming operations,
    helpers, and related types).

GENERAL NOTES:
    High level functions may assume some input parameters
    for ease of use. For maximum flexibility, related functions
    can be found in SMLib.
**********************************************************************/

#ifndef __SmApiTrimmedSurfaces_H__
#define __SmApiTrimmedSurfaces_H__

#ifndef __SmApiTypes_H__
#include <SmApiTypes.h>
#endif

#include <SmTArray.h>

class SmContext;
class SmBrep;
class SmSurface;
class SmVector3d;


/// Ownership: on success pSurface and the cr3DCurves curves are consumed into rpResult.
/// On failure rpResult is NULL and ownership of pSurface and the curves is indeterminate:
/// some may already be attached to a partial Brep that is not freed.
SMAPI_EXPORT SmApiStatus SmApiTrimSurfaceWith3dCurves( 
    SmSurface* pSurface,             ///< [in ]: Surface to trim (consumed)                                 <br>
    const SmTArray<ULONG>& crCurveLoops,   ///< [in ]: Number of curves in each loop                              <br>
    const SmTArray<SmCurve*>& cr3DCurves,  ///< [in ]: Trimming curves in head to tail order                      <br>
    SmBrep*& rpResult               ///< [out]: Resulting SmBrep                                           <br>
);


#endif
