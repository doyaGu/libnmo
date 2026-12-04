/**
 * @file kernel/lifecycle/export_deps.c
 * @brief Read-only Virtools CK_DEPENDENCIES_SAVE closure expansion for
 *        subset engine exports (nmo_engine_export_options_t::include_ids).
 */

#include "export_internal.h"

#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_animation_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_dataarray_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_level_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_scene_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"

#include <string.h>

typedef struct export_dep_ctx {
    const nmo_engine_t *engine;
    const nmo_engine_export_dependencies_t *deps_cfg;
    nmo_engine_export_dependency_mode_t mode;
    uint32_t masks[ENG_DEPENDENCY_CLASSES];
    bool include_dynamic;
    nmo_object_id_t holder_id;
    eng_map_t *allowed;
    nmo_object_id_t *queue;
    size_t queue_head;
    size_t queue_tail;
    size_t queue_cap;
    nmo_status_t status;
} export_dep_ctx_t;

/* Default CK_DEPENDENCIES_SAVE masks per Virtools CK2 / CK2_3D conventions. */
static const struct {
    nmo_class_id_t class_id;
    uint32_t mask;
} default_save_dependencies[] = {
    {NMO_CID_BEOBJECT, 3u},     /* bit 0: scripts, bit 1: attributes */
    {NMO_CID_3DENTITY, 7u},     /* bit 0: meshes, bit 1: children, bit 2: animations */
    {NMO_CID_MESH, 1u},         /* bit 0: materials */
    {NMO_CID_MATERIAL, 1u},     /* bit 0: textures */
    {NMO_CID_SPRITE3D, 1u},     /* bit 0: material */
    {NMO_CID_2DENTITY, 3u},     /* bit 0: material, bit 1: children */
    {NMO_CID_TARGETCAMERA, 1u}, /* bit 0: target entity */
    {NMO_CID_TARGETLIGHT, 1u},  /* bit 0: target entity */
    {NMO_CID_CURVE, 1u},        /* bit 0: control points */
    {NMO_CID_GROUP, 1u},        /* bit 0: member objects */
    {NMO_CID_DATAARRAY, 1u},    /* bit 0: object column entries */
    {NMO_CID_CHARACTER, 7u},    /* bit 0: animations, bit 1: body parts, bit 2: floor */
    {NMO_CID_GRID, 1u},         /* bit 0: layers */
    {NMO_CID_PLACE, 1u},        /* bit 0: portals */
    {NMO_CID_SCENE, 1u},        /* bit 0: members, background texture, starting camera */
    {NMO_CID_LEVEL, 1u},        /* bit 0: scenes */
};

static bool derives_from(
    const nmo_engine_t *engine,
    nmo_class_id_t class_id,
    nmo_class_id_t base_id)
{
    return class_id == base_id ||
           (class_id != 0u &&
            nmo_type_registry_is_class_derived_from(engine->types, class_id, base_id));
}

static bool object_is_live(const nmo_engine_t *engine, nmo_object_id_t id)
{
    return id != NMO_OBJECT_ID_NONE &&
           nmo_world_has(engine->world, id) &&
           !eng_destroyed(engine, id) &&
           nmo_world_class(engine->world, id) != 0u;
}

static bool object_is_exportable(
    const nmo_engine_t *engine,
    nmo_object_id_t id,
    bool include_dynamic)
{
    if (!object_is_live(engine, id)) {
        return false;
    }
    const uint32_t obj_flags = nmo_world_flags(engine->world, id);
    if ((obj_flags & CK_OBJECT_NOTTOBESAVED) != 0u) {
        return false;
    }
    if (!include_dynamic) {
        const bool is_dynamic =
            eng_is_dynamic(engine, id) ||
            (obj_flags & CK_OBJECT_DYNAMIC) == CK_OBJECT_DYNAMIC;
        if (is_dynamic) {
            return false;
        }
    }
    return true;
}

static uint32_t dep_class_mask(const void *user, nmo_class_id_t class_id)
{
    const export_dep_ctx_t *ctx = (const export_dep_ctx_t *)user;
    if (ctx->mode == NMO_ENGINE_EXPORT_DEPS_NONE) {
        return 0u;
    }
    if (ctx->mode == NMO_ENGINE_EXPORT_DEPS_FULL) {
        return 0xFFFFu;
    }
    if (class_id < ENG_DEPENDENCY_CLASSES) {
        return ctx->masks[class_id];
    }
    if (ctx->mode == NMO_ENGINE_EXPORT_DEPS_CUSTOM && ctx->deps_cfg != NULL) {
        uint32_t mask = 0u;
        for (size_t i = 0u; i < ctx->deps_cfg->override_count; ++i) {
            if (ctx->deps_cfg->overrides[i].class_id == class_id) {
                mask = ctx->deps_cfg->overrides[i].mask;
            }
        }
        return mask;
    }
    return 0u;
}

