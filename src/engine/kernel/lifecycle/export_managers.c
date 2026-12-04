/**
 * @file kernel/lifecycle/export_managers.c
 * @brief Module owner deduplication and authoritative CKAttributeManager /
 *        CKMessageManager / CKBehaviorManager emission for engine document export.
 */

#include "export_internal.h"

#include "core/nmo_utils.h"
#include "format/nmo_chunk_api.h"
#include "object/builtin/nmo_timemanager_schemas.h"
#include "document/nmo_document.h"
#include "document/nmo_document_file_state.h"
#include "format/nmo_data.h"
#include "object/builtin/nmo_attributemanager_schemas.h"
#include "object/builtin/nmo_behaviormanager_schemas.h"
#include "object/builtin/nmo_messagemanager_schemas.h"
#include "object/nmo_manager_guids.h"
#include "object/nmo_object_enum_defs.h"

#include <limits.h>
#include <string.h>

bool eng_export_module_iter_init(
    const nmo_engine_t *engine,
    eng_export_module_iter_t *it)
{
    if (it == NULL) {
        return false;
    }
    memset(it, 0, sizeof(*it));
    it->engine = engine;
    if (engine == NULL || engine->modules.count == 0u) {
        return true;
    }
    it->seen_owners = (int32_t *)eng_storage_calloc(
        engine->host_allocator, engine->modules.count, sizeof(*it->seen_owners));
    return it->seen_owners != NULL;
}

const eng_module_t *eng_export_module_iter_next(
    eng_export_module_iter_t *it)
{
    if (it == NULL || it->engine == NULL) {
        return NULL;
    }
    const eng_module_t *mods = NMO_ARRAY_DATA(eng_module_t, &it->engine->modules);
    while (it->index < it->engine->modules.count) {
        const size_t m = it->index++;
        const eng_module_t *mod = &mods[m];
        if ((mod->flags & ENG_MODULE_WORLD) != 0u || mod->document == NULL) {
            continue;
        }
        const int32_t owner = mod->owner >= 0 ? mod->owner : (int32_t)m;
        bool seen = false;
        for (size_t k = 0u; k < it->seen_count; ++k) {
            if (it->seen_owners[k] == owner) {
                seen = true;
                break;
            }
        }
        if (seen) {
            continue;
        }
        it->seen_owners[it->seen_count++] = owner;
        return mod;
    }
    return NULL;
}

void eng_export_module_iter_dispose(
    eng_export_module_iter_t *it)
{
    if (it == NULL) {
        return;
    }
    if (it->engine != NULL) {
        eng_storage_free(it->engine->host_allocator, it->seen_owners);
    }
    memset(it, 0, sizeof(*it));
}

typedef struct attr_cat_hint {
    const char *attr_name;
    nmo_guid_t param_guid;
    int32_t cat_index;
} attr_cat_hint_t;

static int32_t add_or_find_attr_category(
    nmo_arena_t *scratch,
    nmo_attribute_category_t **cats,
    uint32_t *cat_count,
    uint32_t *cat_cap,
    const char *name,
    uint32_t flags)
{
    for (uint32_t i = 0u; i < *cat_count; ++i) {
        if ((*cats)[i].present && (*cats)[i].name != NULL &&
            strcmp((*cats)[i].name, name) == 0) {
            return (int32_t)i;
        }
    }
    if (*cat_count >= *cat_cap) {
        uint32_t new_cap = *cat_cap != 0u ? *cat_cap * 2u : 16u;
        size_t bytes = 0u;
        if (!nmo_safe_mul_size(new_cap, sizeof(**cats), &bytes)) {
            return -1;
        }
        nmo_attribute_category_t *grown = (nmo_attribute_category_t *)nmo_arena_alloc(
            scratch, bytes, _Alignof(nmo_attribute_category_t));
        if (grown == NULL) {
            return -1;
        }
        if (*cat_count > 0u) {
            memcpy(grown, *cats, (size_t)*cat_count * sizeof(**cats));
        }
        *cats = grown;
        *cat_cap = new_cap;
    }
    const char *copy = nmo_arena_strdup(scratch, name);
    if (copy == NULL) {
        return -1;
    }
    (*cats)[*cat_count] = (nmo_attribute_category_t){
        .name = copy,
        .flags = flags,
        .present = true,
    };
    return (int32_t)(*cat_count)++;
}

