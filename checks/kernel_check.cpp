/*******************************************************************************
 * File:        kernel_check.cpp
 * Module:      checks
 * Author:      SH
 * Created:     2026-12-12
 * License:     MIT
 * Description: Regression check for the B-rep kernel. Builds a fixed set of
 *              solids through the root-set features (primitives, extrude,
 *              revolve, sweep, booleans, fillet/chamfer, shell, section,
 *              build-from-faces), records validity, topology counts, surface
 *              histogram, mass properties and a 0.05 chord tessellation count
 *              and compares them against golden values. Exit code 0 = match.
 *              `kernel_check --print` emits the golden table rows instead.
 *              Must give the same result natively and under node (wasm).
 ******************************************************************************/

/***************************************************************************
 ** MARK: INCLUDES
 ***************************************************************************/

#include <SmApiBrep.h>
#include <SmApiGeneral.h>
#include <SmApiPrimitives.h>
#include <SmApiQueries.h>
#include <SmApiFillets.h>
#include <SmApiCurves.h>
#include <SmApiPolygons.h>
#include <SmApiIntersectors.h>
#include <SmApiTrimmedSurfaces.h>
#include <SmBrep.h>
#include <SmRegion.h>
#include <SmPointClass.h>
#include <SmPoly.h>
#include <SmFace.h>
#include <SmEdge.h>
#include <SmVertex.h>
#include <SmSurface.h>
#include <SmPlane.h>
#include <SmCone.h>
#include <SmCylinder.h>
#include <SmSphere.h>
#include <SmTorus.h>
#include <SmBSplineSurface.h>
#include <SmBSplineCurve.h>
#include <SmCircle.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

/***************************************************************************
 ** MARK: CONSTANTS & MACROS
 ***************************************************************************/

#define PI 3.14159265358979323846
#define CHORD_TOL 0.05
#define MP_ACCURACY 1e-3
#define REL_TOL 1e-6    /* exact-ish quantities (psum) */
#define MP_TOL (5 * MP_ACCURACY) /* adaptive integration: last-bit libm differences move results by ~accuracy */
#define ANALYTIC_TOL 2e-3

/***************************************************************************
 ** MARK: TYPEDEFS
 ***************************************************************************/

enum
{
    ST_PLANE, ST_CYL, ST_CONE, ST_SPH, ST_TORUS, ST_NURBS, ST_OTHER, ST_COUNT
};

typedef struct
{
    std::string name;
    int valid0, valid2;
    unsigned long faces, edges, verts;
    int surf[ST_COUNT];
    int loops, occurrences;      /* topology traversal: loops and edge occurrences over all faces */
    int cur[4];                  /* edge curve histogram: line, circle, bspline, other */
    double psum;                 /* sum of analytic/NURBS parameters read back (STEP writer view) */
    int mp_ok;
    double vol, area, cx, cy, cz, ixx, iyy, izz;
    long tris;
    double analytic;             /* expected volume from first principles, < 0 if unknown */
} rec_t;

/***************************************************************************
 ** MARK: STATIC VARIABLES
 ***************************************************************************/

static std::vector<rec_t> g_recs;
static int g_fail = 0;
static double g_t[4]; /* seconds: validity, mass props, tessellation, total */

static double now_s(void)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

