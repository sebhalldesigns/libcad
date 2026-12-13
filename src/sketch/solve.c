/*******************************************************************************
 * File:        solve.c
 * Module:      sketch
 * Author:      SH
 * Created:     2026-12-13
 * License:     MIT
 * Description: Numerical core of the sketch solver. Builds residual records
 *              from the sketch, splits the unknowns into independent blocks
 *              (connected components of the constraint graph), runs
 *              Levenberg-Marquardt per block with analytic Jacobians, then
 *              measures the DOF as nullity of the dense Jacobian. Blocks keep
 *              the normal equations small: a 240-unknown sketch of separate
 *              rectangles factors 40 tiny systems, not one large one.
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
/* Widest residual gathers 10 coordinates (tangent to an arc); padded to 12. */
#define SOLVE_LOCAL 12
#define SOLVE_MAX_ITER 100
/* A block counts as converged when its hard residual is this small. */
#define SOLVE_CONV_TOL 1e-10
/* A hard residual above this after the solve means the constraints conflict.
 * A soft pull needs a looser bound: the weak penalty leaves a small residual
 * by design. */
#define SOLVE_CONFLICT_TOL 1e-7
#define SOLVE_SOFT_CONFLICT_TOL 1e-4
#define SOLVE_SOFT_WEIGHT 1e-3
#define SOLVE_RANK_TOL 1e-9
/* A param is free when its row of the null-space basis has norm > 1e-7, i.e.
 * its squared diagonal of the null-space projector exceeds 1e-14. */
#define SOLVE_FREE_SQ 1e-14
#define SOLVE_LAMBDA_START 1e-3
#define SOLVE_LAMBDA_MIN 1e-12
#define SOLVE_LAMBDA_MAX 1e12
/* Damping scale floor: keeps unconstrained unknowns' pivots positive. */
#define SOLVE_DIAG_FLOOR 1e-6
#define SOLVE_LEN_FLOOR 1e-12
#define SOLVE_PI 3.14159265358979323846
#define SOLVE_MAX_RECS (LC_SKETCH_MAX_CONSTRAINTS + LC_SKETCH_MAX_ENTITIES + 1)
#define SOLVE_MAX_BLOCKS (LC_SKETCH_MAX_PARAMS + 1)
/* Internal record kinds, placed above every LC_CON_* value. */
#define SOLVE_REC_ARC_EQ 1000
#define SOLVE_REC_SOFT 1001

/***************************************************************************
 ** MARK: TYPEDEFS
 ***************************************************************************/
/* One constraint (or internal equation) with its gathered coordinate slots. */
typedef struct
{
    int kind;
    lc_ent_type_t ta;
    lc_ent_type_t tb;
    int n_slots;
    int n_rows;
    int first_free;  /* first unfixed slot param, -1 if none */
    int block;
    int first_row;
    int16_t slot[SOLVE_LOCAL]; /* global param index per local coordinate */
    double value;
    double tx;
    double ty;
} rec_t;

/* One residual row with its sparse Jacobian over global variable indices. */
typedef struct
{
    int n;
    int col[SOLVE_LOCAL];
    double val[SOLVE_LOCAL];
    double res;
    bool soft;
} row_t;

/***************************************************************************
 ** MARK: STATIC VARIABLES
 ***************************************************************************/
/* Solver scratch is static: about 2 MiB total, dominated by g_mat. */
static rec_t g_rec[SOLVE_MAX_RECS];
static int g_order[SOLVE_MAX_RECS];
static int g_n_rec;
static row_t g_row[LC_SKETCH_MAX_ROWS];

static bool g_fixed[LC_SKETCH_MAX_PARAMS];
static bool g_pfree[LC_SKETCH_MAX_PARAMS];   /* param can move without breaking a hard row */
static int g_uf[LC_SKETCH_MAX_PARAMS];
static int g_root_blk[LC_SKETCH_MAX_PARAMS];
static int g_param_blk[LC_SKETCH_MAX_PARAMS];
static int g_gv[LC_SKETCH_MAX_PARAMS];       /* global variable index, -1 if fixed */
static int g_var_param[LC_SKETCH_MAX_PARAMS];

/* Blocks 0..g_n_blk-1 hold unknowns; block g_n_blk holds records with no
 * unknowns (pure residual checks). */
static int g_n_blk;
static int g_blk_v0[SOLVE_MAX_BLOCKS];
static int g_blk_nv[SOLVE_MAX_BLOCKS];
static int g_blk_rec0[SOLVE_MAX_BLOCKS];
static int g_blk_nrec[SOLVE_MAX_BLOCKS];
static int g_blk_r0[SOLVE_MAX_BLOCKS];
static int g_blk_nr[SOLVE_MAX_BLOCKS];

