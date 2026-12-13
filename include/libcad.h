/*******************************************************************************
 * File:        libcad.h
 * Module:      libcad
 * Author:      SH
 * Created:     2026-12-13
 * License:     MIT
 * Description: Public plain-C11 API of libcad (CAD as a library). Opaque shape
 *              handles over the SMLib/SM_API B-rep kernel. All lengths are in
 *              the caller's units, angles in radians. Single-threaded.
 *              Deviation from the brief: none.
 ******************************************************************************/

#ifndef LIBCAD_H
#define LIBCAD_H

/***************************************************************************
 ** MARK: INCLUDES
 ***************************************************************************/

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************************
 ** MARK: CONSTANTS & MACROS
 ***************************************************************************/

#define LC_MAX_SHAPES 4096 /* size of the static handle table */

/***************************************************************************
 ** MARK: TYPEDEFS
 ***************************************************************************/

typedef struct
{
    uint32_t id; /* 0 = invalid */
} lc_shape_t;

typedef enum
{
    LC_OK = 0,
    LC_ERR_INVALID, /* bad handle or argument */
    LC_ERR_KERNEL,  /* kernel failure or exception */
    LC_ERR_FULL     /* handle table full */
} lc_status_t;

typedef enum
{
    LC_BOOL_UNION,
    LC_BOOL_SUBTRACT, /* a minus b */
    LC_BOOL_INTERSECT
} lc_bool_op_t;

/* Sketch plane: y axis = normal x x_dir. x_dir need not be exactly
 * perpendicular to normal (it is orthogonalised); both must be non-zero. */
typedef struct
{
    double origin[3];
    double x_dir[3];
    double normal[3];
} lc_plane_t;

typedef enum
{
    LC_SEG_LINE,
    LC_SEG_ARC
} lc_seg_kind_t;

/* Plane coordinates. Arcs run about (cx, cy) from p0 to p1, ccw or cw. */
typedef struct
{
    lc_seg_kind_t kind;
    double x0, y0, x1, y1;
    double cx, cy;
    bool ccw;
} lc_seg_t;

/* xyz per vertex, triangle list. Vertices are not shared between faces. */
typedef struct
{
    float *positions;
    float *normals;
    uint32_t *indices;
    uint32_t vertex_count, index_count;
} lc_mesh_t;

/***************************************************************************
 ** MARK: FUNCTION DEFS
 ***************************************************************************/

void lc_init(void);
void lc_shutdown(void); /* frees every live shape */

/* Primitives. */
lc_status_t lc_box(double sx, double sy, double sz, lc_shape_t *out);   /* min corner at origin */
lc_status_t lc_cylinder(double radius, double height, lc_shape_t *out); /* axis +Z, base at origin */

/* In place. */
lc_status_t lc_translate(lc_shape_t s, double dx, double dy, double dz);

/* Result is a new shape; inputs are unchanged. */
lc_status_t lc_boolean(lc_shape_t a, lc_shape_t b, lc_bool_op_t op, lc_shape_t *out);

/* Profile = ONE closed loop of n segments in order (holes come later). */
lc_status_t lc_extrude(const lc_plane_t *pl, const lc_seg_t *segs, uint32_t n, double distance, lc_shape_t *out); /* along normal */
lc_status_t lc_revolve(const lc_plane_t *pl, const lc_seg_t *segs, uint32_t n, const double axis_origin[2],
                       const double axis_dir[2], double angle_rad, lc_shape_t *out); /* axis in plane coords */

/* Mesh is malloc'd; release with lc_mesh_free. */
lc_status_t lc_tessellate(lc_shape_t s, double chord_tol, lc_mesh_t *out);
void lc_mesh_free(lc_mesh_t *m);

lc_status_t lc_volume(lc_shape_t s, double *out);
void lc_shape_free(lc_shape_t s);

#ifdef __cplusplus
}
#endif

#endif /* LIBCAD_H */