/* Golden table, generated with `kernel_check --print`. */
static const rec_t g_golden[] =
{
/*GOLDEN_BEGIN*/
{"p_box", 1, 1, 6u, 12u, 8u, {6,0,0,0,0,0,0}, 6, 24, {12,0,0,0}, 35, 1, 1000, 700, 10, 5, 2.5, 41666.6666667, 141666.666667, 166666.666667, 12, 1000},
{"p_cylinder", 1, 1, 3u, 3u, 2u, {2,1,0,0,0,0,0}, 3, 6, {1,2,0,0}, 27, 1, 942.478008497, 534.20043963, -9.73867236855e-06, 9.73867236332e-06, 6, 51129.4708429, 51129.4708429, 11781.05287, 124, 942.477796077},
{"p_cone", 1, 1, 3u, 3u, 2u, {2,0,1,0,0,0,0}, 3, 6, {1,2,0,0}, 36, 1, 544.558373236, 396.301469613, 1.92455203648e-05, 3.10525507394e-05, 3.4614389314, 13094.631586, 13093.9497374, 6083.0141766, 124, 544.542726622},
{"p_sphere", 1, 1, 1u, 1u, 2u, {0,0,0,1,0,0,0}, 1, 2, {0,1,0,0}, 14, 1, 1437.05020146, 615.913960692, 0.999933816872, 2.00022543212, 3.00002217361, 46852.248147, 42533.8555108, 35352.8199877, 960, 1436.75504024},
{"p_torus", 1, 1, 1u, 2u, 1u, {0,0,0,0,1,0,0}, 1, 4, {0,2,0,0}, 29, 1, 1776.12837502, 1184.38495471, -9.89055736118e-05, -0.000241297412727, 0.000503389388817, 98794.02194, 98798.3408751, 189601.558951, 3888, 1776.5287922},
{"a0_plate", 1, 1, 6u, 12u, 8u, {6,0,0,0,0,0,0}, 6, 24, {12,0,0,0}, 165, 1, 30000, 13600, 50, 30, 2.5, 36250000, 100250000, 136000000, 12, 30000},
{"a1_plate_holes", 1, 1, 10u, 24u, 16u, {6,4,0,0,0,0,0}, 18, 48, {16,8,0,0}, 195, 1, 29607.297903, 13757.1633614, 49.9999984951, 29.9999979508, 2.50000004397, 35702611.0417, 98571629.9073, 133780785.971, 540, 29607.3009183},
{"a2_plate_boss", 1, 1, 12u, 27u, 18u, {7,5,0,0,0,0,0}, 21, 54, {17,10,0,0}, 240, 1, 32748.8876169, 14385.5560938, 49.9999910052, 30.00000163, 3.21947311167, 38948926.9054, 106844456.271, 144619249.739, 796, 32748.8935719},
{"a5_box_chamfer_all", 1, 1, 18u, 48u, 32u, {18,0,0,0,0,0,0}, 18, 96, {0,0,48,0}, 553.705627, 1, 7776.97056275, 2198.26580182, 10, 10, 10, 2057377.47055, 2057377.47056, 2057377.47056, 60, -1},
{"a3_fillet_r3", 1, 1, 16u, 39u, 26u, {7,5,4,0,0,0,0}, 25, 78, {21,18,0,0}, 308, 1, 32710.2624276, 14344.2674286, 49.999992998, 29.9999976362, 3.22032273145, 38880598.6488, 106653565.629, 144360674.568, 924, 32710.2652413},
{"a4_chamfer_3", 1, 1, 16u, 39u, 26u, {11,5,0,0,0,0,0}, 25, 78, {13,10,16,0}, 569.788889, 1, 32658.8876172, 14314.3228674, 49.9999909805, 30.0000016344, 3.22145580567, 38791441.9057, 106402571.272, 144021379.74, 812, 32658.8935719},
{"b1_coplanar_face_union", 1, 1, 6u, 12u, 8u, {6,0,0,0,0,0,0}, 6, 24, {12,0,0,0}, 40, 1, 2000, 1000, 10, 5, 5, 133333.333333, 333333.333333, 333333.333333, 12, 2000},
{"b2_coincident_top_union", 1, 1, 10u, 24u, 16u, {10,0,0,0,0,0,0}, 10, 48, {24,0,0,0}, 90, 1, 7000, 2600, 15, 15, 5, 2266666.66667, 2266666.66667, 4066666.66667, 28, 7000},
{"b3_axis_on_face_subtract", 1, 1, 9u, 21u, 14u, {7,2,0,0,0,0,0}, 9, 42, {17,4,0,0}, 90, 1, 7214.59088876, 2435.61831229, 10.8576208039, 10.0000018327, 9.99999370298, 1945161.86654, 2023701.79052, 2044974.57061, 80, 7214.6018366},
{"b4_cyl_cyl_90", 1, 1, 8u, 15u, 9u, {4,4,0,0,0,0,0}, 8, 30, {4,4,0,7}, 120, 1, 5616.56847465, 2427.23138775, 9.93571392738e-05, 1.94031555539e-05, 1.74290573959e-05, 470006.477695, 868146.065455, 470014.278205, 376, 5616.51864051},
{"b4_cyl_cyl_37", 1, 1, 8u, 15u, 9u, {4,4,0,0,0,0,0}, 8, 30, {4,4,0,7}, 120, 1, 5175.65457612, 2162.73457492, 0.000112548189178, 1.74463028057e-05, 0.000296353154889, 693507.882011, 836266.237485, 210219.670235, 408, 5175.4252131},
{"b5_sphere_box_intersect", 1, 1, 14u, 36u, 24u, {6,0,0,8,0,0,0}, 14, 72, {12,24,0,0}, 308, 1, 1727.56876448, 861.561890105, -3.59662603587e-16, -5.78677912599e-16, -2.10737391836e-11, 41442.6862678, 41442.6862678, 41442.6862535, 60, -1},
{"b6_sphere_box_subtract", 1, 1, 2u, 2u, 2u, {1,0,0,1,0,0,0}, 2, 4, {0,2,0,0}, 30, 1, 2094.69098422, 942.601708157, -3.75032343208, -2.11592656857e-05, 3.22032772635e-05, 83782.0485027, 83793.4995128, 83788.4472031, 1662, 2094.39510239},
{"e1_extrude_profile_hole", 1, 1, 11u, 27u, 18u, {6,1,0,0,0,0,4}, 13, 54, {9,2,16,0}, 153, 1, 8677.2788681, 3261.01939115, 20.0000373812, 11.9999746218, 5.00000176816, 1977641.70506, 4985051.65099, 6384207.79132, 272, 8677.25666118},
{"r1_revolve_tube", 1, 1, 4u, 6u, 4u, {2,0,0,0,0,0,2}, 6, 12, {0,4,2,0}, 56, 1, 4712.39637756, 2356.05139949, 1.05312661013e-05, -1.05312661055e-05, 10, 775583.959609, 775583.959609, 294528.885202, 384, 4712.38898038},
{"r2_revolve_hemisphere", 1, 1, 2u, 2u, 2u, {1,0,0,0,0,0,1}, 2, 4, {0,1,1,0}, 15, 1, 2094.30169788, 942.458681426, -9.16813544372e-05, 3.74996798446, 0.000200457035119, 83771.198378, 83773.5680927, 83773.9598357, 1662, 2094.39510239},
{"w1_sweep_pipe", 1, 1, 5u, 7u, 4u, {2,0,1,0,0,1,1}, 5, 14, {0,0,7,0}, 406, 1, 2221.48503777, 1537.49291137, 31.9376867077, 10.3570903295, 3.00014520901, 632654.167087, 2774944.00817, 3357610.50369, 1212, 2221.2866606},
{"s1_shell_cube", 1, 1, 11u, 24u, 16u, {11,0,0,0,0,0,0}, 12, 48, {12,0,12,0}, 224, 1, 8072, 8312, 15, 15, 12.6551040634, 4792725.33333, 4792725.33333, 5549845.33333, 28, 8072},
{"f1_box_from_faces", 1, 1, 6u, 12u, 8u, {6,0,0,0,0,0,0}, 6, 24, {12,0,0,0}, 30, 1, 1000, 600, 5, 5, 5, 66666.6666667, 66666.6666667, 66666.6666667, 12, 1000},
{"q_copy", 1, 1, 6u, 12u, 8u, {6,0,0,0,0,0,0}, 6, 24, {12,0,0,0}, 35, 1, 1000, 700, 10, 5, 2.5, 41666.6666667, 141666.666667, 166666.666667, 12, 1000},
{"q_translate", 1, 1, 6u, 12u, 8u, {6,0,0,0,0,0,0}, 6, 24, {12,0,0,0}, 35, 1, 1000, 700, 15, 2, 4.5, 34666.6666667, 280666.666667, 270666.666667, 12, 1000},
{"q_rotate", 1, 1, 6u, 12u, 8u, {6,0,0,0,0,0,0}, 6, 24, {12,0,0,0}, 35, 1, 1000, 700, -5, 10, 2.5, 141666.666667, 41666.6666667, 166666.666667, 12, 1000},
{"q_mirror", 1, 1, 6u, 12u, 8u, {0,0,0,0,0,6,0}, 6, 24, {0,0,12,0}, 72, 1, 1000, 700, -10, 5, 2.5, 41666.6666667, 141666.666667, 166666.666667, 12, 1000},
/*GOLDEN_END*/
};

