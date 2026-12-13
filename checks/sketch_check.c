/*******************************************************************************
 * File:        sketch_check.c
 * Module:      checks
 * Author:      SH
 * Created:     2026-12-13
 * License:     MIT
 * Description: Regression check for the sketch solver. Covers a constrained
 *              rectangle (solve, edit, DOF, conflict), tangency, an arc with
 *              perpendicular radii, drag with a soft pull, and a timed batch
 *              of 32 rectangles. Exit code 0 = all cases pass.
 ******************************************************************************/

/***************************************************************************
 ** MARK: INCLUDES
 ***************************************************************************/
#include <math.h>
#include <stdio.h>
#include <time.h>

#include <lc_sketch.h>

/***************************************************************************
 ** MARK: CONSTANTS & MACROS
 ***************************************************************************/
#define CHECK_TIME_BUDGET_MS 20.0
#define CHECK_RECTS 32

/***************************************************************************
 ** MARK: TYPEDEFS
 ***************************************************************************/
typedef struct
{
    lc_ent_t p[4];   /* bottom-left, bottom-right, top-right, top-left */
    lc_ent_t l[4];   /* bottom, right, top, left */
    lc_con_t width;  /* LENGTH on bottom */
    lc_con_t height; /* LENGTH on right */
} rect_t;

/***************************************************************************
 ** MARK: STATIC VARIABLES
 ***************************************************************************/
static int g_fail;
static lc_sketch_t g_s;
static const lc_ent_t NONE_ENT = {0};

/***************************************************************************
 ** MARK: STATIC FUNCTION DEFS
 ***************************************************************************/

static void expect(const char *name, int ok)
{
    printf("%-44s %s\n", name, ok ? "PASS" : "FAIL");
    if (!ok)
    {
        g_fail++;
    }
}

static int near(double a, double b, double tol)
{
    return fabs(a - b) <= tol;
}

/* Corner positions from the solved sketch. */
static void corner(const lc_sketch_t *s, lc_ent_t p, double *x, double *y)
{
    lc_sketch_point_pos(s, p, x, y);
}

/* Builds a rectangle from guessed corner coordinates g[8] (x0,y0,..,x3,y3).
 * Corner 0 is fixed, so its guess must already be the intended position. */
static void build_rect(lc_sketch_t *s, rect_t *r, const double g[8], int with_height, double w, double h)
{
    r->p[0] = lc_sketch_point(s, g[0], g[1]);
    r->p[1] = lc_sketch_point(s, g[2], g[3]);
    r->p[2] = lc_sketch_point(s, g[4], g[5]);
    r->p[3] = lc_sketch_point(s, g[6], g[7]);
    r->l[0] = lc_sketch_line(s, r->p[0], r->p[1]);
    r->l[1] = lc_sketch_line(s, r->p[1], r->p[2]);
    r->l[2] = lc_sketch_line(s, r->p[2], r->p[3]);
    r->l[3] = lc_sketch_line(s, r->p[3], r->p[0]);
    lc_sketch_constrain(s, LC_CON_FIX, r->p[0], NONE_ENT, 0.0);
    lc_sketch_constrain(s, LC_CON_HORIZONTAL, r->l[0], NONE_ENT, 0.0);
    lc_sketch_constrain(s, LC_CON_HORIZONTAL, r->l[2], NONE_ENT, 0.0);
    lc_sketch_constrain(s, LC_CON_VERTICAL, r->l[1], NONE_ENT, 0.0);
    lc_sketch_constrain(s, LC_CON_VERTICAL, r->l[3], NONE_ENT, 0.0);
    r->width = lc_sketch_constrain(s, LC_CON_LENGTH, r->l[0], NONE_ENT, w);
    r->height = with_height ? lc_sketch_constrain(s, LC_CON_LENGTH, r->l[1], NONE_ENT, h) : (lc_con_t){0};
}

static int rect_is_exact(const lc_sketch_t *s, const rect_t *r, double w, double h)
{
    double ex[4] = {0.0, w, w, 0.0};
    double ey[4] = {0.0, 0.0, h, h};
    for (int i = 0; i < 4; i++)
    {
        double x;
        double y;
        corner(s, r->p[i], &x, &y);
        if (!near(x, ex[i], 1e-9) || !near(y, ey[i], 1e-9))
        {
            return 0;
        }
    }
    return 1;
}