static bool queue_push(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    if (!eng_storage_reserve(ctx->engine->host_allocator, (void **)&ctx->queue,
                             &ctx->queue_cap, ctx->queue_tail + 1u, sizeof(*ctx->queue))) {
        ctx->status = NMO_ERR_NOMEM;
        return false;
    }
    ctx->queue[ctx->queue_tail++] = id;
    return true;
}

static void dep_add_id(void *user, nmo_object_id_t id)
{
    export_dep_ctx_t *ctx = (export_dep_ctx_t *)user;
    if (ctx->status != NMO_OK || id == NMO_OBJECT_ID_NONE) {
        return;
    }
    if (eng_map_get(ctx->allowed, id) >= 0) {
        return;
    }
    if (!object_is_exportable(ctx->engine, id, ctx->include_dynamic)) {
        return;
    }
    if (!eng_map_put(ctx->allowed, id, 1)) {
        ctx->status = NMO_ERR_NOMEM;
        return;
    }
    (void)queue_push(ctx, id);
}

static void dep_add_ref(void *user, const nmo_ref_t *ref)
{
    export_dep_ctx_t *ctx = (export_dep_ctx_t *)user;
    if (ctx->status != NMO_OK || ref == NULL) {
        return;
    }
    nmo_object_id_t target = nmo_world_ref(ctx->engine->world, ctx->holder_id, ref);
    if (target == NMO_OBJECT_ID_NONE) {
        target = nmo_ref_runtime_id(ref);
    }
    dep_add_id(ctx, target);
}

static void dep_add_module_local(
    export_dep_ctx_t *ctx,
    const eng_module_t *mod,
    nmo_object_id_t local_id)
{
    if (local_id == NMO_OBJECT_ID_NONE) {
        return;
    }
    if (mod != NULL) {
        dep_add_id(ctx, eng_export_resolve_module_local_id(ctx->engine, mod, local_id));
    } else {
        dep_add_id(ctx, local_id);
    }
}

static void dep_add_behavior_ref_array(
    export_dep_ctx_t *ctx,
    const eng_module_t *mod,
    const nmo_array_t *arr)
{
    if (arr == NULL) {
        return;
    }
    for (size_t i = 0u; i < arr->count && ctx->status == NMO_OK; ++i) {
        const nmo_behavior_ref_t *entry =
            (const nmo_behavior_ref_t *)nmo_array_get(arr, i);
        if (entry == NULL) {
            continue;
        }
        if (mod != NULL) {
            dep_add_module_local(ctx, mod, nmo_behavior_ref_runtime_id(entry));
        } else {
            dep_add_ref(ctx, &entry->ref);
        }
    }
}

static void dep_scan_value_bytes(
    export_dep_ctx_t *ctx,
    nmo_guid_t type_guid,
    const nmo_type_descriptor_t *type_desc,
    const uint8_t *data,
    uint32_t size)
{
    if (ctx->status != NMO_OK || data == NULL || size == 0u) {
        return;
    }
    const nmo_engine_t *engine = ctx->engine;
    if (type_desc == NULL && !nmo_guid_is_null(type_guid) && engine->types != NULL) {
        type_desc = nmo_type_registry_find_by_guid(engine->types, type_guid);
    }
    if (nmo_guid_equals(type_guid, CKPGUID_OBJECTARRAY)) {
        const size_t count = (size_t)size / sizeof(nmo_object_id_t);
        for (size_t i = 0u; i < count && ctx->status == NMO_OK; ++i) {
            nmo_object_id_t target = 0u;
            memcpy(&target, data + i * sizeof(target), sizeof(target));
            dep_add_id(ctx, target);
        }
        return;
    }
    if (type_desc != NULL && type_desc->object_class_id != 0u &&
        size >= sizeof(nmo_object_id_t)) {
        nmo_object_id_t target = 0u;
        memcpy(&target, data, sizeof(target));
        dep_add_id(ctx, target);
    }
}