/***************************************************************************
 ** MARK: STATIC FUNCTION DEFS
 ***************************************************************************/

static int surface_class(long type)
{
    if (type == SmPlane_TYPE)
    {
        return ST_PLANE;
    }
    if (type == SmCylinder_TYPE)
    {
        return ST_CYL;
    }
    if (type == SmCone_TYPE)
    {
        return ST_CONE;
    }
    if (type == SmSphere_TYPE)
    {
        return ST_SPH;
    }
    if (type == SmTorus_TYPE)
    {
        return ST_TORUS;
    }
    if (type == SmBSplineSurface_TYPE)
    {
        return ST_NURBS;
    }
    return ST_OTHER;
}

/* Read surface/curve parameters the way a STEP writer would. */
static double read_params(SmFace *f)
{
    SmSurface *s = f->GetSurface();
    long t = (long)s->GetType();
    if (t == SmPlane_TYPE)
    {
        SmPlane *p = (SmPlane *)s;
        SmVector3d n = p->GetPosition().GetZAxis();
        SmPoint3d o = p->GetPosition().GetOrigin();
        return n.x * o.x + n.y * o.y + n.z * o.z;
    }
    if (t == SmCylinder_TYPE)
    {
        return ((SmCylinder *)s)->GetRadius();
    }
    if (t == SmCone_TYPE)
    {
        SmCone *c = (SmCone *)s;
        return c->GetBotRadius() + c->GetTopRadius() + c->GetHeight();
    }
    if (t == SmSphere_TYPE)
    {
        return ((SmSphere *)s)->GetRadius();
    }
    if (t == SmTorus_TYPE)
    {
        SmTorus *to = (SmTorus *)s;
        return to->GetMajorRadius() + to->GetMinorRadius();
    }
    if (t == SmBSplineSurface_TYPE)
    {
        SmBSplineSurface *b = (SmBSplineSurface *)s;
        return b->GetDegree(SM_SP_U) + b->GetDegree(SM_SP_V) + b->GetNumberControlPoints(SM_SP_U) + b->GetNumberControlPoints(SM_SP_V);
    }
    return 0.0;
}

static double read_curve_params(SmEdge *e, int *cur)
{
    SmCurve *c = e->GetCurve();
    if (!c)
    {
        cur[3]++;
        return 0.0;
    }
    long t = (long)c->GetType();
    if (t == SmLine_TYPE)
    {
        cur[0]++;
        return 0.0;
    }
    if (t == SmCircle_TYPE)
    {
        cur[1]++;
        return ((SmCircle *)c)->GetRadius();
    }
    if (t == SmBSplineCurve_TYPE)
    {
        cur[2]++;
        SmBSplineCurve *b = (SmBSplineCurve *)c;
        return b->GetDegree() + b->GetNumberControlPoints();
    }
    cur[3]++;
    return 0.0;
}

/* Take ownership of nothing; b stays with the caller (leaked at exit on purpose). */
static void record(const char *name, SmBrep *b, double analytic)
{
    rec_t r = rec_t();
    r.name = name;
    r.analytic = analytic;
    if (!b)
    {
        printf("FAIL %s: no result\n", name);
        g_fail++;
        return;
    }
    double t0 = now_s();
    r.valid0 = b->AssertValid(NULL, SM_LEVEL_0) != 0;
    r.valid2 = b->AssertValid(NULL, SM_LEVEL_2) != 0;
    r.faces = b->GetNumFaces();
    r.edges = b->GetNumEdges();
    r.verts = b->GetNumVertices();

    SmTArray<SmFace *> F;
    b->GetFaces(F);
    for (ULONG i = 0; i < F.GetSize(); i++)
    {
        r.surf[surface_class((long)F[i]->GetSurface()->GetType())]++;
        r.psum += read_params(F[i]);
        SmTArray<ULONG> counts;
        SmTArray<SmEdge *> es;
        SmTArray<SmOrientType> os;
        if (SmApiFaceGetBoundaryLoops(F[i], counts, es, os) == SM_SUCCESS)
        {
            r.loops += (int)counts.GetSize();
            r.occurrences += (int)es.GetSize();
        }
    }
    SmTArray<SmEdge *> E;
    b->GetEdges(E);
    for (ULONG i = 0; i < E.GetSize(); i++)
    {
        r.psum += read_curve_params(E[i], r.cur);
    }

    g_t[0] += now_s() - t0;
    t0 = now_s();
    SmPoint3d c, org(0, 0, 0);
    SmVector3d mi, pi;
    double mass = 0.0;
    r.mp_ok = SmApiBrepComputeMassProperties(b, MP_ACCURACY, 1.0, org, r.area, r.vol, mass, c, mi, pi) == SM_SUCCESS;
    r.cx = c.x;
    r.cy = c.y;
    r.cz = c.z;
    r.ixx = mi.x;
    r.iyy = mi.y;
    r.izz = mi.z;

    g_t[1] += now_s() - t0;
    t0 = now_s();
    SmPolyBrep *pb = NULL;
    SmTessellationParams tp;
    tp.dChordHeightTol = CHORD_TOL;
    if (SmApiTessellate(b, pb, tp) == SM_SUCCESS && pb)
    {
        SmTArray<SmPolyFace *> pf;
        pb->GetPolyFaces(pf);
        for (ULONG i = 0; i < pf.GetSize(); i++)
        {
            SmTArray<SmPolyVertex *> pv;
            pf[i]->GetPolyVertices(pv);
            if (pv.GetSize() >= 3)
            {
                r.tris += (long)pv.GetSize() - 2;
            }
        }
    }
    delete pb;
    g_t[2] += now_s() - t0;
    g_recs.push_back(r);
}

