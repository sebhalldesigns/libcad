/*******************************************************************************
 * File:        sketch.c
 * Module:      sketch
 * Author:      SH
 * Created:     2026-12-13
 * License:     MIT
 * Description: Sketch model and public API. Entities and constraints are
 *              stored in fixed arrays and addressed by 1-based handles. The
 *              numerical work lives in solve.c.
 ******************************************************************************/

/***************************************************************************
 ** MARK: INCLUDES
 ***************************************************************************/
#include <math.h>
#include <stdbool.h>
#include <string.h>

#include <sketch/sketch_internal.h>

/***************************************************************************
 ** MARK: CONSTANTS & MACROS
 ***************************************************************************/

/***************************************************************************
 ** MARK: TYPEDEFS
 ***************************************************************************/

/***************************************************************************
 ** MARK: STATIC VARIABLES
 ***************************************************************************/

/***************************************************************************
 ** MARK: STATIC FUNCTION DEFS
 ***************************************************************************/

/* Type checks treat invalid or zero handles as "not this type". */
static bool is_type(const lc_sketch_t *s, uint16_t id, lc_ent_type_t t)
{
    if (id < 1 || id > s->n_ents)
    {
        return false;
    }
    return s->ents[id - 1].type == t;
}

static bool is_curve(const lc_sketch_t *s, uint16_t id)
{
    return is_type(s, id, LC_ENT_CIRCLE) || is_type(s, id, LC_ENT_ARC);
}

/* Rejects a constraint whose operands have the wrong entity types, so the
 * solver can assume the layout it gathers. */
static bool kind_accepts(const lc_sketch_t *s, lc_con_kind_t kind, uint16_t a, uint16_t b)
{
    switch (kind)
    {
    case LC_CON_COINCIDENT:
    case LC_CON_DISTANCE:
        return is_type(s, a, LC_ENT_POINT) && is_type(s, b, LC_ENT_POINT);
    case LC_CON_FIX:
        return is_type(s, a, LC_ENT_POINT);
    case LC_CON_HORIZONTAL:
    case LC_CON_VERTICAL:
    case LC_CON_LENGTH:
        return is_type(s, a, LC_ENT_LINE);
    case LC_CON_PARALLEL:
    case LC_CON_PERPENDICULAR:
    case LC_CON_EQUAL_LENGTH:
    case LC_CON_ANGLE:
        return is_type(s, a, LC_ENT_LINE) && is_type(s, b, LC_ENT_LINE);
    case LC_CON_RADIUS:
        return is_curve(s, a);
    case LC_CON_POINT_ON_LINE:
        return is_type(s, a, LC_ENT_POINT) && is_type(s, b, LC_ENT_LINE);
    case LC_CON_POINT_ON_CIRCLE:
        return is_type(s, a, LC_ENT_POINT) && is_curve(s, b);
    case LC_CON_TANGENT:
        return is_type(s, a, LC_ENT_LINE) && is_curve(s, b);
    default:
        return false;
    }
}

/* Appends an entity and returns its handle, or id 0 when full. */
static lc_ent_t push_ent(lc_sketch_t *s, lc_ent_type_t type, uint16_t param, const uint16_t *ref, int n_ref)
{
    lc_ent_t out = {0};
    if (s->n_ents >= LC_SKETCH_MAX_ENTITIES)
    {
        return out;
    }
    lc_sketch_ent_t *e = &s->ents[s->n_ents];
    memset(e, 0, sizeof *e);
    e->type = type;
    e->param = param;
    for (int i = 0; i < n_ref; i++)
    {
        e->ref[i] = ref[i];
    }
    s->n_ents++;
    out.id = s->n_ents;
    return out;
}

/***************************************************************************
 ** MARK: PUBLIC FUNCTIONS
 ***************************************************************************/

void lc_sketch_init(lc_sketch_t *s)
{
    memset(s, 0, sizeof *s);
}

lc_ent_t lc_sketch_point(lc_sketch_t *s, double x, double y)
{
    lc_ent_t out = {0};
    if (s->n_params + 2 > LC_SKETCH_MAX_PARAMS)
    {
        return out;
    }
    uint16_t p = s->n_params;
    s->params[p] = x;
    s->params[p + 1] = y;
    out = push_ent(s, LC_ENT_POINT, p, NULL, 0);
    if (out.id != 0)
    {
        s->n_params += 2;
    }
    return out;
}

lc_ent_t lc_sketch_line(lc_sketch_t *s, lc_ent_t p0, lc_ent_t p1)
{
    lc_ent_t out = {0};
    if (!is_type(s, p0.id, LC_ENT_POINT) || !is_type(s, p1.id, LC_ENT_POINT))
    {
        return out;
    }
    uint16_t ref[2] = {p0.id, p1.id};
    return push_ent(s, LC_ENT_LINE, 0, ref, 2);
}