/* Dense scratch, reused for the normal matrix (LM) and the dense Jacobian (rank). */
static double g_mat[LC_SKETCH_MAX_ROWS * LC_SKETCH_MAX_PARAMS];
static double g_rhs[LC_SKETCH_MAX_PARAMS];
static double g_delta[LC_SKETCH_MAX_PARAMS];
static double g_old[LC_SKETCH_MAX_PARAMS];

/***************************************************************************
 ** MARK: STATIC FUNCTION DEFS
 ***************************************************************************/

static int find_root(int i)
{
    while (g_uf[i] != i)
    {
        g_uf[i] = g_uf[g_uf[i]];
        i = g_uf[i];
    }
    return i;
}

static void unite(int a, int b)
{
    a = find_root(a);
    b = find_root(b);
    if (a != b)
    {
        g_uf[a] = b;
    }
}

static double wrap_angle(double a)
{
    while (a > SOLVE_PI)
    {
        a -= 2.0 * SOLVE_PI;
    }
    while (a <= -SOLVE_PI)
    {
        a += 2.0 * SOLVE_PI;
    }
    return a;
}

/* Adds the gradient (gx, gy) of a term w.r.t. d = b - a into J: d/da = -g,
 * d/db = +g. ia and ib are the x-slot indices of the two endpoints. */
static void add_grad(double *j, int ia, int ib, double gx, double gy)
{
    j[ia] -= gx;
    j[ia + 1] -= gy;
    j[ib] += gx;
    j[ib + 1] += gy;
}

/* Returns |b - a| and adds sgn * grad|b - a| to J. Callers use sgn = -1 when
 * the length enters the residual with a minus sign. */
static double seg_chain(const double *q, double *j, int ia, int ib, double sgn)
{
    double dx = q[ib] - q[ia];
    double dy = q[ib + 1] - q[ia + 1];
    double len = sqrt(dx * dx + dy * dy);
    /* Floor avoids division by zero; a zero-length segment has zero gradient. */
    if (len < SOLVE_LEN_FLOOR)
    {
        len = SOLVE_LEN_FLOOR;
    }
    add_grad(j, ia, ib, sgn * dx / len, sgn * dy / len);
    return len;
}

/* Signed distance of point p from the infinite line a->b, as N/L with
 * N = cross(b - a, p - a) and L = |b - a|. */
static double sdist(const double *q, int po, int ao, int bo, double *j)
{
    double ux = q[bo] - q[ao];
    double uy = q[bo + 1] - q[ao + 1];
    double vx = q[po] - q[ao];
    double vy = q[po + 1] - q[ao + 1];
    double len = sqrt(ux * ux + uy * uy);
    if (len < SOLVE_LEN_FLOOR)
    {
        len = SOLVE_LEN_FLOOR;
    }
    double il = 1.0 / len;
    double il3 = il * il * il;
    double n = ux * vy - uy * vx;

    /* dN/dp = (-uy, ux); dN/db = (vy, -vx) via u; dN/da combines u and v. */
    j[po] += -uy * il;
    j[po + 1] += ux * il;
    j[ao] += (uy - vy) * il + n * ux * il3;
    j[ao + 1] += (vx - ux) * il + n * uy * il3;
    j[bo] += vy * il - n * ux * il3;
    j[bo + 1] += -vx * il - n * uy * il3;
    return n * il;
}

/* Parallel / perpendicular / angle between line 1 (slots 0..3) and line 2
 * (slots 4..7). Normalised forms keep the residual scale independent of length. */