static nmo_status_t collect_module_attr_categories(
    const nmo_engine_t *engine,
    nmo_arena_t *scratch,
    nmo_attribute_category_t **out_cats,
    uint32_t *out_cat_count,
    attr_cat_hint_t **out_hints,
    size_t *out_hint_count)
{
    *out_cats = NULL;
    *out_cat_count = 0u;
    *out_hints = NULL;
    *out_hint_count = 0u;

    eng_export_module_iter_t mod_it;
    if (!eng_export_module_iter_init(engine, &mod_it)) {
        return NMO_ERR_NOMEM;
    }

    nmo_attribute_category_t *cats = NULL;
    uint32_t cat_count = 0u;
    uint32_t cat_cap = 0u;
    attr_cat_hint_t *hints = NULL;
    size_t hint_count = 0u;
    size_t hint_cap = 0u;
    nmo_status_t st = NMO_OK;

    for (const eng_module_t *mod;
         st == NMO_OK && (mod = eng_export_module_iter_next(&mod_it)) != NULL;) {
        nmo_attributemanager_state_t src_state = {0};
        st = nmo_document_attribute_types(mod->document, scratch, &src_state);
        if (st != NMO_OK) {
            break;
        }

        for (uint32_t c = 0u; c < src_state.category_count; ++c) {
            const nmo_attribute_category_t *sc = &src_state.categories[c];
            if (!sc->present || sc->name == NULL) {
                continue;
            }
            if (add_or_find_attr_category(
                    scratch, &cats, &cat_count, &cat_cap, sc->name, sc->flags) < 0) {
                st = NMO_ERR_NOMEM;
                break;
            }
        }
        for (uint32_t a = 0u; a < src_state.attribute_count && st == NMO_OK; ++a) {
            const nmo_attribute_descriptor_t *sa = &src_state.attributes[a];
            if (!sa->present || sa->name == NULL ||
                (sa->flags & CK_ATTRIBUT_DONOTSAVE) != 0u ||
                sa->category_index < 0 ||
                (uint32_t)sa->category_index >= src_state.category_count) {
                continue;
            }
            const nmo_attribute_category_t *sc = &src_state.categories[sa->category_index];
            if (!sc->present || sc->name == NULL) {
                continue;
            }
            int32_t merged_cat = add_or_find_attr_category(
                scratch, &cats, &cat_count, &cat_cap, sc->name, sc->flags);
            if (merged_cat < 0) {
                st = NMO_ERR_NOMEM;
                break;
            }
            if (hint_count >= hint_cap) {
                size_t new_cap = hint_cap != 0u ? hint_cap * 2u : 32u;
                if (!eng_storage_reserve(engine->host_allocator, (void **)&hints,
                                         &hint_cap, new_cap, sizeof(*hints))) {
                    st = NMO_ERR_NOMEM;
                    break;
                }
            }
            const char *name_copy = nmo_arena_strdup(scratch, sa->name);
            if (name_copy == NULL) {
                st = NMO_ERR_NOMEM;
                break;
            }
            hints[hint_count++] = (attr_cat_hint_t){
                .attr_name = name_copy,
                .param_guid = sa->parameter_type_guid,
                .cat_index = merged_cat,
            };
        }
    }

    eng_export_module_iter_dispose(&mod_it);
    if (st != NMO_OK) {
        eng_storage_free(engine->host_allocator, hints);
        return st;
    }
    *out_cats = cats;
    *out_cat_count = cat_count;
    *out_hints = hints;
    *out_hint_count = hint_count;
    return NMO_OK;
}

