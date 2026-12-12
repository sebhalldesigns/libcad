// SPDX-FileCopyrightText: Copyright (c) 2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
// SPDX-License-Identifier: Apache-2.0

/**********************************************************************
FILE NAME: SmPrimitives.h

PURPOSE: 
    Contains popular, high level "C" type functions that create 
    primitive objects (cube, sphere, etc).

GENERAL NOTES: 
    High level functions may assume some input parameters 
    for ease of use. For maximum flexibility, related functions 
    can be found in SmPrimitiveCreation
**********************************************************************/


#ifndef __SmApiPrimitives_H__
#define __SmApiPrimitives_H__

#ifndef __SmApiTypes_H__
#include <SmApiTypes.h>
#endif

#include <SmTArray.h>

class SmContext;
class SmBrep;
class SmEdge;
class SmEdgeuse;
class SmFace;
class SmVector3d;
class SmBSplineCurve;

SMAPI_EXPORT SmApiStatus SmApiCreateBox
( 
    const SmVector3d& crOrigin,      ///< [in ]: Position at lower left corner of the solid                 <br>
    double dLength,            ///< [in ]: Distance along the X axis                                  <br>
    double dWidth,             ///< [in ]: Distance along the Y axis                                  <br>
    double dHeight,            ///< [in ]: Distance along the Z axis                                  <br>
    SmBrep*& pResult          ///< [out]: Resulting SmBrep                                           <br>
);

SMAPI_EXPORT SmApiStatus SmApiCreateSphere
( 
    const SmVector3d& crOrigin,      ///< [in ]: Center of sphere                                            <br>
    double dRadius,            ///< [in ]: Distance radius of sphere                                   <br>
    SmBrep*& pResult          ///< [out]: Resulting SmBrep                                            <br>
); 

SMAPI_EXPORT SmApiStatus SmApiCreateCone
( 
    const SmVector3d& crOrigin,      ///< [in ]: Position of center of base                                  <br>
    double dRadiusBase,        ///< [in ]: Radius of base                                              <br>
    double dRadiusTop,         ///< [in ]: Radius of top                                               <br>
    double dHeight,            ///< [in ]: Distance bewteen base and top                               <br>
    SmBrep*& rpResult         ///< [out]: Resulting SmBrep                                            <br>
);

SMAPI_EXPORT SmApiStatus SmApiCreateCone
( 
    const SmVector3d& crOrigin,      ///< [in ]: Position of center of base                                    <br>
    double dRadiusBase,        ///< [in ]: Radius at base                                                <br>
    double dRadiusTop,         ///< [in ]: Radius at top (for truncated cones)                           <br>
    double dHeight,            ///< [in ]: Height of cone                                                <br>
    SmSurface*& rpResult      ///< [out]: Resulting SmCone                                              <br>
);

SMAPI_EXPORT SmApiStatus SmApiCreateCylinder
( 
    const SmVector3d& crOrigin,      ///< [in ]: Position of center of base                                  <br>
    double dRadius,            ///< [in ]: Radius of base                                              <br>
    double dHeight,            ///< [in ]: Distance bewteen base and top                               <br>
    SmBrep*& rpResult         ///< [out]: Resulting SmBrep                                            <br>
);

SMAPI_EXPORT SmApiStatus SmApiCreateCylinder
( 
    const SmVector3d& crOrigin,      ///< [in ]: Position of center of base                                   <br>
    double dRadius,            ///< [in ]: Radius                                                       <br>
    double dHeight,            ///< [in ]: Distance bewteen base and top                                <br>
    SmSurface*& rpResult      ///< [out]: Resulting SmCylinder                                         <br>
);

SMAPI_EXPORT SmApiStatus SmApiCreateTorus
( 
    const SmVector3d& crOrigin,      ///< [in ]: Position of center of base                                  <br>
    double dRadiusMajor,       ///< [in ]: Major Radius                                                <br>
    double dRadiusMinor,       ///< [in ]: Minor Radius                                                <br>
    SmBrep*& rpResult         ///< [out]: Resulting SmBrep                                            <br>
);

SMAPI_EXPORT SmApiStatus SmApiCreateTorus
( 
    const SmVector3d& crOrigin,      ///< [in ]: Position of center of base                                  <br>
    double dRadiusMajor,       ///< [in ]: Major Radius                                                <br>
    double dRadiusMinor,       ///< [in ]: Minor Radius                                                <br>
    SmSurface*& rpResult      ///< [out]: Resulting SmBrep                                            <br>
);


#endif