static void line_pair(int kind, double value, const double *q, double *res, double *j)
{
    double d1x = q[2] - q[0], d1y = q[3] - q[1];
    double d2x = q[6] - q[4], d2y = q[7] - q[5];
    double l1 = sqrt(d1x * d1x + d1y * d1y);
    double l2 = sqrt(d2x * d2x + d2y * d2y);
    if (l1 < SOLVE_LEN_FLOOR)
    {
        l1 = SOLVE_LEN_FLOOR;
    }
    if (l2 < SOLVE_LEN_FLOOR)
    {
        l2 = SOLVE_LEN_FLOOR;
    }
    double w = 1.0 / (l1 * l2);
    double g1x, g1y, g2x, g2y;

    if (kind == LC_CON_PARALLEL)
    {
        /* r = cross(d1, d2) / (|d1| |d2|). */
        double n = d1x * d2y - d1y * d2x;
        res[0] = n * w;
        g1x = w * d2y - res[0] * d1x / (l1 * l1);
        g1y = -w * d2x - res[0] * d1y / (l1 * l1);
        g2x = -w * d1y - res[0] * d2x / (l2 * l2);
        g2y = w * d1x - res[0] * d2y / (l2 * l2);
    }
    else if (kind == LC_CON_PERPENDICULAR)
    {
        /* r = dot(d1, d2) / (|d1| |d2|). */
        double n = d1x * d2x + d1y * d2y;
        res[0] = n * w;
        g1x = w * d2x - res[0] * d1x / (l1 * l1);
        g1y = w * d2y - res[0] * d1y / (l1 * l1);
        g2x = w * d1x - res[0] * d2x / (l2 * l2);
        g2y = w * d1y - res[0] * d2y / (l2 * l2);
    }
    else
    {
        /* Angle from d1 to d2 via atan2, wrapped so the residual is continuous
         * across the +-pi cut. */
        double c = d1x * d2y - d1y * d2x;
        double dt = d1x * d2x + d1y * d2y;
        double den = c * c + dt * dt;
        if (den < 1e-24)
        {
            den = 1e-24;
        }
        res[0] = wrap_angle(atan2(c, dt) - value);
        g1x = (dt * d2y - c * d2x) / den;
        g1y = (-dt * d2x - c * d2y) / den;
        g2x = (-dt * d1y - c * d1x) / den;
        g2y = (dt * d1x - c * d1y) / den;
    }
    add_grad(j, 0, 2, g1x, g1y);
    add_grad(j, 4, 6, g2x, g2y);
}

/* Residual rows each record kind produces. */
static int kind_rows(int kind)
{
    switch (kind)
    {
    case LC_CON_COINCIDENT:
    case SOLVE_REC_SOFT:
        return 2;
    default:
        return 1;
    }
}

/* Whether the kind takes a second entity operand. */
static bool kind_uses_b(int kind)
{
    switch (kind)
    {
    case LC_CON_COINCIDENT:
    case LC_CON_DISTANCE:
    case LC_CON_PARALLEL:
    case LC_CON_PERPENDICULAR:
    case LC_CON_EQUAL_LENGTH:
    case LC_CON_ANGLE:
    case LC_CON_POINT_ON_LINE:
    case LC_CON_POINT_ON_CIRCLE:
    case LC_CON_TANGENT:
        return true;
    default:
        return false;
    }
}

static int point_slots(const lc_sketch_t *s, uint16_t id, int16_t *slot)
{
    uint16_t p = s->ents[id - 1].param;
    slot[0] = (int16_t)p;
    slot[1] = (int16_t)(p + 1);
    return 2;
}

/* Coordinate slots for one entity, in the fixed layout rec_eval expects:
 * POINT 2, LINE 4 (a, b), CIRCLE 3 (centre, radius), ARC 6 (centre, start, end). */
static int item_slots(const lc_sketch_t *s, uint16_t id, int16_t *slot)
{
    const lc_sketch_ent_t *e = &s->ents[id - 1];
    switch (e->type)
    {
    case LC_ENT_POINT:
        return point_slots(s, id, slot);
    case LC_ENT_LINE:
        point_slots(s, e->ref[0], slot);
        point_slots(s, e->ref[1], slot + 2);
        return 4;
    case LC_ENT_CIRCLE:
        point_slots(s, e->ref[0], slot);
        slot[2] = (int16_t)e->param;
        return 3;
    case LC_ENT_ARC:
        point_slots(s, e->ref[0], slot);
        point_slots(s, e->ref[1], slot + 2);
        point_slots(s, e->ref[2], slot + 4);
        return 6;
    default:
        return 0;
    }
}

static bool push_rec(const lc_sketch_t *s, int kind, uint16_t a, uint16_t b, double value, double tx, double ty)
{
    if (g_n_rec >= SOLVE_MAX_RECS)
    {
        return false;
    }
    rec_t *r = &g_rec[g_n_rec++];
    memset(r, 0, sizeof *r);
    r->kind = kind;
    r->value = value;
    r->tx = tx;
    r->ty = ty;
    r->n_rows = kind_rows(kind);
    r->ta = s->ents[a - 1].type;
    r->n_slots = item_slots(s, a, r->slot);
    if (kind_uses_b(kind))
    {
        r->tb = s->ents[b - 1].type;
        r->n_slots += item_slots(s, b, r->slot + r->n_slots);
    }
    return true;
}