static void expand_behavior_graph(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    const nmo_engine_t *engine = ctx->engine;
    const int32_t node_idx = eng_map_get(&engine->node_map, id);
    if (node_idx >= 0 && (size_t)node_idx < engine->nodes.count) {
        const eng_node_t *node = &NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node_idx];
        const int32_t *indexes = NMO_ARRAY_DATA(int32_t, &engine->indexes);
        const eng_io_t *ios = NMO_ARRAY_DATA(eng_io_t, &engine->ios);
        const eng_param_t *params = NMO_ARRAY_DATA(eng_param_t, &engine->params);
        const eng_node_t *nodes = NMO_ARRAY_DATA(eng_node_t, &engine->nodes);
        const eng_link_t *links = NMO_ARRAY_DATA(eng_link_t, &engine->links);

        if (node->target >= 0 && (size_t)node->target < engine->params.count) {
            dep_add_id(ctx, params[node->target].id);
        }
        for (uint32_t i = 0u;
             i < node->input_count && (size_t)(node->first_input + i) < engine->indexes.count;
             ++i) {
            int32_t idx = indexes[node->first_input + i];
            if (idx >= 0 && (size_t)idx < engine->ios.count) {
                dep_add_id(ctx, ios[idx].id);
            }
        }
        for (uint32_t i = 0u;
             i < node->output_count && (size_t)(node->first_output + i) < engine->indexes.count;
             ++i) {
            int32_t idx = indexes[node->first_output + i];
            if (idx >= 0 && (size_t)idx < engine->ios.count) {
                dep_add_id(ctx, ios[idx].id);
            }
        }
        for (uint32_t i = 0u;
             i < node->pin_count && (size_t)(node->first_pin + i) < engine->indexes.count;
             ++i) {
            int32_t idx = indexes[node->first_pin + i];
            if (idx >= 0 && (size_t)idx < engine->params.count) {
                dep_add_id(ctx, params[idx].id);
            }
        }
        for (uint32_t i = 0u;
             i < node->pout_count && (size_t)(node->first_pout + i) < engine->indexes.count;
             ++i) {
            int32_t idx = indexes[node->first_pout + i];
            if (idx >= 0 && (size_t)idx < engine->params.count) {
                dep_add_id(ctx, params[idx].id);
            }
        }
        for (uint32_t i = 0u;
             i < node->local_count && (size_t)(node->first_local + i) < engine->indexes.count;
             ++i) {
            int32_t idx = indexes[node->first_local + i];
            if (idx >= 0 && (size_t)idx < engine->params.count) {
                dep_add_id(ctx, params[idx].id);
            }
        }

        if ((node->flags & CKBEHAVIOR_BUILDINGBLOCK) == 0u) {
            for (uint32_t i = 0u;
                 i < node->child_count &&
                 (size_t)(node->first_child + i) < engine->indexes.count;
                 ++i) {
                int32_t idx = indexes[node->first_child + i];
                if (idx >= 0 && (size_t)idx < engine->nodes.count) {
                    dep_add_id(ctx, nodes[idx].id);
                }
            }
            for (uint32_t i = 0u;
                 i < node->link_count && (size_t)(node->first_link + i) < engine->links.count;
                 ++i) {
                dep_add_id(ctx, links[node->first_link + i].id);
            }

            /* Operations live on the behavior's world or document state. */
            const eng_module_t *mod = NULL;
            const nmo_behavior_state_t *bstate = (const nmo_behavior_state_t *)
                nmo_world_get(engine->world, id, NMO_CID_BEHAVIOR);
            if (bstate == NULL) {
                bstate = (const nmo_behavior_state_t *)
                    eng_graph_state(engine, id, NMO_CID_BEHAVIOR, &mod);
            }
            if (bstate != NULL) {
                dep_add_behavior_ref_array(ctx, mod, &bstate->operations);
            }
        }
        return;
    }

    const eng_module_t *mod = NULL;
    const nmo_behavior_state_t *bstate = (const nmo_behavior_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_BEHAVIOR);
    if (bstate == NULL) {
        bstate = (const nmo_behavior_state_t *)
            eng_graph_state(engine, id, NMO_CID_BEHAVIOR, &mod);
    }
    if (bstate == NULL) {
        return;
    }
    if (mod != NULL) {
        dep_add_module_local(ctx, mod, nmo_behavior_target_parameter_id(bstate));
    } else {
        dep_add_ref(ctx, &bstate->target_parameter);
    }
    dep_add_behavior_ref_array(ctx, mod, &bstate->inputs);
    dep_add_behavior_ref_array(ctx, mod, &bstate->outputs);
    dep_add_behavior_ref_array(ctx, mod, &bstate->sub_behavior_links);
    dep_add_behavior_ref_array(ctx, mod, &bstate->sub_behaviors);
    dep_add_behavior_ref_array(ctx, mod, &bstate->operations);
    dep_add_behavior_ref_array(ctx, mod, &bstate->in_parameters);
    dep_add_behavior_ref_array(ctx, mod, &bstate->out_parameters);
    dep_add_behavior_ref_array(ctx, mod, &bstate->local_parameters);
}

