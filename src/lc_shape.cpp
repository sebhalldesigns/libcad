/*******************************************************************************
 * File:        lc_shape.cpp
 * Module:      libcad
 * Author:      SH
 * Created:     2026-12-13
 * License:     MIT
 * Description: C API (libcad.h) over the SM_API kernel: static handle table of
 *              SmBrep pointers, primitives, booleans, profile sweeps,
 *              tessellation and volume. Kernel exceptions never cross the C
 *              boundary.
 ******************************************************************************/

/***************************************************************************
 ** MARK: INCLUDES
 ***************************************************************************/

#include <libcad.h>

#include <SmApiBrep.h>
#include <SmApiCurves.h>
#include <SmApiGeneral.h>
#include <SmApiPrimitives.h>
#include <SmApiQueries.h>
#include <SmBrep.h>
#include <SmPoly.h>

#include <cmath>
#include <cstdlib>

/***************************************************************************
 ** MARK: CONSTANTS & MACROS
 ***************************************************************************/

#define LC_PI 3.14159265358979323846
#define LC_VOLUME_ACCURACY 1e-9 /* tight: analytic faces integrate cheaply and checks want ~1e-6 */

/***************************************************************************
 ** MARK: TYPEDEFS
 ***************************************************************************/

/***************************************************************************
 ** MARK: STATIC VARIABLES
 ***************************************************************************/

static SmBrep *s_shapes[LC_MAX_SHAPES];

/***************************************************************************
 ** MARK: STATIC FUNCTION DEFS
 ***************************************************************************/

static SmBrep *get_brep(lc_shape_t s)
{
    if (s.id == 0 || s.id > LC_MAX_SHAPES)
    {
        return NULL;
    }
    return s_shapes[s.id - 1];
}

/* Takes ownership of b; frees it if the table is full. */
static lc_status_t store(SmBrep *b, lc_shape_t *out)
{
    for (uint32_t i = 0; i < LC_MAX_SHAPES; i++)
    {
        if (!s_shapes[i])
        {
            s_shapes[i] = b;
            out->id = i + 1;
            return LC_OK;
        }
    }
    delete b;
    return LC_ERR_FULL;
}

static lc_status_t finish(SmApiStatus st, SmBrep *b, lc_shape_t *out)
{
    if (st != SM_SUCCESS || !b)
    {
        return LC_ERR_KERNEL;
    }
    return store(b, out);
}