static void mark_fixed(const lc_sketch_t *s, uint16_t point_id)
{
    uint16_t p = s->ents[point_id - 1].param;
    g_fixed[p] = true;
    g_fixed[p + 1] = true;
}

/* Builds one record per live constraint (FIX is handled by the fixed mask,
 * not a residual), one ARC_EQ per arc, and the optional soft pull. */
static bool build_recs(const lc_sketch_t *s, const lc_solve_opts_t *o)
{
    int rows = 0;
    g_n_rec = 0;
    for (int i = 0; i < s->n_cons; i++)
    {
        const lc_sketch_con_t *c = &s->cons[i];
        if (c->kind == LC_CON_NONE || c->kind == LC_CON_FIX)
        {
            continue;
        }
        if (!push_rec(s, c->kind, c->a, c->b, c->value, 0.0, 0.0))
        {
            return false;
        }
    }
    for (int i = 0; i < s->n_ents; i++)
    {
        if (s->ents[i].type == LC_ENT_ARC)
        {
            /* Implicit radius: the arc's start and end lie on one circle. */
            if (!push_rec(s, SOLVE_REC_ARC_EQ, (uint16_t)(i + 1), 0, 0.0, 0.0, 0.0))
            {
                return false;
            }
        }
    }
    if (o->soft_point >= 0)
    {
        if (!push_rec(s, SOLVE_REC_SOFT, (uint16_t)(o->soft_point + 1), 0, 0.0, o->tx, o->ty))
        {
            return false;
        }
    }
    for (int i = 0; i < g_n_rec; i++)
    {
        rows += kind_rows(g_rec[i].kind);
    }
    return rows <= LC_SKETCH_MAX_ROWS;
}

/* Residuals and analytic Jacobian of one record. q holds its gathered
 * coordinates in the layout documented at item_slots(). */
static void rec_eval(const rec_t *r, const double *q, double *res, double J[2][SOLVE_LOCAL])
{
    double *j0 = J[0];
    double *j1 = J[1];
    switch (r->kind)
    {
    case LC_CON_COINCIDENT:
        res[0] = q[0] - q[2];
        j0[0] = 1.0;
        j0[2] = -1.0;
        res[1] = q[1] - q[3];
        j1[1] = 1.0;
        j1[3] = -1.0;
        break;
    case LC_CON_HORIZONTAL:
        res[0] = q[1] - q[3];
        j0[1] = 1.0;
        j0[3] = -1.0;
        break;
    case LC_CON_VERTICAL:
        res[0] = q[0] - q[2];
        j0[0] = 1.0;
        j0[2] = -1.0;
        break;
    case LC_CON_PARALLEL:
    case LC_CON_PERPENDICULAR:
    case LC_CON_ANGLE:
        line_pair(r->kind, r->value, q, res, j0);
        break;
    case LC_CON_EQUAL_LENGTH:
        res[0] = seg_chain(q, j0, 0, 2, 1.0) - seg_chain(q, j0, 4, 6, -1.0);
        break;
    case LC_CON_DISTANCE:
    case LC_CON_LENGTH:
        res[0] = seg_chain(q, j0, 0, 2, 1.0) - r->value;
        break;
    case LC_CON_RADIUS:
        if (r->ta == LC_ENT_CIRCLE)
        {
            res[0] = q[2] - r->value;
            j0[2] = 1.0;
        }
        else
        {
            res[0] = seg_chain(q, j0, 0, 2, 1.0) - r->value;
        }
        break;
    case LC_CON_POINT_ON_LINE:
        res[0] = sdist(q, 0, 2, 4, j0);
        break;
    case LC_CON_POINT_ON_CIRCLE:
        if (r->tb == LC_ENT_CIRCLE)
        {
            res[0] = seg_chain(q, j0, 2, 0, 1.0) - q[4];
            j0[4] = -1.0;
        }
        else
        {
            /* Arc: |p - c| - |s - c|, the arc's implicit radius. */
            res[0] = seg_chain(q, j0, 2, 0, 1.0) - seg_chain(q, j0, 2, 4, -1.0);
        }
        break;
    case LC_CON_TANGENT:
        /* Distance from the centre to the line, minus the radius. */
        if (r->tb == LC_ENT_CIRCLE)
        {
            res[0] = sdist(q, 4, 0, 2, j0) - q[6];
            j0[6] = -1.0;
        }
        else
        {
            res[0] = sdist(q, 4, 0, 2, j0) - seg_chain(q, j0, 4, 6, -1.0);
        }
        break;
    case SOLVE_REC_ARC_EQ:
        res[0] = seg_chain(q, j0, 0, 2, 1.0) - seg_chain(q, j0, 0, 4, -1.0);
        break;
    case SOLVE_REC_SOFT:
        res[0] = SOLVE_SOFT_WEIGHT * (q[0] - r->tx);
        j0[0] = SOLVE_SOFT_WEIGHT;
        res[1] = SOLVE_SOFT_WEIGHT * (q[1] - r->ty);
        j1[1] = SOLVE_SOFT_WEIGHT;
        break;
    default:
        res[0] = 0.0;
        break;
    }
}