lc_ent_t lc_sketch_circle(lc_sketch_t *s, lc_ent_t center, double r)
{
    lc_ent_t out = {0};
    if (!is_type(s, center.id, LC_ENT_POINT) || s->n_params + 1 > LC_SKETCH_MAX_PARAMS)
    {
        return out;
    }
    uint16_t p = s->n_params;
    s->params[p] = r;
    uint16_t ref[1] = {center.id};
    out = push_ent(s, LC_ENT_CIRCLE, p, ref, 1);
    if (out.id != 0)
    {
        s->n_params += 1;
    }
    return out;
}

lc_ent_t lc_sketch_arc(lc_sketch_t *s, lc_ent_t center, lc_ent_t start, lc_ent_t end)
{
    lc_ent_t out = {0};
    if (!is_type(s, center.id, LC_ENT_POINT) || !is_type(s, start.id, LC_ENT_POINT) ||
        !is_type(s, end.id, LC_ENT_POINT))
    {
        return out;
    }
    uint16_t ref[3] = {center.id, start.id, end.id};
    return push_ent(s, LC_ENT_ARC, 0, ref, 3);
}

lc_con_t lc_sketch_constrain(lc_sketch_t *s, lc_con_kind_t kind, lc_ent_t a, lc_ent_t b, double value)
{
    lc_con_t out = {0};
    if (s->n_cons >= LC_SKETCH_MAX_CONSTRAINTS || kind == LC_CON_NONE)
    {
        return out;
    }
    if (!kind_accepts(s, kind, a.id, b.id))
    {
        return out;
    }
    lc_sketch_con_t *c = &s->cons[s->n_cons];
    c->kind = kind;
    c->a = a.id;
    c->b = b.id;
    c->value = value;
    s->n_cons++;
    out.id = s->n_cons;
    return out;
}

/* Returns the constraint slot for a live handle, or NULL. */
static lc_sketch_con_t *con_get(lc_sketch_t *s, lc_con_t c)
{
    if (c.id < 1 || c.id > s->n_cons || s->cons[c.id - 1].kind == LC_CON_NONE)
    {
        return NULL;
    }
    return &s->cons[c.id - 1];
}

void lc_sketch_set_value(lc_sketch_t *s, lc_con_t c, double value)
{
    lc_sketch_con_t *k = con_get(s, c);
    if (k)
    {
        k->value = value;
    }
}

void lc_sketch_remove_constraint(lc_sketch_t *s, lc_con_t c)
{
    lc_sketch_con_t *k = con_get(s, c);
    if (k)
    {
        /* Slot is kept (ids are never reused) so stale handles stay dead. */
        k->kind = LC_CON_NONE;
    }
}

lc_solve_result_t lc_sketch_solve(lc_sketch_t *s)
{
    return sketch_solve_core(s, NULL);
}

lc_solve_result_t lc_sketch_drag(lc_sketch_t *s, lc_ent_t point, double x, double y)
{
    lc_solve_result_t out = {LC_SOLVE_FAILED, 0, 0, 0.0};
    if (!is_type(s, point.id, LC_ENT_POINT))
    {
        return out;
    }
    int e = point.id - 1;
    uint16_t pi = s->ents[e].param;

    /* Keep the pre-drag state so a conflicting target can be undone. */
    double saved[LC_SKETCH_MAX_PARAMS];
    memcpy(saved, s->params, sizeof(double) * s->n_params);

    /* First try: hold the point exactly at the target. Works when the
     * constraints allow it. */
    s->params[pi] = x;
    s->params[pi + 1] = y;
    lc_solve_opts_t pin = {e, -1, 0.0, 0.0};
    out = sketch_solve_core(s, &pin);
    if (out.status != LC_SOLVE_CONFLICT)
    {
        return out;
    }

    /* Otherwise: restore, then pull softly. The weak penalty lets the
     * constraints win, so the point lands as close as they allow. */
    memcpy(s->params, saved, sizeof(double) * s->n_params);
    lc_solve_opts_t soft = {-1, e, x, y};
    return sketch_solve_core(s, &soft);
}

void lc_sketch_point_pos(const lc_sketch_t *s, lc_ent_t p, double *x, double *y)
{
    if (!is_type(s, p.id, LC_ENT_POINT))
    {
        *x = 0.0;
        *y = 0.0;
        return;
    }
    uint16_t pi = s->ents[p.id - 1].param;
    *x = s->params[pi];
    *y = s->params[pi + 1];
}

double lc_sketch_radius(const lc_sketch_t *s, lc_ent_t e)
{
    if (e.id < 1 || e.id > s->n_ents)
    {
        return 0.0;
    }
    const lc_sketch_ent_t *ent = &s->ents[e.id - 1];
    if (ent->type == LC_ENT_CIRCLE)
    {
        return s->params[ent->param];
    }
    if (ent->type == LC_ENT_ARC)
    {
        uint16_t c = ent->ref[0], st = ent->ref[1];
        uint16_t ci = s->ents[c - 1].param, si = s->ents[st - 1].param;
        double dx = s->params[si] - s->params[ci];
        double dy = s->params[si + 1] - s->params[ci + 1];
        return sqrt(dx * dx + dy * dy);
    }
    return 0.0;
}