static double ms_since(clock_t t0)
{
    return 1000.0 * (double)(clock() - t0) / (double)CLOCKS_PER_SEC;
}

/* Deterministic pseudo-random in [-1, 1] so runs are repeatable. */
static double rnd(unsigned *seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return ((double)(*seed >> 8) / (double)(1u << 24)) * 2.0 - 1.0;
}

/***************************************************************************
 ** MARK: PUBLIC FUNCTIONS
 ***************************************************************************/

int main(void)
{
    rect_t r;
    lc_solve_result_t res;
    double x;
    double y;

    /* 1. Rectangle from a skewed guess: corner 0 fixed, width 3, height 2. */
    {
        lc_sketch_init(&g_s);
        const double g[8] = {0.0, 0.0, 3.4, 0.3, 2.6, 2.4, -0.3, 2.1};
        build_rect(&g_s, &r, g, 1, 3.0, 2.0);
        res = lc_sketch_solve(&g_s);
        expect("1 rectangle solves exactly, dof 0",
               res.status == LC_SOLVE_OK && res.dof == 0 && rect_is_exact(&g_s, &r, 3.0, 2.0));
    }

    /* 2. Width to 5: corners follow. */
    {
        lc_sketch_set_value(&g_s, r.width, 5.0);
        res = lc_sketch_solve(&g_s);
        expect("2 set width 5 updates corners",
               res.status == LC_SOLVE_OK && rect_is_exact(&g_s, &r, 5.0, 2.0));
    }

    /* 3. Remove height: one DOF left. */
    {
        lc_sketch_remove_constraint(&g_s, r.height);
        res = lc_sketch_solve(&g_s);
        expect("3 remove height gives UNDER dof 1", res.status == LC_SOLVE_UNDER && res.dof == 1);
    }

    /* 4. Horizontal, vertical and length 1 on one line is inconsistent. */
    {
        lc_sketch_init(&g_s);
        lc_ent_t a = lc_sketch_point(&g_s, 0.0, 0.0);
        lc_ent_t b = lc_sketch_point(&g_s, 0.6, 0.2);
        lc_ent_t l = lc_sketch_line(&g_s, a, b);
        lc_sketch_constrain(&g_s, LC_CON_HORIZONTAL, l, NONE_ENT, 0.0);
        lc_sketch_constrain(&g_s, LC_CON_VERTICAL, l, NONE_ENT, 0.0);
        lc_sketch_constrain(&g_s, LC_CON_LENGTH, l, NONE_ENT, 1.0);
        res = lc_sketch_solve(&g_s);
        expect("4 H + V + length 1 reports CONFLICT", res.status == LC_SOLVE_CONFLICT);
    }

    /* 5. Line tangent to a radius-2 circle at a fixed origin, through (5,0). */
    {
        lc_sketch_init(&g_s);
        lc_ent_t o = lc_sketch_point(&g_s, 0.0, 0.0);
        lc_ent_t p = lc_sketch_point(&g_s, 5.0, 0.0);
        lc_ent_t q = lc_sketch_point(&g_s, 4.0, 3.0);
        lc_ent_t c = lc_sketch_circle(&g_s, o, 2.5);
        lc_ent_t l = lc_sketch_line(&g_s, p, q);
        lc_sketch_constrain(&g_s, LC_CON_FIX, o, NONE_ENT, 0.0);
        lc_sketch_constrain(&g_s, LC_CON_FIX, p, NONE_ENT, 0.0);
        lc_sketch_constrain(&g_s, LC_CON_RADIUS, c, NONE_ENT, 2.0);
        lc_sketch_constrain(&g_s, LC_CON_TANGENT, l, c, 0.0);
        res = lc_sketch_solve(&g_s);
        double qx;
        double qy;
        corner(&g_s, q, &qx, &qy);
        /* Distance from the origin to line P->Q: |cross(Q-P, O-P)| / |Q-P|,
         * with P = (5,0) and O-P = (-5,0), so the cross product is 5*dy. */
        double dx = qx - 5.0;
        double dy = qy;
        double dist = fabs(5.0 * dy) / sqrt(dx * dx + dy * dy);
        expect("5 tangent line at distance 2 from centre",
               res.status != LC_SOLVE_FAILED && near(dist, 2.0, 1e-9) && res.residual < 1e-9);
    }

    /* 6. Arc: fixed centre, start (1,0), perpendicular radii, radius 1. End lands on (0,+-1). */
    {
        lc_sketch_init(&g_s);
        lc_ent_t c = lc_sketch_point(&g_s, 0.0, 0.0);
        lc_ent_t s = lc_sketch_point(&g_s, 1.0, 0.0);
        lc_ent_t e = lc_sketch_point(&g_s, 0.5, 0.8);
        lc_ent_t arc = lc_sketch_arc(&g_s, c, s, e);
        lc_ent_t l1 = lc_sketch_line(&g_s, c, s);
        lc_ent_t l2 = lc_sketch_line(&g_s, c, e);
        lc_sketch_constrain(&g_s, LC_CON_FIX, c, NONE_ENT, 0.0);
        lc_sketch_constrain(&g_s, LC_CON_FIX, s, NONE_ENT, 0.0);
        lc_sketch_constrain(&g_s, LC_CON_PERPENDICULAR, l1, l2, 0.0);
        lc_sketch_constrain(&g_s, LC_CON_RADIUS, arc, NONE_ENT, 1.0);
        res = lc_sketch_solve(&g_s);
        double ex;
        double ey;
        corner(&g_s, e, &ex, &ey);
        double rs = lc_sketch_radius(&g_s, arc);
        double re = sqrt(ex * ex + ey * ey);
        expect("6 arc end at (0,+-1), |c-s| = |c-e|",
               res.status == LC_SOLVE_OK && near(ex, 0.0, 1e-9) && near(fabs(ey), 1.0, 1e-9) &&
                   near(rs, re, 1e-9));
    }

    /* 7a. Drag a corner of the fully defined rectangle: it stays put. */
    {
        lc_sketch_init(&g_s);
        const double g[8] = {0.0, 0.0, 3.0, 0.0, 3.0, 2.0, 0.0, 2.0};
        build_rect(&g_s, &r, g, 1, 3.0, 2.0);
        res = lc_sketch_drag(&g_s, r.p[2], 3.5, 2.5);
        corner(&g_s, r.p[2], &x, &y);
        expect("7a drag fixed corner stays put",
               res.status != LC_SOLVE_FAILED && near(x, 3.0, 1e-3) && near(y, 2.0, 1e-3));
    }

    /* 7b. Drag a corner after removing the height: the height follows. */
    {
        lc_sketch_init(&g_s);
        const double g[8] = {0.0, 0.0, 3.0, 0.0, 3.0, 2.0, 0.0, 2.0};
        build_rect(&g_s, &r, g, 0, 3.0, 2.0);
        res = lc_sketch_drag(&g_s, r.p[2], 3.5, 2.5);
        corner(&g_s, r.p[2], &x, &y);
        double tx;
        double ty;
        corner(&g_s, r.p[3], &tx, &ty);
        expect("7b drag after height removal: height follows",
               res.status != LC_SOLVE_FAILED && near(x, 3.0, 1e-3) && near(y, 2.5, 1e-3) &&
                   near(ty, 2.5, 1e-3));
    }

    /* 8. 32 independent rectangles from perturbed guesses, timed. */
    {
        lc_sketch_init(&g_s);
        unsigned seed = 12345u;
        rect_t rects[CHECK_RECTS];
        for (int i = 0; i < CHECK_RECTS; i++)
        {
            double g[8] = {0.0, 0.0, 3.0, 0.0, 3.0, 2.0, 0.0, 2.0};
            for (int k = 2; k < 8; k++)
            {
                g[k] += 0.2 * rnd(&seed);
            }
            build_rect(&g_s, &rects[i], g, 1, 3.0, 2.0);
        }
        clock_t t0 = clock();
        res = lc_sketch_solve(&g_s);
        double ms = ms_since(t0);
        int all_exact = 1;
        for (int i = 0; i < CHECK_RECTS; i++)
        {
            all_exact = all_exact && rect_is_exact(&g_s, &rects[i], 3.0, 2.0);
        }
        printf("    8 solve time: %.3f ms for %d rectangles (%d params, %d ents, %d cons)\n", ms,
               CHECK_RECTS, g_s.n_params, g_s.n_ents, g_s.n_cons);
        expect("8 batch solves exactly within 20 ms",
               res.status == LC_SOLVE_OK && res.dof == 0 && all_exact && ms < CHECK_TIME_BUDGET_MS);
    }

    printf("sketch_check: %s (%d failing)\n", g_fail ? "FAIL" : "PASS", g_fail);
    return g_fail ? 1 : 0;
}