/* Evaluates one record and stores its rows with variable columns. Fixed
 * slots contribute to the residual but not to the Jacobian. */
static void eval_rec(const rec_t *r, const double *p)
{
    double q[SOLVE_LOCAL];
    double res[2] = {0.0, 0.0};
    double J[2][SOLVE_LOCAL];
    memset(J, 0, sizeof J);
    for (int k = 0; k < r->n_slots; k++)
    {
        q[k] = p[r->slot[k]];
    }
    rec_eval(r, q, res, J);
    for (int i = 0; i < r->n_rows; i++)
    {
        row_t *row = &g_row[r->first_row + i];
        row->res = res[i];
        row->soft = (r->kind == SOLVE_REC_SOFT);
        row->n = 0;
        for (int k = 0; k < r->n_slots; k++)
        {
            int gv = g_gv[r->slot[k]];
            if (gv < 0 || J[i][k] == 0.0)
            {
                continue;
            }
            row->col[row->n] = gv;
            row->val[row->n] = J[i][k];
            row->n++;
        }
    }
}

static void eval_block(const double *p, int b)
{
    int end = g_blk_rec0[b] + g_blk_nrec[b];
    for (int t = g_blk_rec0[b]; t < end; t++)
    {
        eval_rec(&g_rec[g_order[t]], p);
    }
}

/* Hard max |res| (soft rows excluded) and sum of squares over a block. */
static void block_norms(int b, double *hard, double *cost)
{
    double h = 0.0;
    double c = 0.0;
    int end = g_blk_r0[b] + g_blk_nr[b];
    for (int i = g_blk_r0[b]; i < end; i++)
    {
        double v = g_row[i].res;
        c += v * v;
        if (!g_row[i].soft && fabs(v) > h)
        {
            h = fabs(v);
        }
    }
    *hard = h;
    *cost = c;
}

/* Cholesky factor (lower, in place) and solve. x holds the rhs on entry and
 * the solution on exit. Returns false if m is not positive definite. */
static bool chol_solve(double *m, int n, double *x)
{
    for (int j = 0; j < n; j++)
    {
        double s = m[j * n + j];
        for (int k = 0; k < j; k++)
        {
            s -= m[j * n + k] * m[j * n + k];
        }
        if (!(s > 0.0))
        {
            return false;
        }
        double ljj = sqrt(s);
        m[j * n + j] = ljj;
        for (int i = j + 1; i < n; i++)
        {
            double t = m[i * n + j];
            for (int k = 0; k < j; k++)
            {
                t -= m[i * n + k] * m[j * n + k];
            }
            m[i * n + j] = t / ljj;
        }
    }
    for (int i = 0; i < n; i++)
    {
        double t = x[i];
        for (int k = 0; k < i; k++)
        {
            t -= m[i * n + k] * x[k];
        }
        x[i] = t / m[i * n + i];
    }
    for (int i = n - 1; i >= 0; i--)
    {
        double t = x[i];
        for (int k = i + 1; k < n; k++)
        {
            t -= m[k * n + i] * x[k];
        }
        x[i] = t / m[i * n + i];
    }
    return true;
}

/* Dot product of two sparse rows over shared variable columns. */
static double row_dot(const row_t *a, const row_t *b)
{
    double s = 0.0;
    for (int i = 0; i < a->n; i++)
    {
        for (int j = 0; j < b->n; j++)
        {
            if (a->col[i] == b->col[j])
            {
                s += a->val[i] * b->val[j];
            }
        }
    }
    return s;
}