static double vlen(const double v[3])
{
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

static void free_curves(SmTArray<SmCurve *> &cs)
{
    for (ULONG i = 0; i < cs.GetSize(); i++)
    {
        delete cs[i];
    }
}

/* Builds the profile in local XY (z = 0); the sweep happens there and the
 * result is then moved onto the plane, because SM_API arcs are XY-only. */
static bool build_curves(const lc_seg_t *segs, uint32_t n, SmTArray<SmCurve *> &cs)
{
    for (uint32_t i = 0; i < n; i++)
    {
        const lc_seg_t &g = segs[i];
        if (g.kind == LC_SEG_LINE)
        {
            SmLine *l = NULL;
            if (SmApiCreateLineSegment(SmPoint3d(g.x0, g.y0, 0), SmPoint3d(g.x1, g.y1, 0), l) != SM_SUCCESS || !l)
            {
                return false;
            }
            cs.Add((SmCurve *)l);
        }
        else
        {
            /* SM_API arcs are always ccw, so a cw arc is built as the ccw arc from p1 to p0. */
            double sx = g.ccw ? g.x0 : g.x1, sy = g.ccw ? g.y0 : g.y1;
            double ex = g.ccw ? g.x1 : g.x0, ey = g.ccw ? g.y1 : g.y0;
            double r = std::hypot(sx - g.cx, sy - g.cy);
            double a0 = std::atan2(sy - g.cy, sx - g.cx) * 180.0 / LC_PI;
            double a1 = std::atan2(ey - g.cy, ex - g.cx) * 180.0 / LC_PI;
            while (a1 <= a0)
            {
                a1 += 360.0;
            }
            SmBSplineCurve *c = NULL;
            if (r <= 0 || SmApiCreateArc(SmPoint3d(g.cx, g.cy, 0), r, a0, a1, c) != SM_SUCCESS || !c)
            {
                return false;
            }
            cs.Add((SmCurve *)c);
        }
    }
    return true;
}

/* Rotates local space onto the plane frame (x -> x_dir, z -> normal), then translates to origin. */
static bool place_on_plane(SmBrep *b, const lc_plane_t *pl)
{
    double z[3] = {pl->normal[0], pl->normal[1], pl->normal[2]};
    double x[3] = {pl->x_dir[0], pl->x_dir[1], pl->x_dir[2]};
    double zl = vlen(z);
    if (zl < 1e-12)
    {
        return false;
    }
    for (int i = 0; i < 3; i++)
    {
        z[i] /= zl;
    }
    double d = x[0] * z[0] + x[1] * z[1] + x[2] * z[2];
    for (int i = 0; i < 3; i++)
    {
        x[i] -= d * z[i];
    }
    double xl = vlen(x);
    if (xl < 1e-12)
    {
        return false;
    }
    for (int i = 0; i < 3; i++)
    {
        x[i] /= xl;
    }
    double y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    /* R has columns x, y, z: R[r][c]. Axis-angle from the rotation matrix. */
    double tr = x[0] + y[1] + z[2];
    double c = (tr - 1.0) / 2.0;
    c = c > 1 ? 1 : (c < -1 ? -1 : c);
    double ang = std::acos(c);
    double ax[3];
    if (ang < 1e-12)
    {
        ang = 0;
        ax[0] = 0; ax[1] = 0; ax[2] = 1;
    }
    else if (LC_PI - ang < 1e-6)
    {
        /* 180 degrees: axis from the diagonal, R = 2 a a^T - I. */
        double dx = (x[0] + 1) / 2, dy = (y[1] + 1) / 2, dz = (z[2] + 1) / 2;
        if (dx >= dy && dx >= dz)
        {
            ax[0] = std::sqrt(dx); ax[1] = x[1] / (2 * ax[0]); ax[2] = x[2] / (2 * ax[0]);
        }
        else if (dy >= dz)
        {
            ax[1] = std::sqrt(dy); ax[0] = x[1] / (2 * ax[1]); ax[2] = y[2] / (2 * ax[1]);
        }
        else
        {
            ax[2] = std::sqrt(dz); ax[0] = x[2] / (2 * ax[2]); ax[1] = y[2] / (2 * ax[2]);
        }
    }
    else
    {
        /* R[2][1]-R[1][2] etc.; R[r][c] = col c component r. */
        ax[0] = y[2] - z[1];
        ax[1] = z[0] - x[2];
        ax[2] = x[1] - y[0];
        double al = vlen(ax);
        for (int i = 0; i < 3; i++)
        {
            ax[i] /= al;
        }
    }
    if (ang != 0 && SmApiRotate((SmObject *)b, SmVector3d(0, 0, 0), SmVector3d(ax[0], ax[1], ax[2]), ang * 180.0 / LC_PI) != SM_SUCCESS)
    {
        return false;
    }
    return SmApiTranslate((SmObject *)b, SmVector3d(pl->origin[0], pl->origin[1], pl->origin[2])) == SM_SUCCESS;
}

static lc_status_t sweep(const lc_plane_t *pl, const lc_seg_t *segs, uint32_t n, bool rotational, const double axis_origin[2],
                         const double axis_dir[2], double amount, lc_shape_t *out)
{
    if (!pl || !segs || n == 0 || !out || !(rotational ? (axis_origin && axis_dir) : true))
    {
        return LC_ERR_INVALID;
    }
    SmTArray<SmCurve *> cs;
    SmBrep *b = NULL;
    SmApiStatus st = SM_ERR;
    if (!build_curves(segs, n, cs))
    {
        free_curves(cs);
        return LC_ERR_KERNEL;
    }
    if (rotational)
    {
        st = SmApiCreateRotationalSweep(cs, SmPoint3d(axis_origin[0], axis_origin[1], 0), SmVector3d(axis_dir[0], axis_dir[1], 0),
                                        amount * 180.0 / LC_PI, 1, b);
    }
    else
    {
        st = SmApiCreateLinearSweep(cs, SmVector3d(0, 0, 1), amount, 1, b);
    }
    free_curves(cs);
    if (st != SM_SUCCESS || !b)
    {
        return LC_ERR_KERNEL;
    }
    if (!place_on_plane(b, pl))
    {
        delete b;
        return LC_ERR_KERNEL;
    }
    return store(b, out);
}

/***************************************************************************
 ** MARK: PUBLIC FUNCTIONS
 ***************************************************************************/

extern "C" {

void lc_init(void)
{
    try
    {
        SmApiCreateContext();
    }
    catch (...)
    {
    }
}

void lc_shutdown(void)
{
    for (uint32_t i = 0; i < LC_MAX_SHAPES; i++)
    {
        delete s_shapes[i];
        s_shapes[i] = NULL;
    }
}

lc_status_t lc_box(double sx, double sy, double sz, lc_shape_t *out)
{
    if (!out || !(sx > 0 && sy > 0 && sz > 0))
    {
        return LC_ERR_INVALID;
    }
    try
    {
        SmBrep *b = NULL;
        SmApiStatus st = SmApiCreateBox(SmVector3d(0, 0, 0), sx, sy, sz, b);
        return finish(st, b, out);
    }
    catch (...)
    {
        return LC_ERR_KERNEL;
    }
}

lc_status_t lc_cylinder(double radius, double height, lc_shape_t *out)
{
    if (!out || !(radius > 0 && height > 0))
    {
        return LC_ERR_INVALID;
    }
    try
    {
        SmBrep *b = NULL;
        SmApiStatus st = SmApiCreateCylinder(SmVector3d(0, 0, 0), radius, height, b);
        return finish(st, b, out);
    }
    catch (...)
    {
        return LC_ERR_KERNEL;
    }
}

lc_status_t lc_translate(lc_shape_t s, double dx, double dy, double dz)
{
    SmBrep *b = get_brep(s);
    if (!b)
    {
        return LC_ERR_INVALID;
    }
    try
    {
        return SmApiTranslate((SmObject *)b, SmVector3d(dx, dy, dz)) == SM_SUCCESS ? LC_OK : LC_ERR_KERNEL;
    }
    catch (...)
    {
        return LC_ERR_KERNEL;
    }
}

lc_status_t lc_boolean(lc_shape_t a, lc_shape_t b, lc_bool_op_t op, lc_shape_t *out)
{
    SmBrep *pa = get_brep(a);
    SmBrep *pb = get_brep(b);
    if (!pa || !pb || !out)
    {
        return LC_ERR_INVALID;
    }
    SmBrep *ca = NULL;
    SmBrep *cb = NULL;
    try
    {
        /* The kernel consumes its operands, so work on copies to leave the inputs unchanged. */
        if (SmApiBrepCopy(pa, ca) != SM_SUCCESS || !ca || SmApiBrepCopy(pb, cb) != SM_SUCCESS || !cb)
        {
            delete ca;
            delete cb;
            return LC_ERR_KERNEL;
        }
        SmBrep *r = NULL;
        SmApiStatus st = op == LC_BOOL_UNION      ? SmApiBooleanUnion(ca, cb, r)
                         : op == LC_BOOL_SUBTRACT ? SmApiBooleanDifference(ca, cb, r)
                                                  : SmApiBooleanIntersection(ca, cb, r);
        if (st != SM_SUCCESS || !r)
        {
            /* Operands stay allocated on failure. */
            delete ca;
            delete cb;
            return LC_ERR_KERNEL;
        }
        /* On success cb is deleted by the kernel and r aliases ca. */
        return store(r, out);
    }
    catch (...)
    {
        return LC_ERR_KERNEL;
    }
}

lc_status_t lc_extrude(const lc_plane_t *pl, const lc_seg_t *segs, uint32_t n, double distance, lc_shape_t *out)
{
    try
    {
        return sweep(pl, segs, n, false, NULL, NULL, distance, out);
    }
    catch (...)
    {
        return LC_ERR_KERNEL;
    }
}

lc_status_t lc_revolve(const lc_plane_t *pl, const lc_seg_t *segs, uint32_t n, const double axis_origin[2], const double axis_dir[2],
                       double angle_rad, lc_shape_t *out)
{
    try
    {
        return sweep(pl, segs, n, true, axis_origin, axis_dir, angle_rad, out);
    }
    catch (...)
    {
        return LC_ERR_KERNEL;
    }
}

lc_status_t lc_tessellate(lc_shape_t s, double chord_tol, lc_mesh_t *out)
{
    SmBrep *b = get_brep(s);
    if (!b || !out || !(chord_tol > 0))
    {
        return LC_ERR_INVALID;
    }
    out->positions = NULL;
    out->normals = NULL;
    out->indices = NULL;
    out->vertex_count = out->index_count = 0;
    SmPolyBrep *pb = NULL;
    try
    {
        SmTessellationParams tp;
        tp.dChordHeightTol = chord_tol;
        if (SmApiTessellate(b, pb, tp) != SM_SUCCESS || !pb)
        {
            return LC_ERR_KERNEL;
        }
        SmTArray<SmPolyFace *> pf;
        pb->GetPolyFaces(pf);
        /* Vertices are shared across faces in the kernel, so emit per-face copies (face normals stay sharp). */
        size_t nv = 0, ni = 0;
        for (ULONG i = 0; i < pf.GetSize(); i++)
        {
            SmTArray<SmPolyVertex *> pv;
            pf[i]->GetPolyVertices(pv);
            if (pv.GetSize() >= 3)
            {
                nv += pv.GetSize();
                ni += 3 * (pv.GetSize() - 2);
            }
        }
        float *pos = (float *)std::malloc(sizeof(float) * 3 * (nv ? nv : 1));
        float *nor = (float *)std::malloc(sizeof(float) * 3 * (nv ? nv : 1));
        uint32_t *idx = (uint32_t *)std::malloc(sizeof(uint32_t) * (ni ? ni : 1));
        if (!pos || !nor || !idx)
        {
            std::free(pos);
            std::free(nor);
            std::free(idx);
            delete pb;
            return LC_ERR_KERNEL;
        }
        size_t v = 0, k = 0;
        for (ULONG i = 0; i < pf.GetSize(); i++)
        {
            SmTArray<SmPolyVertex *> pv;
            pf[i]->GetPolyVertices(pv);
            if (pv.GetSize() < 3)
            {
                continue;
            }
            size_t base = v;
            for (ULONG j = 0; j < pv.GetSize(); j++)
            {
                SmPoint3d p = pv[j]->GetPoint();
                /* Normals are stored per incident face, coordinated with GetFacesRef(). */
                SmVector3d n(0, 0, 0);
                SmTArray<SmTopology *> &vf = pv[j]->GetFacesRef();
                for (ULONG q = 0; q < vf.GetSize(); q++)
                {
                    if (vf[q] == (SmTopology *)pf[i] || vf[q] == (SmTopology *)pf[i]->GetOriginalFace())
                    {
                        n = pv[j]->GetNormalsRef()[q];
                        break;
                    }
                }
                double nl = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
                if (nl > 0)
                {
                    n.x /= nl;
                    n.y /= nl;
                    n.z /= nl;
                }
                pos[3 * v] = (float)p.x;
                pos[3 * v + 1] = (float)p.y;
                pos[3 * v + 2] = (float)p.z;
                nor[3 * v] = (float)n.x;
                nor[3 * v + 1] = (float)n.y;
                nor[3 * v + 2] = (float)n.z;
                v++;
            }
            for (ULONG j = 1; j + 1 < pv.GetSize(); j++)
            {
                idx[k++] = (uint32_t)base;
                idx[k++] = (uint32_t)(base + j);
                idx[k++] = (uint32_t)(base + j + 1);
            }
        }
        delete pb;
        out->positions = pos;
        out->normals = nor;
        out->indices = idx;
        out->vertex_count = (uint32_t)nv;
        out->index_count = (uint32_t)ni;
        return LC_OK;
    }
    catch (...)
    {
        delete pb;
        return LC_ERR_KERNEL;
    }
}

void lc_mesh_free(lc_mesh_t *m)
{
    if (!m)
    {
        return;
    }
    std::free(m->positions);
    std::free(m->normals);
    std::free(m->indices);
    m->positions = NULL;
    m->normals = NULL;
    m->indices = NULL;
    m->vertex_count = m->index_count = 0;
}

lc_status_t lc_volume(lc_shape_t s, double *out)
{
    SmBrep *b = get_brep(s);
    if (!b || !out)
    {
        return LC_ERR_INVALID;
    }
    try
    {
        double area = 0, vol = 0, mass = 0;
        SmPoint3d c, org(0, 0, 0);
        SmVector3d mi, pi;
        if (SmApiBrepComputeMassProperties(b, LC_VOLUME_ACCURACY, 1.0, org, area, vol, mass, c, mi, pi) != SM_SUCCESS)
        {
            return LC_ERR_KERNEL;
        }
        *out = vol;
        return LC_OK;
    }
    catch (...)
    {
        return LC_ERR_KERNEL;
    }
}

void lc_shape_free(lc_shape_t s)
{
    if (s.id == 0 || s.id > LC_MAX_SHAPES)
    {
        return;
    }
    delete s_shapes[s.id - 1];
    s_shapes[s.id - 1] = NULL;
}

} /* extern "C" */