static void expand_operation(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    const nmo_engine_t *engine = ctx->engine;
    const int32_t op_idx = eng_map_get(&engine->operation_map, id);
    if (op_idx >= 0 && (size_t)op_idx < engine->operations.count) {
        const eng_operation_t *op = &NMO_ARRAY_DATA(eng_operation_t, &engine->operations)[op_idx];
        const eng_param_t *params = NMO_ARRAY_DATA(eng_param_t, &engine->params);
        const int32_t pids[3] = {op->in1, op->in2, op->out};
        for (int i = 0; i < 3; ++i) {
            if (pids[i] >= 0 && (size_t)pids[i] < engine->params.count) {
                dep_add_id(ctx, params[pids[i]].id);
            }
        }
        return;
    }

    const eng_module_t *mod = NULL;
    const nmo_parameteroperation_state_t *state = (const nmo_parameteroperation_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_PARAMETEROPERATION);
    if (state == NULL) {
        state = (const nmo_parameteroperation_state_t *)
            eng_graph_state(engine, id, NMO_CID_PARAMETEROPERATION, &mod);
    }
    if (state == NULL) {
        return;
    }
    const nmo_ref_t *refs[3] = {&state->in1.ref, &state->in2.ref, &state->out.ref};
    for (int i = 0; i < 3; ++i) {
        if (mod != NULL) {
            dep_add_module_local(ctx, mod, nmo_ref_runtime_id(refs[i]));
        } else {
            dep_add_ref(ctx, refs[i]);
        }
    }
}

static void expand_parameter_in(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    if ((dep_class_mask(ctx, NMO_CID_PARAMETERIN) & 1u) == 0u) {
        return;
    }
    const nmo_engine_t *engine = ctx->engine;
    const int32_t param_idx = eng_map_get(&engine->param_map, id);
    if (param_idx >= 0 && (size_t)param_idx < engine->params.count) {
        const eng_param_t *param = &NMO_ARRAY_DATA(eng_param_t, &engine->params)[param_idx];
        if (param->source >= 0 && (size_t)param->source < engine->params.count) {
            dep_add_id(ctx, NMO_ARRAY_DATA(eng_param_t, &engine->params)[param->source].id);
        }
        return;
    }
    const eng_module_t *mod = NULL;
    const nmo_parameterin_state_t *state = (const nmo_parameterin_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_PARAMETERIN);
    if (state == NULL) {
        state = (const nmo_parameterin_state_t *)
            eng_graph_state(engine, id, NMO_CID_PARAMETERIN, &mod);
    }
    if (state != NULL) {
        if (mod != NULL) {
            dep_add_module_local(ctx, mod, nmo_ref_runtime_id(&state->source));
        } else {
            dep_add_ref(ctx, &state->source);
        }
    }
}

static void expand_value_parameter(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    if ((dep_class_mask(ctx, NMO_CID_PARAMETER) & 1u) == 0u) {
        return;
    }
    const nmo_engine_t *engine = ctx->engine;
    const eng_param_t *param = eng_live_value_parameter(engine, id);
    if (param != NULL) {
        if (!param->myself) {
            const eng_value_t *val = eng_param_value(engine, param);
            if (val != NULL) {
                dep_scan_value_bytes(ctx, param->type, param->type_desc, val->data, val->size);
            }
        }
        return;
    }
    const eng_module_t *mod = NULL;
    const nmo_parameter_state_t *state = (const nmo_parameter_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_PARAMETER);
    if (state == NULL) {
        state = (const nmo_parameter_state_t *)
            eng_graph_state(engine, id, NMO_CID_PARAMETER, &mod);
    }
    if (state == NULL) {
        return;
    }
    if (state->mode == CKPARAM_MODE_OBJECT) {
        if (mod != NULL) {
            dep_add_module_local(ctx, mod, nmo_ref_runtime_id(&state->object_ref));
        } else {
            dep_add_ref(ctx, &state->object_ref);
        }
    }
}

