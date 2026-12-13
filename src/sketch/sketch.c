/*******************************************************************************
 * File:        sketch.c
 * Module:      sketch
 * Author:      SH
 * Created:     2026-12-13
 * License:     MIT
 * Description: Sketch model and public API. Entities and constraints are
 *              stored in fixed arrays and addressed by 1-based handles. Removed
 *              slots are reused, so a handle is only valid while its entity or
 *              constraint is alive. The numerical work lives in solve.c.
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
/* A drag result is accepted only when its hard residual is this small, so a
 * dragged sketch never ends with constraints visibly violated. */
#define DRAG_HARD_TOL 1e-10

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

/* First free entity slot (a removed one, else the next new one), or -1 when
 * the sketch is full. Scanning is cheap at these capacities. */
static int ent_slot(const lc_sketch_t *s)
{
    for (int i = 0; i < s->n_ents; i++)
    {
        if (s->ents[i].type == LC_ENT_NONE)
        {
            return i;
        }
    }
    return s->n_ents < LC_SKETCH_MAX_ENTITIES ? s->n_ents : -1;
}

/* Same for constraints; a removed constraint has kind LC_CON_NONE. */
static int con_slot(const lc_sketch_t *s)
{
    for (int i = 0; i < s->n_cons; i++)
    {
        if (s->cons[i].kind == LC_CON_NONE)
        {
            return i;
        }
    }
    return s->n_cons < LC_SKETCH_MAX_CONSTRAINTS ? s->n_cons : -1;
}

/* Places an entity in a free slot and returns its handle, or id 0 when full. */
static lc_ent_t push_ent(lc_sketch_t *s, lc_ent_type_t type, uint16_t param, const uint16_t *ref, int n_ref)
{
    lc_ent_t out = {0};
    int i = ent_slot(s);
    if (i < 0)
    {
        return out;
    }
    lc_sketch_ent_t *e = &s->ents[i];
    memset(e, 0, sizeof *e);
    e->type = type;
    e->param = param;
    for (int k = 0; k < n_ref; k++)
    {
        e->ref[k] = ref[k];
    }
    if (i == s->n_ents)
    {
        s->n_ents++;
    }
    out.id = (uint16_t)(i + 1);
    return out;
}

/* Drops the params [p, p + n) and shifts every later param down. Entities keep
 * their handles; only their stored param indices change. Keeping params dense
 * means the solver never sees holes. */
static void free_params(lc_sketch_t *s, uint16_t p, uint16_t n)
{
    if (n == 0)
    {
        return;
    }
    for (int i = p; i + n < s->n_params; i++)
    {
        s->params[i] = s->params[i + n];
    }
    s->n_params -= n;
    for (int i = 0; i < s->n_ents; i++)
    {
        lc_sketch_ent_t *e = &s->ents[i];
        if ((e->type == LC_ENT_POINT || e->type == LC_ENT_CIRCLE) && e->param >= p + n)
        {
            e->param -= n;
        }
    }
}

/* Removes one entity alone: its constraints, its params, its slot. Callers
 * handle the cascade to dependent entities. */
static void kill_ent(lc_sketch_t *s, uint16_t id)
{
    for (int i = 0; i < s->n_cons; i++)
    {
        lc_sketch_con_t *c = &s->cons[i];
        if (c->kind != LC_CON_NONE && (c->a == id || c->b == id))
        {
            c->kind = LC_CON_NONE;
        }
    }
    lc_sketch_ent_t *e = &s->ents[id - 1];
    if (e->type == LC_ENT_POINT)
    {
        free_params(s, e->param, 2);
    }
    else if (e->type == LC_ENT_CIRCLE)
    {
        free_params(s, e->param, 1);
    }
    memset(e, 0, sizeof *e);

    /* Trailing free slots are dropped so scans and solves stay short. */
    while (s->n_ents > 0 && s->ents[s->n_ents - 1].type == LC_ENT_NONE)
    {
        s->n_ents--;
    }
    while (s->n_cons > 0 && s->cons[s->n_cons - 1].kind == LC_CON_NONE)
    {
        s->n_cons--;
    }
}