/* One damped LM step for block b: solves for g_delta (per block variable). */
static bool lm_step(int b, double lambda)
{
    int nv = g_blk_nv[b];
    int v0 = g_blk_v0[b];
    int r0 = g_blk_r0[b];
    int nr = g_blk_nr[b];

    if (nr >= nv)
    {
        /* Normal equations (JtJ + lambda*D) delta = -Jt r, n = nv. */
        int n = nv;
        memset(g_mat, 0, sizeof(double) * n * n);
        for (int v = 0; v < n; v++)
        {
            g_rhs[v] = 0.0;
        }
        for (int i = r0; i < r0 + nr; i++)
        {
            const row_t *row = &g_row[i];
            for (int a = 0; a < row->n; a++)
            {
                int ia = row->col[a] - v0;
                g_rhs[ia] -= row->val[a] * row->res;
                for (int c = 0; c < row->n; c++)
                {
                    g_mat[ia * n + (row->col[c] - v0)] += row->val[a] * row->val[c];
                }
            }
        }
        for (int i = 0; i < n; i++)
        {
            double d = g_mat[i * n + i];
            g_mat[i * n + i] += lambda * (d > SOLVE_DIAG_FLOOR ? d : SOLVE_DIAG_FLOOR);
        }
        if (!chol_solve(g_mat, n, g_rhs))
        {
            return false;
        }
        memcpy(g_delta, g_rhs, sizeof(double) * n);
        return true;
    }

    /* Under-determined: delta = Jt y with (J Jt + lambda I) y = -r. This is the
     * minimum-norm step, so unconstrained geometry moves as little as possible. */
    int n = nr;
    memset(g_mat, 0, sizeof(double) * n * n);
    for (int i = 0; i < n; i++)
    {
        for (int k = 0; k <= i; k++)
        {
            double d = row_dot(&g_row[r0 + i], &g_row[r0 + k]);
            g_mat[i * n + k] = d;
            g_mat[k * n + i] = d;
        }
    }
    for (int i = 0; i < n; i++)
    {
        double d = g_mat[i * n + i];
        g_mat[i * n + i] += lambda * (d > SOLVE_DIAG_FLOOR ? d : SOLVE_DIAG_FLOOR);
        g_rhs[i] = -g_row[r0 + i].res;
    }
    if (!chol_solve(g_mat, n, g_rhs))
    {
        return false;
    }
    for (int v = 0; v < nv; v++)
    {
        g_delta[v] = 0.0;
    }
    for (int i = 0; i < n; i++)
    {
        const row_t *row = &g_row[r0 + i];
        for (int a = 0; a < row->n; a++)
        {
            g_delta[row->col[a] - v0] += row->val[a] * g_rhs[i];
        }
    }
    return true;
}

/* Levenberg-Marquardt on one block. Returns the iteration count. */
static int lm_block(double *p, int b)
{
    int nv = g_blk_nv[b];
    int v0 = g_blk_v0[b];
    int r0 = g_blk_r0[b];
    int nr = g_blk_nr[b];
    if (nv == 0 || nr == 0)
    {
        return 0;
    }
    bool has_soft = false;
    for (int i = r0; i < r0 + nr; i++)
    {
        has_soft = has_soft || g_row[i].soft;
    }

    double lambda = SOLVE_LAMBDA_START;
    double hard;
    double cost;
    double last_step = 1.0;
    int iters = 0;
    eval_block(p, b);
    block_norms(b, &hard, &cost);

    while (iters < SOLVE_MAX_ITER)
    {
        /* A soft pull is not a constraint, so keep going until the step stalls. */
        if (hard < SOLVE_CONV_TOL && (!has_soft || last_step < 1e-12))
        {
            break;
        }
        bool accepted = false;
        while (!accepted && iters < SOLVE_MAX_ITER && lambda <= SOLVE_LAMBDA_MAX)
        {
            iters++;
            if (!lm_step(b, lambda))
            {
                lambda *= 4.0;
                continue;
            }
            double step = 0.0;
            for (int v = 0; v < nv; v++)
            {
                int pi = g_var_param[v0 + v];
                g_old[v] = p[pi];
                p[pi] += g_delta[v];
                if (fabs(g_delta[v]) > step)
                {
                    step = fabs(g_delta[v]);
                }
            }
            eval_block(p, b);
            double hard_new;
            double cost_new;
            block_norms(b, &hard_new, &cost_new);
            if (cost_new < cost)
            {
                accepted = true;
                cost = cost_new;
                hard = hard_new;
                last_step = step;
                lambda /= 3.0;
                if (lambda < SOLVE_LAMBDA_MIN)
                {
                    lambda = SOLVE_LAMBDA_MIN;
                }
            }
            else
            {
                for (int v = 0; v < nv; v++)
                {
                    p[g_var_param[v0 + v]] = g_old[v];
                }
                eval_block(p, b);
                lambda *= 4.0;
            }
        }
        if (!accepted)
        {
            break;
        }
    }
    return iters;
}