/* Returns the result or NULL (and counts a failure) when status is not SM_SUCCESS. */
static SmBrep *chk(const char *what, SmApiStatus s, SmBrep *b)
{
    if (s != SM_SUCCESS || !b)
    {
        printf("FAIL %s: status %ld\n", what, (long)s);
        g_fail++;
        return NULL;
    }
    return b;
}

#define MK(what, call) ([&]() -> SmBrep * { SmBrep *b_ = NULL; SmApiStatus s_ = (call); return chk(what, s_, b_); }())

static SmBrep *box(double x, double y, double z, double l, double w, double h)
{
    return MK("box", SmApiCreateBox(SmVector3d(x, y, z), l, w, h, b_));
}

static SmBrep *cyl(double x, double y, double z, double r, double h)
{
    return MK("cyl", SmApiCreateCylinder(SmVector3d(x, y, z), r, h, b_));
}

static SmCurve *seg(double x0, double y0, double z0, double x1, double y1, double z1)
{
    SmLine *l = NULL;
    SmApiCreateLineSegment(SmPoint3d(x0, y0, z0), SmPoint3d(x1, y1, z1), l);
    return (SmCurve *)l;
}

static SmCurve *arc(double cx, double cy, double r, double a0, double a1)
{
    SmBSplineCurve *c = NULL;
    SmApiCreateArc(SmPoint3d(cx, cy, 0), r, a0, a1, c);
    return (SmCurve *)c;
}

static SmBrep *boolean_op(const char *what, int op, SmBrep *a, SmBrep *b)
{
    SmBrep *r = NULL;
    SmApiStatus s = op == 0 ? SmApiBooleanUnion(a, b, r) : op == 1 ? SmApiBooleanDifference(a, b, r) : SmApiBooleanIntersection(a, b, r);
    return chk(what, s, r);
}

static void case_primitives(void)
{
    record("p_box", box(0, 0, 0, 20, 10, 5), 1000.0);
    record("p_cylinder", cyl(0, 0, 0, 5, 12), PI * 25 * 12);
    record("p_cone", MK("cone", SmApiCreateCone(SmVector3d(0, 0, 0), 6, 2, 10, b_)), PI * 10 / 3 * (36 + 12 + 4));
    record("p_sphere", MK("sphere", SmApiCreateSphere(SmVector3d(1, 2, 3), 7, b_)), 4.0 / 3 * PI * 343);
    record("p_torus", MK("torus", SmApiCreateTorus(SmVector3d(0, 0, 0), 10, 3, b_)), 2 * PI * PI * 10 * 9);
}

static void case_plate(void)
{
    double vplate = 30000 - 4 * PI * 2.5 * 2.5 * 5;
    SmBrep *cur = box(0, 0, 0, 100, 60, 5);
    record("a0_plate", cur, 30000);
    double cx[4] = {8, 92, 8, 92}, cy[4] = {8, 8, 52, 52};
    for (int i = 0; i < 4 && cur; i++)
    {
        cur = boolean_op("hole", 1, cur, cyl(cx[i], cy[i], -1, 2.5, 7));
    }
    record("a1_plate_holes", cur, vplate);
    if (!cur)
    {
        return;
    }
    SmBrep *r = boolean_op("boss", 0, cur, cyl(50, 30, 5, 10, 10));
    double vboss = vplate + PI * 100 * 10;
    record("a2_plate_boss", r, vboss);
    if (!r)
    {
        return;
    }

    /* section at mid plate height: outline + 4 holes -> 5 closed loops (drawings/DXF) */
    {
        SmTArray<SmCurve *> sec;
        SmApiStatus s = SmApiIntersectBrepWithPlane(r, SmVector3d(0, 0, 2.5), SmVector3d(0, 0, 1), sec);
        double len = 0.0;
        int nb = 0;
        for (ULONG i = 0; i < sec.GetSize(); i++)
        {
            double l = 0;
            SmExtent1d ex = sec[i]->GetNaturalInterval();
            sec[i]->Length(ex, 1e-6, l);
            len += l;
            nb++;
        }
        double expect = 2 * (100 + 60) + 4 * 2 * PI * 2.5;
        printf("section: st=%ld curves=%d total_len=%.6f expect=%.6f\n", (long)s, nb, len, expect);
        if (s != SM_SUCCESS || fabs(len - expect) > 1e-3 * expect || nb < 5)
        {
            g_fail++;
        }
    }

    /* chamfer every edge of a box (whole-brep chamfer entry point) */
    {
        SmBrep *bx = box(0, 0, 0, 20, 20, 20);
        if (bx)
        {
            SmApiStatus cs = SmApiChamferFillet(bx, 2.0);
            record("a5_box_chamfer_all", chk("chamfer all", cs, bx), -1);
        }
    }

    /* fillet the 4 vertical corner edges r=3, then chamfer a second copy */
    for (int mode = 0; mode < 2; mode++)
    {
        SmBrep *w = NULL;
        SmApiBrepCopy(r, w);
        SmTArray<SmEdge *> E, sel;
        w->GetEdges(E);
        for (ULONG i = 0; i < E.GetSize(); i++)
        {
            SmVertex *a = E[i]->GetStartVertex(), *e = E[i]->GetEndVertex();
            if (!a || !e)
            {
                continue;
            }
            SmPoint3d p = a->GetPoint(), q = e->GetPoint();
            bool vert = fabs(p.x - q.x) < 1e-6 && fabs(p.y - q.y) < 1e-6 && fabs(fabs(p.z - q.z) - 5) < 1e-6;
            bool corner = (fabs(p.x) < 1e-6 || fabs(p.x - 100) < 1e-6) && (fabs(p.y) < 1e-6 || fabs(p.y - 60) < 1e-6);
            if (vert && corner)
            {
                sel.Add(E[i]);
            }
        }
        SmApiStatus s = SmApiFilletEdges(w, sel, 3.0, mode == 0 ? 1 : 0, 1, 1.0);
        double v = vboss - 4 * (mode == 0 ? (1 - PI / 4) * 9 : 4.5) * 5;
        record(mode == 0 ? "a3_fillet_r3" : "a4_chamfer_3", chk(mode == 0 ? "fillet" : "chamfer", s, w), v);
    }
}

