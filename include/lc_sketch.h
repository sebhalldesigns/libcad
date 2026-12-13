/*******************************************************************************
 * File:        lc_sketch.h
 * Module:      sketch
 * Author:      SH
 * Created:     2026-12-13
 * License:     MIT
 * Description: 2D geometric constraint solver. Points, lines, circles and arcs
 *              with constraints solved by Levenberg-Marquardt. Pure C11 with
 *              no dependency on the kernel. Sketches are plain data with fixed
 *              capacities. Solver scratch is static (about 8 MiB, dominated by
 *              a dense 1024x1024 matrix), so solves are not re-entrant across
 *              threads.
 *              Limits: 1024 parameters, 1024 entities, 1024 constraints and
 *              1024 residual rows per solve (a solve over that fails with
 *              LC_SOLVE_FAILED). Removed entity and constraint slots are reused
 *              by later additions; live handles never change.
 ******************************************************************************/

#ifndef LC_SKETCH_H
#define LC_SKETCH_H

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
/* Fixed capacities keep a sketch a plain value the caller can place anywhere. */
#define LC_SKETCH_MAX_PARAMS 1024
#define LC_SKETCH_MAX_ENTITIES 1024
#define LC_SKETCH_MAX_CONSTRAINTS 1024
/* Residual rows per solve. The dense scratch is sized from this bound. */
#define LC_SKETCH_MAX_ROWS 1024

/***************************************************************************
 ** MARK: TYPEDEFS
 ***************************************************************************/
/* Handles are 1-based; id 0 is invalid. */
typedef struct
{
    uint16_t id;
} lc_ent_t;

typedef struct
{
    uint16_t id;
} lc_con_t;

typedef enum
{
    LC_ENT_NONE = 0,
    LC_ENT_POINT,
    LC_ENT_LINE,
    LC_ENT_CIRCLE,
    LC_ENT_ARC
} lc_ent_type_t;

typedef enum
{
    LC_CON_NONE = 0, /* removed slot, never solved */
    LC_CON_COINCIDENT,
    LC_CON_FIX,
    LC_CON_HORIZONTAL,
    LC_CON_VERTICAL,
    LC_CON_PARALLEL,
    LC_CON_PERPENDICULAR,
    LC_CON_EQUAL_LENGTH,
    LC_CON_DISTANCE,
    LC_CON_LENGTH,
    LC_CON_RADIUS,
    LC_CON_ANGLE,
    LC_CON_POINT_ON_LINE,
    LC_CON_POINT_ON_CIRCLE,
    LC_CON_TANGENT
} lc_con_kind_t;

/* OK = converged, 0 DOF; UNDER = converged, DOF > 0; CONFLICT = residual not
 * driven to ~0 (inconsistent constraints); FAILED = bad input or over capacity. */
typedef enum
{
    LC_SOLVE_OK,
    LC_SOLVE_UNDER,
    LC_SOLVE_CONFLICT,
    LC_SOLVE_FAILED
} lc_solve_status_t;

typedef struct
{
    lc_solve_status_t status;
    int dof;
    int iterations;
    double residual; /* max |residual| over hard constraints */
} lc_solve_result_t;

/* Plain storage, exposed so callers can allocate the sketch on the stack or
 * in a static. Treat as read-only outside this library. */
typedef struct
{
    lc_ent_type_t type;
    uint16_t param;   /* POINT: index of x (y follows); CIRCLE: radius index */
    uint16_t ref[3];  /* entity ids. LINE: 2 points; CIRCLE: centre;
                       * ARC: centre, start, end (counter-clockwise start->end) */
    bool is_free;     /* cached at the last solve; see lc_sketch_entity_free */
} lc_sketch_ent_t;

typedef struct
{
    lc_con_kind_t kind;
    uint16_t a;       /* entity ids, 0 when unused */
    uint16_t b;
    double value;
} lc_sketch_con_t;

typedef struct
{
    uint16_t n_params;
    uint16_t n_ents;
    uint16_t n_cons;
    double params[LC_SKETCH_MAX_PARAMS];
    lc_sketch_ent_t ents[LC_SKETCH_MAX_ENTITIES];     /* ents[id - 1] */
    lc_sketch_con_t cons[LC_SKETCH_MAX_CONSTRAINTS];  /* cons[id - 1] */
} lc_sketch_t;

/***************************************************************************
 ** MARK: FUNCTION DEFS
 ***************************************************************************/
void lc_sketch_init(lc_sketch_t *s);

lc_ent_t lc_sketch_point(lc_sketch_t *s, double x, double y);
lc_ent_t lc_sketch_line(lc_sketch_t *s, lc_ent_t p0, lc_ent_t p1);
lc_ent_t lc_sketch_circle(lc_sketch_t *s, lc_ent_t center, double r);
lc_ent_t lc_sketch_arc(lc_sketch_t *s, lc_ent_t center, lc_ent_t start, lc_ent_t end);

/* b and value are ignored by kinds that take fewer operands. Returns id 0 if
 * the kind does not accept the given entity types. */
lc_con_t lc_sketch_constrain(lc_sketch_t *s, lc_con_kind_t kind, lc_ent_t a, lc_ent_t b, double value);
void lc_sketch_set_value(lc_sketch_t *s, lc_con_t c, double value);
void lc_sketch_remove_constraint(lc_sketch_t *s, lc_con_t c);

/* Removes the entity, the constraints that name it, and (for a point) every
 * line, circle and arc that uses it. Frees the entity's params. */
void lc_sketch_remove_entity(lc_sketch_t *s, lc_ent_t e);

lc_solve_result_t lc_sketch_solve(lc_sketch_t *s);

/* Moves point toward (x, y) while keeping the constraints. If the target is not
 * reachable the point ends as close as the constraints allow (soft pull). The
 * returned state always satisfies the hard constraints to 1e-10 unless the
 * status is CONFLICT; on CONFLICT the pre-drag params are restored. */
lc_solve_result_t lc_sketch_drag(lc_sketch_t *s, lc_ent_t point, double x, double y);

/* True if one of the entity's own params can move without breaking a hard
 * constraint, as of the last solve. Fixed params are never free. */
bool lc_sketch_entity_free(const lc_sketch_t *s, lc_ent_t e);

void lc_sketch_point_pos(const lc_sketch_t *s, lc_ent_t p, double *x, double *y);
/* Circle: its radius. Arc: distance centre to start (the implicit radius). */
double lc_sketch_radius(const lc_sketch_t *s, lc_ent_t circle_or_arc);

#ifdef __cplusplus
}
#endif

#endif /* LC_SKETCH_H */