static void expand_beobject(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    const nmo_engine_t *engine = ctx->engine;
    const uint32_t mask = dep_class_mask(ctx, NMO_CID_BEOBJECT);

    if ((mask & 1u) != 0u) {
        const eng_object_t *entry = eng_beobject_find(engine, id);
        if (entry != NULL && !entry->destroyed) {
            const int32_t *indexes = NMO_ARRAY_DATA(int32_t, &engine->indexes);
            const eng_node_t *nodes = NMO_ARRAY_DATA(eng_node_t, &engine->nodes);
            for (uint32_t i = 0u;
                 i < entry->script_count &&
                 (size_t)(entry->first_script + i) < engine->indexes.count;
                 ++i) {
                int32_t node_idx = indexes[entry->first_script + i];
                if (node_idx >= 0 && (size_t)node_idx < engine->nodes.count) {
                    /* CK_DEPENDENCIES_SAVE includes locked scripts too. */
                    dep_add_id(ctx, nodes[node_idx].id);
                }
            }
        } else {
            const nmo_beobject_state_t *be = (const nmo_beobject_state_t *)
                nmo_world_get(engine->world, id, NMO_CID_BEOBJECT);
            if (be != NULL) {
                const nmo_ref_t *scripts = NMO_ARRAY_DATA(nmo_ref_t, &be->scripts);
                for (size_t i = 0u; i < be->scripts.count; ++i) {
                    dep_add_ref(ctx, &scripts[i]);
                }
            }
        }
    }

    if ((mask & 2u) != 0u) {
        const bool scan_param_refs = (dep_class_mask(ctx, NMO_CID_PARAMETER) & 1u) != 0u;
        const eng_object_attributes_t *attrs = engine->attributes.object_cid != 0u
            ? (const eng_object_attributes_t *)
                  nmo_world_get(engine->world, id, engine->attributes.object_cid)
            : NULL;
        if (attrs != NULL) {
            const eng_attribute_type_t *types =
                NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types);
            const eng_attribute_t *items = NMO_ARRAY_DATA(eng_attribute_t, &attrs->items);
            for (size_t i = 0u; i < attrs->items.count && ctx->status == NMO_OK; ++i) {
                const eng_attribute_t *attr = &items[i];
                if (attr->type < 0 || (size_t)attr->type >= engine->attributes.types.count ||
                    !types[attr->type].present ||
                    (types[attr->type].flags & CK_ATTRIBUT_DONOTSAVE) != 0u) {
                    continue;
                }
                if (attr->parameter != NMO_OBJECT_ID_NONE) {
                    dep_add_id(ctx, attr->parameter);
                }
                if (scan_param_refs && attr->has_value) {
                    if (attr->fields != NULL && attr->field_count > 0u) {
                        for (uint32_t f = 0u; f < attr->field_count; ++f) {
                            const eng_param_t *fp =
                                eng_live_value_parameter(engine, attr->fields[f]);
                            if (fp != NULL && !fp->myself) {
                                const eng_value_t *val = eng_param_value(engine, fp);
                                if (val != NULL) {
                                    dep_scan_value_bytes(
                                        ctx, fp->type, fp->type_desc, val->data, val->size);
                                }
                            }
                        }
                    } else if (attr->parameter == NMO_OBJECT_ID_NONE ||
                               !object_is_live(engine, attr->parameter)) {
                        const eng_param_t *p = eng_attribute_read_parameter(engine, attr);
                        if (p != NULL && !p->myself) {
                            const eng_value_t *val = eng_param_value(engine, p);
                            if (val != NULL) {
                                dep_scan_value_bytes(
                                    ctx, p->type, p->type_desc, val->data, val->size);
                            }
                        }
                    }
                }
            }
        } else {
            const nmo_beobject_state_t *be = (const nmo_beobject_state_t *)
                nmo_world_get(engine->world, id, NMO_CID_BEOBJECT);
            if (be != NULL) {
                const nmo_beobject_attribute_t *items =
                    NMO_ARRAY_DATA(nmo_beobject_attribute_t, &be->attributes);
                for (size_t i = 0u; i < be->attributes.count; ++i) {
                    dep_add_ref(ctx, &items[i].parameter);
                }
            }
        }
    }
}

static void expand_scene_members(export_dep_ctx_t *ctx, const eng_scene_t *scene)
{
    if (scene == NULL) {
        return;
    }
    const eng_scene_member_t *members = NMO_ARRAY_DATA(eng_scene_member_t, &scene->members);
    for (size_t i = 0u; i < scene->members.count && ctx->status == NMO_OK; ++i) {
        dep_add_id(ctx, members[i].id);
    }
    dep_add_id(ctx, scene->background_texture);
    dep_add_id(ctx, scene->starting_camera);
}

static void expand_scene(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    if ((dep_class_mask(ctx, NMO_CID_SCENE) & 1u) == 0u) {
        return;
    }
    const nmo_engine_t *engine = ctx->engine;
    const eng_scene_t *live = eng_find_scene(engine, id);
    if (live != NULL) {
        expand_scene_members(ctx, live);
        return;
    }
    const nmo_scene_state_t *state = (const nmo_scene_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_SCENE);
    if (state == NULL) {
        return;
    }
    const nmo_scene_object_desc_t *descs =
        NMO_ARRAY_DATA(nmo_scene_object_desc_t, &state->object_descs);
    for (size_t i = 0u; i < state->object_descs.count && ctx->status == NMO_OK; ++i) {
        dep_add_ref(ctx, &descs[i].ref);
    }
    dep_add_ref(ctx, &state->background_texture);
    dep_add_ref(ctx, &state->starting_camera);
}