static nmo_status_t emit_attribute_manager(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder)
{
    size_t type_count = engine->attributes.types.count;
    if (type_count > (size_t)INT32_MAX) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    nmo_arena_t *scratch = nmo_arena_create(engine->host_allocator, 8192u);
    if (scratch == NULL) {
        return NMO_ERR_NOMEM;
    }

    nmo_attribute_category_t *cats = NULL;
    uint32_t cat_count = 0u;
    attr_cat_hint_t *hints = NULL;
    size_t hint_count = 0u;
    nmo_status_t st = collect_module_attr_categories(
        engine, scratch, &cats, &cat_count, &hints, &hint_count);

    size_t attr_bytes = 0u;
    nmo_attribute_descriptor_t *descs = NULL;
    if (st == NMO_OK && type_count > 0u) {
        if (!nmo_safe_mul_size(type_count, sizeof(*descs), &attr_bytes)) {
            st = NMO_ERR_LIMIT_EXCEEDED;
        } else {
            descs = (nmo_attribute_descriptor_t *)nmo_arena_alloc(
                scratch, attr_bytes, _Alignof(nmo_attribute_descriptor_t));
            if (descs == NULL) {
                st = NMO_ERR_NOMEM;
            }
        }
    }

    if (st == NMO_OK && (type_count > 0u || cat_count > 0u)) {
        if (descs != NULL) memset(descs, 0, attr_bytes);
        const eng_attribute_type_t *types =
            NMO_ARRAY_DATA(eng_attribute_type_t, &engine->attributes.types);
        for (size_t i = 0u; i < type_count; ++i) {
            const eng_attribute_type_t *at = &types[i];
            if (!at->present || (at->flags & CK_ATTRIBUT_DONOTSAVE) != 0u) {
                descs[i].present = false;
                continue;
            }
            const char *name = at->name != NULL ? at->name : "";
            int32_t cat_idx = -1;
            for (size_t h = 0u; h < hint_count; ++h) {
                if (hints[h].attr_name != NULL &&
                    strcmp(hints[h].attr_name, name) == 0 &&
                    nmo_guid_equals(hints[h].param_guid, at->parameter_type)) {
                    cat_idx = hints[h].cat_index;
                    break;
                }
            }
            descs[i] = (nmo_attribute_descriptor_t){
                .name = name,
                .parameter_type_guid = at->parameter_type,
                .category_index = cat_idx,
                .compatible_class_id = at->compatible_class_id,
                .flags = at->flags,
                .present = true,
            };
        }

        nmo_attributemanager_state_t am_state = {
            .category_count = cat_count,
            .categories = cats,
            .attribute_count = (uint32_t)type_count,
            .attributes = descs,
        };
        st = nmo_document_builder_add_manager_state(
            builder, NMO_MANAGER_GUID_ATTRIBUTE, &am_state, 0u,
            NMO_DOCUMENT_BUILD_MANAGER_REPLACE);
    }

    eng_storage_free(engine->host_allocator, hints);
    nmo_arena_destroy(scratch);
    return st;
}

static nmo_status_t emit_message_manager(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder)
{
    size_t count = engine->messages.names.count;
    if (count == 0u) {
        return NMO_OK;
    }
    if (count > (size_t)INT32_MAX) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }

    size_t names_bytes = 0u;
    if (!nmo_safe_mul_size(count, sizeof(const char *), &names_bytes)) {
        return NMO_ERR_LIMIT_EXCEEDED;
    }
    const char **names = (const char **)eng_storage_alloc(engine->host_allocator, names_bytes);
    if (names == NULL) {
        return NMO_ERR_NOMEM;
    }
    char *const *src_names = NMO_ARRAY_DATA(char *, &engine->messages.names);
    for (size_t i = 0u; i < count; ++i) {
        names[i] = src_names[i] != NULL ? src_names[i] : "";
    }

    const nmo_messagemanager_state_t mm_state = {
        .message_type_count = (uint32_t)count,
        .message_type_names = names,
    };
    nmo_status_t st = nmo_document_builder_add_manager_state(
        builder, NMO_MANAGER_GUID_MESSAGE, &mm_state, 0u,
        NMO_DOCUMENT_BUILD_MANAGER_REPLACE);
    eng_storage_free(engine->host_allocator, (void *)names);
    return st;
}

