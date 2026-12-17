/* Shared TerraTools block test fixtures. */
#ifndef NMO_TEST_ENGINE_TT_FIXTURE_H
#define NMO_TEST_ENGINE_TT_FIXTURE_H

#include "engine_fixture.h"
#include "bb/nmo_bb_terratools.h"

#include "engine/nmo_engine_render.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_param_guids.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_behavior_schemas.h"
#include "object/builtin/nmo_targetcamera_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_group_schemas.h"
#include "object/builtin/nmo_material_schemas.h"
#include "object/builtin/nmo_parameter_schemas.h"
#include "object/builtin/nmo_parameterin_schemas.h"
#include "object/builtin/nmo_parameteroperation_schemas.h"
#include "object/builtin/nmo_sound_schemas.h"
#include "object/builtin/nmo_sprite3d_schemas.h"
#include "object/builtin/nmo_beobject_schemas.h"
#include "object/nmo_object_edit.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_ref.h"
#include "type/nmo_operations.h"
#include "../../src/engine/engine_internal.h"
#include "../../src/bb/terratools/toolbox/toolbox_manager.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define GUID_NOP NMO_GUID(0x302561c4, 0x0d282980)
#define GUID_READ_REGISTRY NMO_GUID(0x460044b5, 0x6e927b66)
#define GUID_TT_TIMER NMO_GUID(0x6ac67901, 0x7d2a6059)
#define GUID_PRELOAD_TEXTURES NMO_GUID(0x416b4f0e, 0x192d339a)
#define GUID_EXIT_TO_SYSTEM NMO_GUID(0x5bc50af4, 0x41e92536)

/* The files the engine loads, from the scratch directory */
static inline const char *resolve_scratch(void *user_data, const char *name)
{
    static char path[512];
    (void)user_data;
    int length = snprintf(path, sizeof(path), "%s/%s", NMO_TEST_SCRATCH_DIR, name);
    return length > 0 && (size_t)length < sizeof(path) ? path : NULL;
}

static inline void input_text(engine_fixture_t *f, nmo_object_id_t pin, const char *text)
{
    fixture_input_value(f, pin, text, strlen(text) + 1u);
}

static inline int32_t cell_int(engine_fixture_t *f, nmo_object_id_t array, int32_t row, int32_t column)
{
    nmo_engine_cell_t cell;
    return nmo_engine_array_get_cell(f->engine, array, row, column, &cell) == NMO_OK
               ? (int32_t)cell.value
               : -1;
}

/* A host writer keeping what was written */
typedef struct written {
    char name[64];
    unsigned char data[512];
    size_t size;
    int count;
} written_t;

static inline nmo_status_t keep_written(void *user_data, const char *name, const void *data, size_t size)
{
    written_t *w = (written_t *)user_data;
    if (size > sizeof(w->data) || strlen(name) >= sizeof(w->name)) {
        return NMO_ERR_BUFFER_OVERRUN;
    }
    memcpy(w->name, name, strlen(name) + 1u);
    memcpy(w->data, data, size);
    w->size = size;
    w->count++;
    return NMO_OK;
}

/* A block run from the script's start */
static inline nmo_object_id_t started_block(engine_fixture_t *f, nmo_guid_t guid, const char *name)
{
    nmo_object_id_t block = fixture_block(f, guid, name);
    if (block != 0) {
        fixture_link(f, f->script_in, BLOCK_IN(f, block, 0), 0);
    }
    return block;
}

/* The block's local parameter `pos`, settings included in declaration order */
static inline nmo_object_id_t local_of(engine_fixture_t *f, nmo_object_id_t block, size_t pos)
{
    const nmo_behavior_state_t *state = (const nmo_behavior_state_t *)fixture_state(f, block);
    return state != NULL && pos < state->local_parameters.count
               ? nmo_behavior_ref_array_get_id(&state->local_parameters, pos)
               : 0;
}

/* Two NOPs on a block's outputs 0 and 1 */
static inline void watch_outputs(engine_fixture_t *f, nmo_object_id_t block, nmo_object_id_t out[2])
{
    for (size_t k = 0; k < 2; k++) {
        out[k] = fixture_block(f, GUID_NOP, "Output");
        fixture_link(f, BLOCK_OUT(f, block, k), BLOCK_IN(f, out[k], 0), 0);
    }
}

#endif