static void expand_level(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    if ((dep_class_mask(ctx, NMO_CID_LEVEL) & 1u) == 0u) {
        return;
    }
    const nmo_engine_t *engine = ctx->engine;
    if (engine->has_level_scene && id == engine->level_id) {
        if (engine->level_scene.id != NMO_OBJECT_ID_NONE) {
            dep_add_id(ctx, engine->level_scene.id);
        } else {
            expand_scene_members(ctx, &engine->level_scene);
        }
        dep_add_id(ctx, eng_current_scene_id(engine));
        const eng_scene_t *add = NMO_ARRAY_DATA(eng_scene_t, &engine->additional_scenes);
        for (size_t i = 0u; i < engine->additional_scenes.count && ctx->status == NMO_OK; ++i) {
            dep_add_id(ctx, add[i].id);
        }
        return;
    }
    const nmo_level_state_t *state = (const nmo_level_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_LEVEL);
    if (state == NULL) {
        return;
    }
    dep_add_ref(ctx, &state->level_scene);
    dep_add_ref(ctx, &state->current_scene);
    const nmo_ref_t *scenes = NMO_ARRAY_DATA(nmo_ref_t, &state->scene_ids);
    for (size_t i = 0u; i < state->scene_ids.count && ctx->status == NMO_OK; ++i) {
        dep_add_ref(ctx, &scenes[i]);
    }
}

static void expand_3dentity(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    const nmo_engine_t *engine = ctx->engine;
    const uint32_t mask = dep_class_mask(ctx, NMO_CID_3DENTITY);
    const nmo_3dentity_state_t *state = (const nmo_3dentity_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_3DENTITY);

    if (state != NULL && (mask & 1u) != 0u) {
        dep_add_ref(ctx, &state->current_mesh);
        for (uint32_t i = 0u;
             state->mesh_ids != NULL && i < state->mesh_count && ctx->status == NMO_OK;
             ++i) {
            dep_add_ref(ctx, &state->mesh_ids[i]);
        }
    }
    if ((mask & 2u) != 0u) {
        int32_t entity = eng_entity_index(engine, id);
        if (entity >= 0) {
            for (int32_t c = eng_entity_at(engine, entity)->first_child;
                 c >= 0 && ctx->status == NMO_OK;
                 c = eng_entity_at(engine, c)->next_sibling) {
                dep_add_id(ctx, eng_entity_at(engine, c)->id);
            }
        }
    }
    if (state != NULL && (mask & 4u) != 0u) {
        for (uint32_t i = 0u;
             state->animation_ids != NULL && i < state->animation_count && ctx->status == NMO_OK;
             ++i) {
            dep_add_ref(ctx, &state->animation_ids[i]);
        }
    }
}

static void expand_curve(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    if ((dep_class_mask(ctx, NMO_CID_CURVE) & 1u) == 0u) {
        return;
    }
    const nmo_curve_state_t *state = (const nmo_curve_state_t *)
        nmo_world_get(ctx->engine->world, id, NMO_CID_CURVE);
    if (state == NULL || state->control_point_ids == NULL) {
        return;
    }
    for (uint32_t i = 0u; i < state->control_point_count && ctx->status == NMO_OK; ++i) {
        dep_add_ref(ctx, &state->control_point_ids[i]);
    }
}

static void expand_group(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    if ((dep_class_mask(ctx, NMO_CID_GROUP) & 1u) == 0u) {
        return;
    }
    const nmo_engine_t *engine = ctx->engine;
    const eng_group_t *grp = engine->group_cid != 0u
        ? (const eng_group_t *)nmo_world_get(engine->world, id, engine->group_cid)
        : NULL;
    if (grp != NULL && grp->id == id) {
        for (size_t i = 0u; i < grp->count && ctx->status == NMO_OK; ++i) {
            dep_add_id(ctx, grp->objects[i]);
        }
        return;
    }
    const nmo_group_state_t *state = (const nmo_group_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_GROUP);
    if (state != NULL) {
        const nmo_ref_t *refs = NMO_ARRAY_DATA(nmo_ref_t, &state->object_ids);
        for (size_t i = 0u; i < state->object_ids.count && ctx->status == NMO_OK; ++i) {
            dep_add_ref(ctx, &refs[i]);
        }
    }
}

