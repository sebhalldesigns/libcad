/*******************************************************************************
 * File:        lc_api_check.c
 * Module:      checks
 * Author:      SH
 * Created:     2026-12-13
 * License:     MIT
 * Description: Check of the plain-C libcad API (and that libcad.h is C-clean):
 *              primitives, booleans, extrude, revolve, tessellation, volume.
 *              Exit code 0 = all pass.
 ******************************************************************************/

/***************************************************************************
 ** MARK: INCLUDES
 ***************************************************************************/

#include <libcad.h>

#include <math.h>
#include <stdio.h>

/***************************************************************************
 ** MARK: CONSTANTS & MACROS
 ***************************************************************************/

#define PI 3.14159265358979323846
#define TOL 1e-6

/***************************************************************************
 ** MARK: TYPEDEFS
 ***************************************************************************/

/***************************************************************************
 ** MARK: STATIC VARIABLES
 ***************************************************************************/

static int g_fail;

/***************************************************************************
 ** MARK: STATIC FUNCTION DEFS
 ***************************************************************************/

static void report(const char *name, bool ok, double got, double want)
{
    printf("%s %-22s got %.9g want %.9g\n", ok ? "ok  " : "FAIL", name, got, want);
    if (!ok)
    {
        g_fail++;
    }
}

static void check_vol(const char *name, lc_status_t st, lc_shape_t s, double want)
{
    double v = 0;
    if (st != LC_OK || lc_volume(s, &v) != LC_OK)
    {
        report(name, false, v, want);
        return;
    }
    report(name, fabs(v - want) <= TOL * fabs(want), v, want);
}

static lc_seg_t line(double x0, double y0, double x1, double y1)
{
    lc_seg_t s = {LC_SEG_LINE, x0, y0, x1, y1, 0, 0, true};
    return s;
}

/***************************************************************************
 ** MARK: PUBLIC FUNCTIONS
 ***************************************************************************/

int main(void)
{
    lc_init();

    lc_shape_t box = {0}, cyl = {0}, big = {0}, hole = {0}, r = {0};
    check_vol("box_1x2x3", lc_box(1, 2, 3, &box), box, 6.0);
    check_vol("cylinder_r1_h2", lc_cylinder(1, 2, &cyl), cyl, 2 * PI);

    lc_status_t st = lc_box(4, 4, 4, &big);
    st = st == LC_OK ? lc_cylinder(1, 4, &hole) : st;
    st = st == LC_OK ? lc_translate(hole, 2, 2, 0) : st;
    st = st == LC_OK ? lc_boolean(big, hole, LC_BOOL_SUBTRACT, &r) : st;
    check_vol("box_minus_cylinder", st, r, 64 - 4 * PI);
    lc_shape_free(big);
    lc_shape_free(hole);
    lc_shape_free(r);

    lc_shape_t a = {0}, b = {0};
    st = lc_box(1, 1, 1, &a);
    st = st == LC_OK ? lc_box(1, 1, 1, &b) : st;
    st = st == LC_OK ? lc_translate(b, 0.5, 0, 0) : st;
    st = st == LC_OK ? lc_boolean(a, b, LC_BOOL_UNION, &r) : st;
    check_vol("union_boxes", st, r, 1.5);
    lc_shape_free(a);
    lc_shape_free(b);
    lc_shape_free(r);

    const lc_plane_t xy = {{0, 0, 0}, {1, 0, 0}, {0, 0, 1}};
    const lc_seg_t sq[4] = {line(0, 0, 1, 0), line(1, 0, 1, 1), line(1, 1, 0, 1), line(0, 1, 0, 0)};
    check_vol("extrude_square", lc_extrude(&xy, sq, 4, 2.0, &r), r, 2.0);
    lc_shape_free(r);

    /* D: line from (0,-1) to (0,1), then ccw... semicircle about the origin through (1,0) */
    lc_seg_t d[2] = {line(0, -1, 0, 1), {LC_SEG_ARC, 0, 1, 0, -1, 0, 0, false}};
    check_vol("extrude_D", lc_extrude(&xy, d, 2, 1.0, &r), r, PI / 2);
    lc_shape_free(r);

    /* Plane with x = world X, normal = -Y so plane y = world Z; revolve about plane y axis. */
    const lc_plane_t xz = {{0, 0, 0}, {1, 0, 0}, {0, -1, 0}};
    const lc_seg_t rc[4] = {line(1, 0, 2, 0), line(2, 0, 2, 1), line(2, 1, 1, 1), line(1, 1, 1, 0)};
    const double ao[2] = {0, 0}, ad[2] = {0, 1};
    check_vol("revolve_rect", lc_revolve(&xz, rc, 4, ao, ad, 2 * PI, &r), r, 3 * PI);
    lc_shape_free(r);

    lc_mesh_t m;
    bool ok = lc_tessellate(box, 0.1, &m) == LC_OK && m.vertex_count > 0 && m.index_count > 0 && m.index_count % 3 == 0;
    for (uint32_t i = 0; ok && i < m.index_count; i++)
    {
        ok = m.indices[i] < m.vertex_count;
    }
    for (uint32_t i = 0; ok && i < m.vertex_count; i++)
    {
        const float *n = &m.normals[3 * i];
        ok = fabs(sqrt((double)n[0] * n[0] + (double)n[1] * n[1] + (double)n[2] * n[2]) - 1.0) < 1e-3;
    }
    report("tessellate_box", ok, m.vertex_count, m.index_count);
    lc_mesh_free(&m);

    lc_shape_free(box);
    lc_shape_free(cyl);
    lc_shutdown();
    printf(g_fail ? "FAILED (%d)\n" : "PASS\n", g_fail);
    return g_fail ? 1 : 0;
}