/* Whether an entity uses the given point handle. */
static bool ent_uses_point(const lc_sketch_ent_t *e, uint16_t pid)
{
    int n = 0;
    switch (e->type)
    {
    case LC_ENT_LINE:
        n = 2;
        break;
    case LC_ENT_CIRCLE:
        n = 1;
        break;
    case LC_ENT_ARC:
        n = 3;
        break;
    default:
        return false;
    }
    for (int k = 0; k < n; k++)
    {
        if (e->ref[k] == pid)
        {
            return true;
        }
    }
    return false;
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

/* Hard-consistent means converged to DRAG_HARD_TOL with no conflict. */
static bool drag_hard_ok(lc_solve_result_t r)
{
    return (r.status == LC_SOLVE_OK || r.status == LC_SOLVE_UNDER) && r.residual < DRAG_HARD_TOL;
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
    if (kind == LC_CON_NONE)
    {
        return out;
    }
    if (!kind_accepts(s, kind, a.id, b.id))
    {
        return out;
    }
    int i = con_slot(s);
    if (i < 0)
    {
        return out;
    }
    lc_sketch_con_t *c = &s->cons[i];
    c->kind = kind;
    c->a = a.id;
    c->b = b.id;
    c->value = value;
    if (i == s->n_cons)
    {
        s->n_cons++;
    }
    out.id = (uint16_t)(i + 1);
    return out;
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
        k->kind = LC_CON_NONE;
        while (s->n_cons > 0 && s->cons[s->n_cons - 1].kind == LC_CON_NONE)
        {
            s->n_cons--;
        }
    }
}

void lc_sketch_remove_entity(lc_sketch_t *s, lc_ent_t e)
{
    if (e.id < 1 || e.id > s->n_ents || s->ents[e.id - 1].type == LC_ENT_NONE)
    {
        return;
    }
    /* Dependents go first, so no line, circle or arc is left pointing at a
     * point slot that a later addition might reuse. */
    if (s->ents[e.id - 1].type == LC_ENT_POINT)
    {
        for (int i = 0; i < s->n_ents; i++)
        {
            if (ent_uses_point(&s->ents[i], e.id))
            {
                kill_ent(s, (uint16_t)(i + 1));
            }
        }
    }
    kill_ent(s, e.id);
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

    /* Keep the pre-drag state so a drag that cannot be made consistent is undone. */
    double saved[LC_SKETCH_MAX_PARAMS];
    memcpy(saved, s->params, sizeof(double) * s->n_params);

    /* First try: hold the point exactly at the target. Works when the
     * constraints allow it. */
    s->params[pi] = x;
    s->params[pi + 1] = y;
    lc_solve_opts_t pin = {e, -1, 0.0, 0.0};
    out = sketch_solve_core(s, &pin);
    if (drag_hard_ok(out))
    {
        /* The pin hid the point's own freedom: re-solve unpinned so the DOF
         * and the cached free flags describe the whole sketch. The state is
         * already converged, so this moves nothing. */
        out = sketch_solve_core(s, NULL);
    }
    else
    {
        /* Otherwise pull softly from the pre-drag state; the weak penalty lets
         * the constraints win, so the point lands as close as they allow. The
         * soft result can violate hard rows by up to 1e-4, so an unpinned hard
         * solve then projects it back onto the constraints. */
        memcpy(s->params, saved, sizeof(double) * s->n_params);
        lc_solve_opts_t soft = {-1, e, x, y};
        out = sketch_solve_core(s, &soft);
        if (out.status != LC_SOLVE_FAILED)
        {
            out = sketch_solve_core(s, NULL);
        }
    }

    if (!drag_hard_ok(out))
    {
        /* The projection did not converge: restore the pre-drag params. */
        memcpy(s->params, saved, sizeof(double) * s->n_params);
        out = sketch_solve_core(s, NULL);
        if ((out.status == LC_SOLVE_OK || out.status == LC_SOLVE_UNDER) && out.residual >= DRAG_HARD_TOL)
        {
            out.status = LC_SOLVE_CONFLICT;
        }
    }
    return out;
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

bool lc_sketch_entity_free(const lc_sketch_t *s, lc_ent_t e)
{
    if (e.id < 1 || e.id > s->n_ents)
    {
        return false;
    }
    return s->ents[e.id - 1].is_free;
}