static void expand_dataarray(export_dep_ctx_t *ctx, nmo_object_id_t id)
{
    const nmo_engine_t *engine = ctx->engine;
    const bool include_objects = (dep_class_mask(ctx, NMO_CID_DATAARRAY) & 1u) != 0u;
    const bool scan_param_refs = (dep_class_mask(ctx, NMO_CID_PARAMETER) & 1u) != 0u;
    const eng_array_t *arr = eng_find_array(engine, id);
    if (arr != NULL) {
        for (uint32_t c = 0u; c < arr->column_count && ctx->status == NMO_OK; ++c) {
            const eng_column_t *col = &arr->columns[c];
            if (col->type == CKARRAYTYPE_OBJECT && include_objects) {
                for (uint32_t r = 0u; r < arr->row_count && ctx->status == NMO_OK; ++r) {
                    const eng_cell_t *cell = &arr->cells[(size_t)r * arr->column_count + c];
                    nmo_object_id_t target = (nmo_object_id_t)cell->value;
                    if (target == NMO_OBJECT_ID_NONE) {
                        continue;
                    }
                    nmo_class_id_t tcid = nmo_world_class(engine->world, target);
                    if (tcid != 0u &&
                        !derives_from(engine, tcid, NMO_CID_LEVEL) &&
                        !derives_from(engine, tcid, NMO_CID_SCENE)) {
                        dep_add_id(ctx, target);
                    }
                }
            } else if (col->type == CKARRAYTYPE_PARAMETER) {
                for (uint32_t r = 0u; r < arr->row_count && ctx->status == NMO_OK; ++r) {
                    const eng_cell_t *cell = &arr->cells[(size_t)r * arr->column_count + c];
                    if (cell->parameter != NMO_OBJECT_ID_NONE) {
                        dep_add_id(ctx, cell->parameter);
                    }
                    if (scan_param_refs &&
                        (cell->parameter == NMO_OBJECT_ID_NONE ||
                         !object_is_live(engine, cell->parameter))) {
                        nmo_guid_t pguid = !nmo_guid_is_null(cell->param_type)
                            ? cell->param_type
                            : col->param_type;
                        const eng_param_t *p = cell->parameter != NMO_OBJECT_ID_NONE
                            ? eng_live_value_parameter(engine, cell->parameter)
                            : NULL;
                        if (p != NULL && !p->myself) {
                            const eng_value_t *v = eng_param_value(engine, p);
                            if (v != NULL) {
                                dep_scan_value_bytes(ctx, p->type, p->type_desc, v->data, v->size);
                            }
                        } else if (cell->data != NULL && cell->size > 0u) {
                            dep_scan_value_bytes(ctx, pguid, NULL, cell->data, cell->size);
                        }
                    }
                }
            }
        }
        return;
    }

    const nmo_dataarray_state_t *state = (const nmo_dataarray_state_t *)
        nmo_world_get(engine->world, id, NMO_CID_DATAARRAY);
    if (state == NULL || state->column_formats == NULL || state->rows == NULL) {
        return;
    }
    for (uint32_t c = 0u; c < state->column_count && ctx->status == NMO_OK; ++c) {
        const uint32_t ctype = state->column_formats[c].type;
        if (ctype == (uint32_t)CKARRAYTYPE_OBJECT && include_objects) {
            for (uint32_t r = 0u; r < state->row_count && ctx->status == NMO_OK; ++r) {
                if (state->rows[r].cells == NULL || c >= state->rows[r].column_count) {
                    continue;
                }
                nmo_object_id_t target = nmo_world_ref(
                    engine->world, id, &state->rows[r].cells[c].object_ref);
                nmo_class_id_t tcid = target != 0u ? nmo_world_class(engine->world, target) : 0u;
                if (tcid != 0u &&
                    !derives_from(engine, tcid, NMO_CID_LEVEL) &&
                    !derives_from(engine, tcid, NMO_CID_SCENE)) {
                    dep_add_id(ctx, target);
                }
            }
        } else if (ctype == (uint32_t)CKARRAYTYPE_PARAMETER) {
            for (uint32_t r = 0u; r < state->row_count && ctx->status == NMO_OK; ++r) {
                if (state->rows[r].cells == NULL || c >= state->rows[r].column_count) {
                    continue;
                }
                dep_add_ref(ctx, &state->rows[r].cells[c].parameter.ref);
            }
        }
    }
}

static void expand_object(
    export_dep_ctx_t *ctx,
    const eng_export_dep_collector_t *collector,
    nmo_object_id_t id,
    nmo_class_id_t class_id)
{
    const nmo_engine_t *engine = ctx->engine;

    if (class_id == NMO_CID_KEYEDANIMATION) {
        const nmo_keyedanimation_state_t *state = (const nmo_keyedanimation_state_t *)
            nmo_world_get(engine->world, id, NMO_CID_KEYEDANIMATION);
        if (state != NULL && state->animation_ids != NULL) {
            for (uint32_t i = 0u; i < state->animation_count && ctx->status == NMO_OK; ++i) {
                dep_add_ref(ctx, &state->animation_ids[i]);
            }
        }
    } else if (class_id == NMO_CID_BEHAVIOR) {
        expand_behavior_graph(ctx, id);
    } else if (class_id == NMO_CID_PARAMETEROPERATION) {
        expand_operation(ctx, id);
    } else if (class_id == NMO_CID_PARAMETERIN) {
        expand_parameter_in(ctx, id);
    } else if (derives_from(engine, class_id, NMO_CID_PARAMETER)) {
        expand_value_parameter(ctx, id);
    } else if (derives_from(engine, class_id, NMO_CID_BEOBJECT)) {
        expand_beobject(ctx, id);
        if (derives_from(engine, class_id, NMO_CID_LEVEL)) {
            expand_level(ctx, id);
        } else if (derives_from(engine, class_id, NMO_CID_SCENE)) {
            expand_scene(ctx, id);
        } else if (derives_from(engine, class_id, NMO_CID_3DENTITY)) {
            expand_3dentity(ctx, id);
            if (derives_from(engine, class_id, NMO_CID_CURVE)) {
                expand_curve(ctx, id);
            }
        } else if (derives_from(engine, class_id, NMO_CID_GROUP)) {
            expand_group(ctx, id);
        } else if (derives_from(engine, class_id, NMO_CID_DATAARRAY)) {
            expand_dataarray(ctx, id);
        }
    }

    if (ctx->status == NMO_OK) {
        eng_object_kinds_export_dependencies(engine, id, class_id, collector);
    }
}