static void case_booleans(void)
{
    record("b1_coplanar_face_union", boolean_op("b1", 0, box(0, 0, 0, 10, 10, 10), box(10, 0, 0, 10, 10, 10)), 2000);
    record("b2_coincident_top_union", boolean_op("b2", 0, box(0, 0, 0, 20, 20, 10), box(10, 10, 0, 20, 20, 10)), 7000);
    record("b3_axis_on_face_subtract", boolean_op("b3", 1, box(0, 0, 0, 20, 20, 20), cyl(0, 10, -1, 5, 22)), 8000 - PI * 25 / 2 * 20);
    for (int k = 0; k < 2; k++)
    {
        double ang = k == 0 ? 90.0 : 37.0;
        SmBrep *a = cyl(0, 0, -20, 5, 40), *b = cyl(0, 0, -20, 5, 40);
        SmApiRotate(b, SmVector3d(0, 0, 0), SmVector3d(0, 1, 0), ang);
        double inter = 16.0 * 125.0 / (3.0 * sin(ang * PI / 180));
        record(k == 0 ? "b4_cyl_cyl_90" : "b4_cyl_cyl_37", boolean_op("b4", 0, a, b), 2 * PI * 25 * 40 - inter);
    }
    /* intersect: sphere with box (non-trivial analytic/planar mix) */
    {
        SmBrep *s = NULL;
        SmApiCreateSphere(SmVector3d(0, 0, 0), 10, s);
        SmBrep *r = boolean_op("b5", 2, s, box(-6, -6, -6, 12, 12, 12));
        record("b5_sphere_box_intersect", r, -1);
        SmBrep *s2 = NULL;
        SmApiCreateSphere(SmVector3d(0, 0, 0), 10, s2);
        record("b6_sphere_box_subtract", boolean_op("b6", 1, s2, box(0, -20, -20, 40, 40, 40)), 2.0 / 3 * PI * 1000);
    }
}

static void case_sweeps(void)
{
    /* extrude: rounded rectangle (4 lines + 4 arcs) with a circular hole, z = 10 */
    {
        const double L = 40, W = 24, R = 4;
        SmTArray<SmCurve *> cs;
        cs.Add(seg(R, 0, 0, L - R, 0, 0));
        cs.Add(arc(L - R, R, R, -90, 0));
        cs.Add(seg(L, R, 0, L, W - R, 0));
        cs.Add(arc(L - R, W - R, R, 0, 90));
        cs.Add(seg(L - R, W, 0, R, W, 0));
        cs.Add(arc(R, W - R, R, 90, 180));
        cs.Add(seg(0, W - R, 0, 0, R, 0));
        cs.Add(arc(R, R, R, 180, 270));
        SmBSplineCurve *hole = NULL;
        SmApiCreateCircle(SmPoint3d(20, 12, 0), 5, hole);
        cs.Add((SmCurve *)hole);
        SmBrep *r = NULL;
        SmApiStatus s = SmApiCreateLinearSweep(cs, SmVector3d(0, 0, 1), 10.0, 1, r);
        record("e1_extrude_profile_hole", chk("extrude", s, r), (L * W - (4 - PI) * R * R - PI * 25) * 10);
    }
    /* revolve: tube rectangle (lines) and quarter disc about Y (lines + arc) */
    {
        SmTArray<SmCurve *> cs;
        cs.Add(seg(5, 0, 0, 10, 0, 0));
        cs.Add(seg(10, 0, 0, 10, 0, 20));
        cs.Add(seg(10, 0, 20, 5, 0, 20));
        cs.Add(seg(5, 0, 20, 5, 0, 0));
        SmBrep *r = NULL;
        SmApiStatus s = SmApiCreateRotationalSweep(cs, SmPoint3d(0, 0, 0), SmVector3d(0, 0, 1), 360.0, 1, r);
        record("r1_revolve_tube", chk("revolve tube", s, r), PI * 75 * 20);
    }
    {
        SmTArray<SmCurve *> cs;
        cs.Add(seg(0, 0, 0, 10, 0, 0));
        cs.Add(arc(0, 0, 10, 0, 90));
        cs.Add(seg(0, 10, 0, 0, 0, 0));
        SmBrep *r = NULL;
        SmApiStatus s = SmApiCreateRotationalSweep(cs, SmPoint3d(0, 0, 0), SmVector3d(0, 1, 0), 360.0, 1, r);
        record("r2_revolve_hemisphere", chk("revolve hemi", s, r), 2.0 / 3 * PI * 1000);
    }
    /* sweep: circle r=3 (in YZ plane) along a planar path line-arc-line */
    {
        SmTArray<SmCurve *> prof, path;
        SmBSplineCurve *c = NULL;
        SmApiCreateCircle(SmPoint3d(0, 0, 0), 3, c);
        SmApiRotate((SmObject *)c, SmVector3d(0, 0, 0), SmVector3d(0, 1, 0), 90.0);
        prof.Add((SmCurve *)c);
        path.Add(seg(0, 0, 0, 30, 0, 0));
        path.Add(arc(30, 15, 15, -90, 0));
        path.Add(seg(45, 15, 0, 45, 40, 0));
        SmBrep *r = NULL;
        SmApiStatus s = SmApiCreateSweepAlongPlanarPath(prof, path, 0, 3, r);
        double len = 30 + PI * 15 / 2 + 25;
        record("w1_sweep_pipe", chk("sweep", s, r), PI * 9 * len);
    }
}

static void case_shell(void)
{
    /* hollow a 30 mm cube open at the top: remove the z=30 face, 2 mm inward walls */
    SmBrep *b = box(0, 0, 0, 30, 30, 30);
    if (!b)
    {
        return;
    }
    SmTArray<SmFace *> F;
    b->GetFaces(F);
    SmTArray<const SmFace *> sel;
    for (ULONG i = 0; i < F.GetSize(); i++)
    {
        SmPlane *p = (SmPlane *)F[i]->GetSurface();
        SmVector3d n = p->GetPosition().GetZAxis();
        SmPoint3d o = p->GetPosition().GetOrigin();
        /* keep every face except the one on z = 30 (the open top) */
        bool top = fabs(o.z - 30.0) < 1e-6 && fabs(fabs(n.z) - 1.0) < 1e-9;
        if (top)
        {
            sel.Add(F[i]);
        }
    }
    SmBrep *r = NULL;
    /* Semantics found by experiment: sel lists the faces to REMOVE (open); negative distance
       shells inward; extended offset TRUE keeps sharp corners (FALSE rounds the convex edges). */
    SmApiStatus s = SmApiShellBrepFull(b, -2.0, 1, 0, 0, sel, r);
    record("s1_shell_cube", chk("shell", s, r), 27000 - 26 * 26 * 28);
}

