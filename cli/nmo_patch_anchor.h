/**
 * @file nmo_patch_anchor.h
 * @brief Patch anchors: where each object a patch names sits in its input file.
 *
 * A patch names the objects of its input by id. Its anchors give each of
 * those ids a path of names ("Gameplay_Energy/Delayer.out.Out"), written when
 * the patch is made and checked before it is applied, so that a patch given
 * another file (or a changed one) stops instead of editing other objects.
 */

#ifndef NMO_PATCH_ANCHOR_H
#define NMO_PATCH_ANCHOR_H

#include "core/nmo_error.h"
#include "runtime/nmo_workspace.h"
#include "yyjson.h"

#include <stdbool.h>

/*
 * Add "anchors" to the patch manifest `root`: one per object id its
 * operations name, with the path that object has in `workspace`.
 */
nmo_status_t nmo_patch_anchors_add(yyjson_mut_doc *doc, yyjson_mut_val *root,
                                   nmo_workspace_t *workspace);

/*
 * The input as it was before any edit: its script model and its object ids.
 * Take it before a first plan runs in `workspace`; anchors made from it name
 * only objects of the input, never ones the edits made.
 */
typedef struct nmo_patch_anchor_base nmo_patch_anchor_base_t;
nmo_status_t nmo_patch_anchor_base_capture(nmo_workspace_t *workspace,
                                           nmo_patch_anchor_base_t **out_base);
void nmo_patch_anchor_base_free(nmo_patch_anchor_base_t *base);

/* As nmo_patch_anchors_add(), the paths from `base` (names of objects outside
 * the scripts come from `workspace`) */
nmo_status_t nmo_patch_anchors_add_from_base(yyjson_mut_doc *doc, yyjson_mut_val *root,
                                             const nmo_patch_anchor_base_t *base,
                                             nmo_workspace_t *workspace);

/*
 * Check the anchors of the patch file `patch_path` against `workspace`.
 * Returns true when it has none or all match; otherwise prints each mismatch
 * to stderr and returns false.
 */
bool nmo_patch_anchors_check(const char *patch_path, nmo_workspace_t *workspace);

#endif /* NMO_PATCH_ANCHOR_H */