/* Rank-based DOF of block b plus the free flag of each of its params, from its
 * hard rows at the current state. Modified Gram-Schmidt gives an orthonormal
 * basis Q of the row space (rows of Q live in g_mat, stride nv). The null-space
 * projector is P = I - Q^T Q, and row i of the null-space basis has norm
 * sqrt(P[i][i]), which is the free test. Rows that add nothing (norm below
 * SOLVE_RANK_TOL * max|J| after projection) are dependent and skipped. */
static int block_null(int b)
{
    int nv = g_blk_nv[b];
    int v0 = g_blk_v0[b];
    int r0 = g_blk_r0[b];
    int end = r0 + g_blk_nr[b];
    if (nv == 0)
    {
        return 0;
    }
    double maxabs = 0.0;
    for (int i = r0; i < end; i++)
    {
        const row_t *row = &g_row[i];
        for (int a = 0; a < row->n; a++)
        {
            if (!row->soft && fabs(row->val[a]) > maxabs)
            {
                maxabs = fabs(row->val[a]);
            }
        }
    }
    double tol = SOLVE_RANK_TOL * maxabs;

    int rank = 0;
    for (int i = r0; i < end; i++)
    {
        const row_t *row = &g_row[i];
        if (row->soft)
        {
            continue;
        }
        double v[LC_SKETCH_MAX_PARAMS];
        memset(v, 0, sizeof(double) * nv);
        for (int a = 0; a < row->n; a++)
        {
            v[row->col[a] - v0] += row->val[a];
        }
        /* Two projection passes keep the basis orthogonal despite rounding. */
        for (int pass = 0; pass < 2; pass++)
        {
            for (int k = 0; k < rank; k++)
            {
                const double *q = &g_mat[k * nv];
                double d = 0.0;
                for (int j = 0; j < nv; j++)
                {
                    d += q[j] * v[j];
                }
                for (int j = 0; j < nv; j++)
                {
                    v[j] -= d * q[j];
                }
            }
        }
        double norm2 = 0.0;
        for (int j = 0; j < nv; j++)
        {
            norm2 += v[j] * v[j];
        }
        double norm = sqrt(norm2);
        if (!(norm > tol))
        {
            continue;
        }
        double *q = &g_mat[rank * nv];
        for (int j = 0; j < nv; j++)
        {
            q[j] = v[j] / norm;
        }
        rank++;
    }

    for (int v = 0; v < nv; v++)
    {
        double s2 = 0.0;
        for (int k = 0; k < rank; k++)
        {
            double q = g_mat[k * nv + v];
            s2 += q * q;
        }
        g_pfree[g_var_param[v0 + v]] = (1.0 - s2) > SOLVE_FREE_SQ;
    }
    return nv - rank;
}

/* A point's two coordinate params (x at p, y at p + 1). */
static bool pair_free(uint16_t p)
{
    return g_pfree[p] || g_pfree[p + 1];
}

/* An entity is free when any param it owns is free: a point's coordinates, a
 * circle's radius and centre, or the coordinates of the points a line or arc uses. */
static bool ent_is_free(const lc_sketch_t *s, const lc_sketch_ent_t *e)
{
    int n = 0;
    bool f = false;
    switch (e->type)
    {
    case LC_ENT_POINT:
        return pair_free(e->param);
    case LC_ENT_CIRCLE:
        f = g_pfree[e->param];
        n = 1;
        break;
    case LC_ENT_LINE:
        n = 2;
        break;
    case LC_ENT_ARC:
        n = 3;
        break;
    default:
        return false;
    }
    for (int k = 0; k < n; k++)
    {
        f = f || pair_free(s->ents[e->ref[k] - 1].param);
    }
    return f;
}

/* Union-find on params, then renumber into blocks so each block's unknowns
 * and rows form contiguous ranges. */