static void case_step_import(void)
{
    /* Build a solid from faces given surface + trim curves: take a box apart, then rebuild. */
    SmBrep *donor = box(0, 0, 0, 10, 10, 10);
    if (!donor)
    {
        return;
    }
    const SmContext *ctx = SmApiGetOrCreateContext();
    SmTArray<SmFace *> F;
    donor->GetFaces(F);
    SmTArray<SmBrep *> parts;
    for (ULONG i = 0; i < F.GetSize(); i++)
    {
        SmSurface *surf = NULL;
        F[i]->GetSurface()->Copy(*ctx, surf);
        SmTArray<ULONG> counts;
        SmTArray<SmEdge *> es;
        SmTArray<SmOrientType> os;
        SmApiFaceGetBoundaryLoops(F[i], counts, es, os);
        SmTArray<SmCurve *> curves;
        for (ULONG k = 0; k < es.GetSize(); k++)
        {
            SmPoint3d a = es[k]->GetStartVertex()->GetPoint(), e = es[k]->GetEndVertex()->GetPoint();
            if (os[k] == SM_OT_OPPOSITE)
            {
                SmPoint3d t = a;
                a = e;
                e = t;
            }
            curves.Add(seg(a.x, a.y, a.z, e.x, e.y, e.z));
        }
        SmBrep *fb = NULL;
        SmApiStatus s = SmApiTrimSurfaceWith3dCurves(surf, counts, curves, fb);
        if (s != SM_SUCCESS || !fb)
        {
            printf("FAIL step face %lu: st=%ld\n", (unsigned long)i, (long)s);
            g_fail++;
            return;
        }
        parts.Add(fb);
    }
    SmBrep *merged = NULL;
    SmApiStatus s = SmApiMergeBreps(parts, SM_BO_MERGE, merged);
    if (!chk("merge faces", s, merged))
    {
        return;
    }
    SmBoolean solid = 0;
    ULONG nst = 0;
    double gv = 0, ge = 0;
    s = SmApiStitchIntoSolid(merged, solid, nst, gv, ge);
    printf("stitch: st=%ld solid=%d edges=%lu\n", (long)s, (int)solid, (unsigned long)nst);
    if (s != SM_SUCCESS || !solid)
    {
        g_fail++;
        return;
    }
    record("f1_box_from_faces", merged, 1000);
}


/* Scalar checks for the query / transform / tessellation-variant entry points: value against an analytic or recorded expectation. */
static int g_nscal = 0;

static void scal(const char *name, double got, double expect, double tol)
{
    g_nscal++;
    if (!(fabs(got - expect) <= tol))
    {
        printf("MISMATCH %s: got %.12g expected %.12g\n", name, got, expect);
        g_fail++;
    }
}

static long tess_tris(SmBrep *b, const SmTessellationParams &tp)
{
    SmPolyBrep *pb = NULL;
    long n = -1;
    if (SmApiTessellate(b, pb, tp) == SM_SUCCESS && pb)
    {
        n = 0;
        SmTArray<SmPolyFace *> pf;
        pb->GetPolyFaces(pf);
        for (ULONG i = 0; i < pf.GetSize(); i++)
        {
            SmTArray<SmPolyVertex *> pv;
            pf[i]->GetPolyVertices(pv);
            n += pv.GetSize() >= 3 ? (long)pv.GetSize() - 2 : 0;
        }
    }
    delete pb;
    return n;
}

