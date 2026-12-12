// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************
FILE NAME: SmApiGeneral.h

PURPOSE: 
    Contains popular high level "C" type functions of general use.

GENERAL NOTES: 
    High level functions may assume some input parameters 
    for ease of use. For maximum flexibility, related functions 
    can be found in SMLib, etc
**********************************************************************/


#ifndef __SmApiGeneral_H__
#define __SmApiGeneral_H__

#ifndef __SmApiTypes_H__
#include <SmApiTypes.h>
#endif

#include <SmCoreTypes.h>

class SmBrep;
class SmFace;
class SmContext;
class SmObject;
class SmPolyBrep;
class SmSurface;
class SmBSplineCurve;
class SmCurve;
class SmAxis2Placement;
class SmVector3d;


// Context and concurrency: many SM_API operations use the process-global default
// SmContext (SmApiGetOrCreateContext()), whose traversal mark counters are unlocked.
// Some operations use other contexts; this does not make arbitrary SmApi* calls
// safe to run concurrently in one process. Use one worker process per concurrent
// job, with a long-lived default context. In the shipped build, caches belong to
// objects, so context lifetime alone does not preserve them across object
// replacement. Context-owned SmGlobalCache queues require SM_USE_GLOBAL_CACHE,
// which is disabled by default. Operations run single-threaded in the shipped
// build. Lazy initialization is not synchronized: call SmApiCreateContext() once
// at startup before spawning threads. See .agents/operations/concurrency.md.
SMAPI_EXPORT void SmApiCreateContext();
SMAPI_EXPORT SmContext* SmApiGetOrCreateContext();


/// @warning A representation-changing Brep scale can replace and delete
/// analytic Surfaces and Curves owned by the Brep. Discard cached pointers to
/// Brep-owned geometry before this call and reacquire them from their surviving
/// Face or Edge afterward. Positive uniform Brep scales preserve those
/// geometry pointers.
SMAPI_EXPORT SmApiStatus SmApiScale(
    SmObject* pObj,                 ///< [in/out]: Object to scale     <br>
    const SmVector3d& rScale       ///< [in ]: Scale factor in x, y, z <br>
);

SMAPI_EXPORT SmApiStatus SmApiTranslate(
    SmObject* pObj,                 ///< [in/out]: Object to translate <br>
    const SmVector3d& crTranslate  ///< [in ]: Translation vector     <br>
);

SMAPI_EXPORT SmApiStatus SmApiRotate(
    SmObject* pObj,                  ///< [in/out]: Object to rotate              <br>
    const SmVector3d& rRefPt,        ///< [in ]: Point on the rotation axis       <br>
    const SmVector3d& rAxis,         ///< [in ]: Rotation axis direction          <br>
    double dAngleDeg                ///< [in ]: Angle of rotation, in degrees    <br>
);

#endif