static void build_blocks(const lc_sketch_t *s)
{
    int np = s->n_params;
    int nb = 0;
    int run = 0;
    int cursor[SOLVE_MAX_BLOCKS];
    int rec_cursor[SOLVE_MAX_BLOCKS];

    for (int i = 0; i < np; i++)
    {
        g_uf[i] = i;
        g_root_blk[i] = -1;
    }
    for (int r = 0; r < g_n_rec; r++)
    {
        rec_t *rec = &g_rec[r];
        int first = -1;
        for (int k = 0; k < rec->n_slots; k++)
        {
            int p = rec->slot[k];
            if (g_fixed[p])
            {
                continue;
            }
            if (first < 0)
            {
                first = p;
            }
            else
            {
                unite(first, p);
            }
        }
        rec->first_free = first;
    }
    for (int i = 0; i < np; i++)
    {
        if (g_fixed[i])
        {
            g_param_blk[i] = -1;
            continue;
        }
        int root = find_root(i);
        if (g_root_blk[root] < 0)
        {
            g_root_blk[root] = nb++;
        }
        g_param_blk[i] = g_root_blk[root];
    }
    g_n_blk = nb;

    for (int b = 0; b <= nb; b++)
    {
        g_blk_nv[b] = 0;
        g_blk_nrec[b] = 0;
        g_blk_nr[b] = 0;
    }
    for (int r = 0; r < g_n_rec; r++)
    {
        rec_t *rec = &g_rec[r];
        rec->block = rec->first_free < 0 ? nb : g_param_blk[rec->first_free];
        g_blk_nrec[rec->block]++;
    }
    for (int i = 0; i < np; i++)
    {
        if (!g_fixed[i])
        {
            g_blk_nv[g_param_blk[i]]++;
        }
    }

    run = 0;
    for (int b = 0; b <= nb; b++)
    {
        g_blk_v0[b] = run;
        cursor[b] = run;
        run += g_blk_nv[b];
    }
    for (int i = 0; i < np; i++)
    {
        if (g_fixed[i])
        {
            g_gv[i] = -1;
            continue;
        }
        int b = g_param_blk[i];
        g_gv[i] = cursor[b]++;
        g_var_param[g_gv[i]] = i;
    }

    run = 0;
    for (int b = 0; b <= nb; b++)
    {
        g_blk_rec0[b] = run;
        rec_cursor[b] = run;
        run += g_blk_nrec[b];
    }
    for (int r = 0; r < g_n_rec; r++)
    {
        g_order[rec_cursor[g_rec[r].block]++] = r;
    }

    /* Rows follow the record order, so each block's rows are contiguous. */
    int row_run = 0;
    for (int b = 0; b <= nb; b++)
    {
        g_blk_r0[b] = row_run;
        for (int t = g_blk_rec0[b]; t < g_blk_rec0[b] + g_blk_nrec[b]; t++)
        {
            rec_t *rec = &g_rec[g_order[t]];
            rec->first_row = row_run;
            row_run += rec->n_rows;
        }
        g_blk_nr[b] = row_run - g_blk_r0[b];
    }
}

/***************************************************************************
 ** MARK: PUBLIC FUNCTIONS
 ***************************************************************************/

lc_solve_result_t sketch_solve_core(lc_sketch_t *s, const lc_solve_opts_t *opts)
{
    lc_solve_opts_t none = {-1, -1, 0.0, 0.0};
    const lc_solve_opts_t *o = opts ? opts : &none;
    lc_solve_result_t out = {LC_SOLVE_FAILED, 0, 0, 0.0};

    memset(g_fixed, 0, sizeof(bool) * s->n_params);
    memset(g_pfree, 0, sizeof(bool) * s->n_params);
    for (int i = 0; i < s->n_cons; i++)
    {
        const lc_sketch_con_t *c = &s->cons[i];
        if (c->kind == LC_CON_FIX && c->a >= 1 && c->a <= s->n_ents)
        {
            mark_fixed(s, c->a);
        }
    }
    if (o->pin_point >= 0)
    {
        mark_fixed(s, (uint16_t)(o->pin_point + 1));
    }

    if (!build_recs(s, o))
    {
        return out;
    }
    build_blocks(s);

    int total_iters = 0;
    for (int b = 0; b < g_n_blk; b++)
    {
        total_iters += lm_block(s->params, b);
    }

    /* Re-evaluate at the final state so the residual and rank are exact. */
    double hard_max = 0.0;
    for (int b = 0; b <= g_n_blk; b++)
    {
        eval_block(s->params, b);
        double h;
        double c;
        block_norms(b, &h, &c);
        if (h > hard_max)
        {
            hard_max = h;
        }
    }
    int dof = 0;
    for (int b = 0; b < g_n_blk; b++)
    {
        dof += block_null(b);
    }
    for (int i = 0; i < s->n_ents; i++)
    {
        s->ents[i].is_free = ent_is_free(s, &s->ents[i]);
    }

    double tol = (o->soft_point >= 0) ? SOLVE_SOFT_CONFLICT_TOL : SOLVE_CONFLICT_TOL;
    out.residual = hard_max;
    out.dof = dof;
    out.iterations = total_iters;
    if (hard_max > tol)
    {
        out.status = LC_SOLVE_CONFLICT;
    }
    else
    {
        out.status = dof > 0 ? LC_SOLVE_UNDER : LC_SOLVE_OK;
    }
    return out;
}