static void case_queries(void)
{
    const double T = 1e-6;
    SmBrep *b = box(0, 0, 0, 20, 10, 5);
    if (!b)
    {
        return;
    }
    /* copy / delete: the copy must outlive the original */
    SmBrep *c = NULL;
    if (SmApiBrepCopy(b, c) != SM_SUCCESS || !c)
    {
        printf("FAIL brep copy\n");
        g_fail++;
        return;
    }
    record("q_copy", c, 1000.0);

    /* bounding boxes: loose and tight */
    SmPoint3d lo, hi;
    SmApiBrepBoundingBox(b, FALSE, lo, hi);
    scal("bbox_loose_min", lo.x + lo.y + lo.z, 0, 0.05);
    scal("bbox_loose_max", hi.x + hi.y + hi.z, 35, 0.05);
    SmApiBrepBoundingBox(b, TRUE, lo, hi);
    scal("bbox_tight_max", hi.x + 10 * hi.y + 100 * hi.z, 20 + 100 + 500, T);

    /* rigid transforms: translate, rotate, mirror */
    SmBrep *t = NULL;
    SmApiBrepCopy(b, t);
    SmApiTranslate((SmObject *)t, SmVector3d(5, -3, 2));
    SmApiBrepBoundingBox(t, FALSE, lo, hi);
    scal("translate_min", lo.x + 10 * lo.y + 100 * lo.z, 5 - 30 + 200, 0.05);
    scal("translate_max", hi.x + 10 * hi.y + 100 * hi.z, 25 + 70 + 700, 0.05);
    record("q_translate", t, 1000.0);
    SmBrep *r = NULL;
    SmApiBrepCopy(b, r);
    SmApiRotate((SmObject *)r, SmVector3d(0, 0, 0), SmVector3d(0, 0, 1), 90.0);
    SmApiBrepBoundingBox(r, FALSE, lo, hi);
    scal("rotate_min", lo.x + 10 * lo.y + 100 * lo.z, -10, 0.05);
    scal("rotate_max", hi.x + 10 * hi.y + 100 * hi.z, 0 + 200 + 500, 0.05);
    record("q_rotate", r, 1000.0);
    SmBrep *m = NULL;
    SmApiBrepCopy(b, m);
    SmApiStatus ms = SmApiScale((SmObject *)m, SmVector3d(-1, 1, 1));
    SmApiBrepBoundingBox(m, FALSE, lo, hi);
    scal("mirror_status", (double)ms, (double)SM_SUCCESS, 0);
    scal("mirror_min", lo.x + 10 * lo.y + 100 * lo.z, -20, 0.05);
    scal("mirror_max", hi.x + 10 * hi.y + 100 * hi.z, 0 + 100 + 500, 0.05);
    record("q_mirror", m, 1000.0);

    /* point-in-solid classification */
    {
        SmPointClassification pc(1e-6, SmApiGetOrCreateContext());
        const SmPoint3d in(10, 5, 2.5), out(30, 5, 2), on(20, 5, 2.5);
        b->Point3DClassify(in, 1e-6, TRUE, pc);
        scal("classify_inside", pc.GetPointClass() == SM_PC_REGION && !((SmRegion *)pc.GetObject())->IsVoid(), 1, 0);
        SmPointClassification po(1e-6, SmApiGetOrCreateContext());
        b->Point3DClassify(out, 1e-6, TRUE, po);
        scal("classify_outside", po.GetPointClass() == SM_PC_REGION && ((SmRegion *)po.GetObject())->IsVoid(), 1, 0);
        SmPointClassification pf(1e-6, SmApiGetOrCreateContext());
        b->Point3DClassify(on, 1e-6, TRUE, pf);
        scal("classify_on_face", pf.GetPointClass() == SM_PC_FACE, 1, 0);
    }

    /* brep vs brep: relationship and minimum distance */
    {
        SmBrep *far_box = box(30, 0, 0, 5, 5, 5);
        SmBrep *inner = box(5, 2, 1, 4, 4, 2);
        SmBrep *cross = box(15, 2, 1, 10, 4, 2);
        int rel = -1;
        double d = -1;
        SmApiBrepRelationship(b, far_box, rel, d);
        scal("relationship_separate", rel, 0, 0);
        scal("relationship_gap", d, 10, 1e-4);
        SmApiBrepDistance(b, far_box, d);
        scal("brep_distance", d, 10, 1e-4);
        SmApiBrepRelationship(b, inner, rel, d);
        scal("relationship_contains", rel, 3, 0);
        SmApiBrepRelationship(b, cross, rel, d);
        scal("relationship_overlap", rel, 2, 0);
        delete far_box;
        delete inner;
        delete cross;
    }

    /* closest points: brep, face, edge */
    {
        SmPoint3d cp;
        double d = -1;
        SmApiGetClosestPoint(b, SmPoint3d(25, 5, 2), cp, d);
        scal("closest_dist", d, 5, 1e-4);
        scal("closest_x", cp.x, 20, 1e-4);
        SmApiBrepClosestPoint(b, SmPoint3d(-3, 5, 2), cp, d);
        scal("brep_closest_dist", d, 3, 1e-4);
        SmTArray<SmPoint3d> pts;
        SmTArray<double> ds;
        SmApiBrepClosestPointAll(b, SmPoint3d(-3, 5, 2), pts, ds);
        scal("closest_all_n", (double)pts.GetSize(), 1, 0);
        SmTArray<SmFace *> F;
        b->GetFaces(F);
        double best = 1e30;
        for (ULONG i = 0; i < F.GetSize(); i++)
        {
            SmApiFaceClosestPoint(F[i], SmPoint3d(-3, 5, 2), cp, d);
            best = fmin(best, d);
        }
        scal("face_closest", best, 3, 1e-4);
        SmTArray<SmEdge *> E;
        b->GetEdges(E);
        best = 1e30;
        for (ULONG i = 0; i < E.GetSize(); i++)
        {
            double par = 0;
            SmApiEdgeClosestPoint(E[i], SmPoint3d(-3, -4, 0), cp, par, d);
            best = fmin(best, d);
        }
        scal("edge_closest", best, 5, 1e-4);
    }

    /* edge length / face area queries */
    {
        SmTArray<SmEdge *> E;
        b->GetEdges(E);
        double sum = 0;
        for (ULONG i = 0; i < E.GetSize(); i++)
        {
            double len = 0, p0 = 0, p1 = 0;
            SmApiEdgeComputeLength(E[i], 1e-6, len);
            sum += len;
            SmApiEdgeParameterRange(E[i], p0, p1);
            SmVector3d tg;
            SmApiEdgeTangent(E[i], 0.5 * (p0 + p1), tg);
            SmPoint3d bl, bh, vp;
            SmApiEdgeBoundingBox(E[i], FALSE, bl, bh);
            SmApiVertexGetPoint(E[i]->GetStartVertex(), vp);
            int cl = 0;
            SmApiEdgeClassifyParameter(E[i], 0.5 * (p0 + p1), cl);
            sum += cl == SM_PC_EDGE ? 0 : 1000;
        }
        scal("edge_length_sum", sum, 140, 1e-4);
        SmTArray<SmFace *> F;
        b->GetFaces(F);
        double asum = 0, amax = 0;
        for (ULONG i = 0; i < F.GetSize(); i++)
        {
            double a = 0, a2 = 0;
            SmPoint3d cen, ip, bl, bh;
            SmApiFaceComputeArea(F[i], 1e-6, a);
            SmApiFaceComputeCentroid(F[i], 1e-6, a2, cen);
            SmApiFaceInternalPoint(F[i], ip);
            SmApiFaceBoundingBox(F[i], FALSE, bl, bh);
            asum += a;
            amax = fmax(amax, a);
            int cl = 0;
            SmApiFaceClassifyUV(F[i], SmPoint2d(0, 0), cl);
        }
        scal("face_area_sum", asum, 700, 1e-4);
        scal("face_area_max", amax, 200, 1e-4);
        double v = 0, ar = 0;
        SmApiBrepComputeVolume(b, 1e-6, v);
        SmApiBrepComputeArea(b, 1e-6, ar);
        scal("brep_volume", v, 1000, 1e-3);
        scal("brep_area", ar, 700, 1e-3);
        SmBoolean man = FALSE;
        SmApiBrepIsManifoldSolid(b, man);
        scal("manifold_solid", man, 1, 0);
    }

    /* tessellation parameter variants (counts are golden values, same native and wasm) */
    {
        SmBrep *cy = cyl(0, 0, 0, 5, 12);
        SmBrep *sp = MK("sphere", SmApiCreateSphere(SmVector3d(0, 0, 0), 7, b_));
        SmTessellationParams p0;
        scal("tess_default_cyl", (double)tess_tris(cy, p0), 60, 0);
        SmTessellationParams pa;
        pa.dCurveAngleTolDeg = 5.0;
        pa.dSurfaceAngleTolDeg = 5.0;
        scal("tess_angle5_cyl", (double)tess_tris(cy, pa), 508, 0);
        SmTessellationParams pe;
        pe.dMaxEdgeLength = 2.0;
        scal("tess_maxedge_box", (double)tess_tris(b, pe), 468, 0);
        SmTessellationParams pr;
        pr.dMaxAspectRatio = 3.0;
        scal("tess_aspect_sph", (double)tess_tris(sp, pr), 224, 0);
        SmTArray<SmPoint3d> bp;
        SmTArray<ULONG> bc;
        SmTArray<SmEdge *> be;
        SmApiTessellateBoundaries(cy, 10.0, bp, bc, be);
        scal("tess_boundaries_cyl", (double)bp.GetSize(), 132, 0);
        delete cy;
        delete sp;
    }
    delete b; /* explicit delete of a brep after its copies were made */
}