static void init_masks(export_dep_ctx_t *ctx, const nmo_engine_export_dependencies_t *cfg)
{
    memset(ctx->masks, 0, sizeof(ctx->masks));
    ctx->deps_cfg = cfg;
    ctx->mode = cfg != NULL ? cfg->mode : NMO_ENGINE_EXPORT_DEPS_DEFAULT;

    const bool load_defaults =
        ctx->mode == NMO_ENGINE_EXPORT_DEPS_DEFAULT ||
        (ctx->mode == NMO_ENGINE_EXPORT_DEPS_CUSTOM && cfg != NULL && cfg->start_from_defaults);
    if (load_defaults) {
        for (size_t i = 0u;
             i < sizeof(default_save_dependencies) / sizeof(default_save_dependencies[0]);
             ++i) {
            nmo_class_id_t cid = default_save_dependencies[i].class_id;
            if (cid < ENG_DEPENDENCY_CLASSES) {
                ctx->masks[cid] = default_save_dependencies[i].mask;
            }
        }
    }
    if (ctx->mode == NMO_ENGINE_EXPORT_DEPS_CUSTOM && cfg != NULL) {
        for (size_t i = 0u; i < cfg->override_count; ++i) {
            nmo_class_id_t cid = cfg->overrides[i].class_id;
            if (cid < ENG_DEPENDENCY_CLASSES) {
                ctx->masks[cid] = cfg->overrides[i].mask;
            }
        }
    }
}

nmo_status_t eng_export_expand_include_set(
    const nmo_engine_t *engine,
    const nmo_engine_export_options_t *opts,
    eng_map_t *out_allowed)
{
    if (engine == NULL || opts == NULL || out_allowed == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    out_allowed->allocator = engine->host_allocator;

    if (opts->include_count == 0u) {
        return NMO_OK;
    }
    if (opts->include_ids == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }

    export_dep_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.engine = engine;
    ctx.include_dynamic = (opts->flags & NMO_ENGINE_EXPORT_INCLUDE_DYNAMIC) != 0u;
    ctx.allowed = out_allowed;
    ctx.status = NMO_OK;
    init_masks(&ctx, opts->dependencies);

    if (!eng_map_reserve(out_allowed, opts->include_count)) {
        return NMO_ERR_NOMEM;
    }

    for (size_t i = 0u; i < opts->include_count; ++i) {
        nmo_object_id_t eid = opts->include_ids[i];
        if (!object_is_live(engine, eid)) {
            ctx.status = NMO_ERR_NOT_FOUND;
            goto cleanup;
        }
        if (eng_map_get(out_allowed, eid) >= 0) {
            continue;
        }
        if (!eng_map_put(out_allowed, eid, 1)) {
            ctx.status = NMO_ERR_NOMEM;
            goto cleanup;
        }
        if (ctx.mode != NMO_ENGINE_EXPORT_DEPS_NONE &&
            object_is_exportable(engine, eid, ctx.include_dynamic)) {
            if (!queue_push(&ctx, eid)) {
                goto cleanup;
            }
        }
    }

    const eng_export_dep_collector_t collector = {
        .class_mask = dep_class_mask,
        .add_id = dep_add_id,
        .add_ref = dep_add_ref,
        .user = &ctx,
    };

    while (ctx.queue_head < ctx.queue_tail && ctx.status == NMO_OK) {
        nmo_object_id_t id = ctx.queue[ctx.queue_head++];
        nmo_class_id_t class_id = nmo_world_class(engine->world, id);
        if (class_id == 0u) {
            continue;
        }
        ctx.holder_id = id;
        expand_object(&ctx, &collector, id, class_id);
    }

cleanup:
    eng_storage_free(engine->host_allocator, ctx.queue);
    if (ctx.status != NMO_OK) {
        eng_map_release(out_allowed);
    }
    return ctx.status;
}
