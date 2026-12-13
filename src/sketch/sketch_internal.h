/*******************************************************************************
 * File:        sketch_internal.h
 * Module:      sketch
 * Author:      SH
 * Created:     2026-12-13
 * License:     MIT
 * Description: Internal interface between sketch.c (model and API) and solve.c
 *              (numerical core). Not part of the public API.
 ******************************************************************************/

#ifndef LC_SKETCH_INTERNAL_H
#define LC_SKETCH_INTERNAL_H

/***************************************************************************
 ** MARK: INCLUDES
 ***************************************************************************/
#include <lc_sketch.h>

#ifdef __cplusplus
extern "C" {
#endif

/***************************************************************************
 ** MARK: CONSTANTS & MACROS
 ***************************************************************************/

/***************************************************************************
 ** MARK: TYPEDEFS
 ***************************************************************************/
typedef struct
{
    int pin_point;  /* entity index whose params are held at their current values, or -1 */
    int soft_point; /* entity index pulled toward (tx, ty) by a weak penalty, or -1 */
    double tx;
    double ty;
} lc_solve_opts_t;

/***************************************************************************
 ** MARK: FUNCTION DEFS
 ***************************************************************************/
lc_solve_result_t sketch_solve_core(lc_sketch_t *s, const lc_solve_opts_t *opts);

#ifdef __cplusplus
}
#endif

#endif /* LC_SKETCH_INTERNAL_H */