/* Tessellation-only sanity: area of the tessellation vs kernel area is in the golden numbers. */

/***************************************************************************
 ** MARK: PUBLIC FUNCTIONS
 ***************************************************************************/

static bool close_to(double a, double b)
{
    return fabs(a - b) <= REL_TOL * (fabs(b) + 1.0);
}

static void print_row(const rec_t &r)
{
    printf("{\"%s\", %d, %d, %luu, %luu, %luu, {%d,%d,%d,%d,%d,%d,%d}, %d, %d, {%d,%d,%d,%d}, %.9g, %d, %.12g, %.12g, %.12g, %.12g, %.12g, %.12g, %.12g, %.12g, %ld, %.12g},\n",
           r.name.c_str(), r.valid0, r.valid2, r.faces, r.edges, r.verts,
           r.surf[0], r.surf[1], r.surf[2], r.surf[3], r.surf[4], r.surf[5], r.surf[6],
           r.loops, r.occurrences, r.cur[0], r.cur[1], r.cur[2], r.cur[3], r.psum, r.mp_ok,
           r.vol, r.area, r.cx, r.cy, r.cz, r.ixx, r.iyy, r.izz, r.tris, r.analytic);
}

static int compare(const rec_t &r, const rec_t &g)
{
    int bad = 0;
#define CHK(c, what) do { if (!(c)) { printf("MISMATCH %s: %s\n", r.name.c_str(), what); bad++; } } while (0)
    CHK(r.valid0 == g.valid0 && r.valid2 == g.valid2, "validity");
    CHK(r.faces == g.faces && r.edges == g.edges && r.verts == g.verts, "F/E/V");
    CHK(!memcmp(r.surf, g.surf, sizeof(r.surf)), "surface histogram");
    CHK(r.loops == g.loops && r.occurrences == g.occurrences, "loops/occurrences");
    CHK(!memcmp(r.cur, g.cur, sizeof(r.cur)), "curve histogram");
    CHK(close_to(r.psum, g.psum), "surface/curve params");
    CHK(r.mp_ok == g.mp_ok, "mass props status");
    double len = cbrt(fabs(g.vol)) + 1e-9;
    double imax = fmax(fabs(g.ixx), fmax(fabs(g.iyy), fabs(g.izz)));
    CHK(fabs(r.vol - g.vol) <= MP_TOL * fabs(g.vol) && fabs(r.area - g.area) <= MP_TOL * fabs(g.area), "volume/area");
    CHK(fabs(r.cx - g.cx) <= MP_TOL * len && fabs(r.cy - g.cy) <= MP_TOL * len && fabs(r.cz - g.cz) <= MP_TOL * len, "centroid");
    CHK(fabs(r.ixx - g.ixx) <= MP_TOL * imax && fabs(r.iyy - g.iyy) <= MP_TOL * imax && fabs(r.izz - g.izz) <= MP_TOL * imax, "inertia");
    CHK(r.tris == g.tris, "triangle count");
    if (g.analytic >= 0)
    {
        CHK(fabs(r.vol - g.analytic) <= ANALYTIC_TOL * g.analytic, "volume vs analytic");
    }
#undef CHK
    return bad;
}

int main(int argc, char **argv)
{
    double tstart = now_s();
    bool print = argc > 1 && !strcmp(argv[1], "--print");
    SmApiCreateContext();
    case_primitives();
    case_plate();
    case_booleans();
    case_sweeps();
    case_shell();
    case_step_import();
    case_queries();

    if (print)
    {
        fprintf(stderr, "timing: total %.2fs validity %.2f massprops %.2f tess %.2f\n", now_s() - tstart, g_t[0], g_t[1], g_t[2]);
        for (size_t i = 0; i < g_recs.size(); i++)
        {
            print_row(g_recs[i]);
        }
        return 0;
    }

    size_t ng = sizeof(g_golden) / sizeof(g_golden[0]);
    for (size_t i = 0; i < g_recs.size(); i++)
    {
        const rec_t *g = NULL;
        for (size_t j = 0; j < ng; j++)
        {
            if (g_recs[i].name == g_golden[j].name)
            {
                g = &g_golden[j];
            }
        }
        if (!g)
        {
            printf("MISMATCH %s: no golden row\n", g_recs[i].name.c_str());
            g_fail++;
            continue;
        }
        g_fail += compare(g_recs[i], *g);
    }
    if (g_recs.size() != ng)
    {
        printf("MISMATCH: %zu results vs %zu golden rows\n", g_recs.size(), ng);
        g_fail++;
    }
    g_t[3] = now_s() - tstart;
    printf("%s: %zu cases + %d scalar checks, %d problems (%.2fs: validity %.2f, mass props %.2f, tessellation %.2f)\n", g_fail ? "FAIL" : "PASS", g_recs.size(), g_nscal, g_fail, g_t[3], g_t[0], g_t[1], g_t[2]);
    return g_fail ? 1 : 0;
}