static nmo_status_t emit_behavior_manager(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder)
{
    bool should_emit = engine->iteration_budget_override ||
                       engine->options.max_iterations != NMO_ENGINE_DEFAULT_MAX_ITERATIONS;
    if (!should_emit) {
        eng_export_module_iter_t mod_it;
        if (!eng_export_module_iter_init(engine, &mod_it)) {
            return NMO_ERR_NOMEM;
        }
        for (const eng_module_t *mod; (mod = eng_export_module_iter_next(&mod_it)) != NULL;) {
            const nmo_file_state_t *fstate = nmo_document_get_file_state(mod->document);
            if (fstate == NULL) {
                continue;
            }
            for (uint32_t i = 0u; i < fstate->manager_data_count; ++i) {
                if (nmo_guid_equals(fstate->manager_data[i].guid, NMO_MANAGER_GUID_BEHAVIOR)) {
                    should_emit = true;
                    break;
                }
            }
            if (should_emit) {
                break;
            }
        }
        eng_export_module_iter_dispose(&mod_it);
    }
    if (!should_emit) {
        return NMO_OK;
    }

    const nmo_behaviormanager_state_t bm_state = {
        .max_iterations = engine->options.max_iterations,
    };
    return nmo_document_builder_add_manager_state(
        builder, NMO_MANAGER_GUID_BEHAVIOR, &bm_state, 0u,
        NMO_DOCUMENT_BUILD_MANAGER_REPLACE);
}

static nmo_status_t emit_time_manager(const nmo_engine_t *engine, nmo_document_builder_t *builder)
{
    const nmo_engine_time_settings_t *time = &engine->time_settings;
    const nmo_timemanager_state_t settings = {
        .frame_rate = time->frame_rate_limit,
        .behavior_rate = time->behavior_rate_limit,
        .max_delta_rate = time->max_delta > 0 ? 1000.0f / time->max_delta : 0,
        .time_scale = time->time_scale,
        .limit_options = time->limit_options,
        .min_delta = time->min_delta,
        .has_min_delta = true,
    };
    nmo_arena_t *scratch = nmo_arena_create(engine->host_allocator, 4096u);
    if (scratch == NULL) return NMO_ERR_NOMEM;
    nmo_chunk_t *chunk = NULL;
    nmo_status_t st = nmo_document_builder_begin_manager_chunk(builder, scratch, &chunk);
    if (st == NMO_OK) {
        chunk->class_id = NMO_CID_OBJECT;
        chunk->chunk_class_id = NMO_CID_OBJECT;
        st = nmo_timemanager_write(chunk, &settings);
    }
    if (st == NMO_OK) {
        nmo_chunk_close(chunk);
        st = nmo_document_builder_add_manager_chunk(
            builder, NMO_MANAGER_GUID_TIME, chunk, 0u, NMO_DOCUMENT_BUILD_MANAGER_REPLACE,
            NMO_DOCUMENT_BUILD_CHUNK_SELF_CONTAINED, NULL);
    }
    nmo_arena_destroy(scratch);
    return st;
}

nmo_status_t eng_export_emit_authoritative_managers(
    const nmo_engine_t *engine,
    nmo_document_builder_t *builder, bool has_level)
{
    if (engine == NULL || builder == NULL) {
        return NMO_ERR_INVALID_ARGUMENT;
    }
    nmo_status_t st = emit_attribute_manager(engine, builder);
    if (st != NMO_OK) {
        return st;
    }
    st = emit_message_manager(engine, builder);
    if (st != NMO_OK) {
        return st;
    }
    NMO_RETURN_IF_ERROR(emit_behavior_manager(engine, builder));
    return has_level ? emit_time_manager(engine, builder) : NMO_OK;
}
