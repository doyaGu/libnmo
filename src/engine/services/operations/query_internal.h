/**
 * @file query_internal.h
 * @brief Shared operation constants, inline helpers, and query declarations.
 */

#ifndef ENG_SERVICES_OPERATIONS_QUERY_INTERNAL_H
#define ENG_SERVICES_OPERATIONS_QUERY_INTERNAL_H

#include "operations_internal.h"
#include "../../objects/entity2d/entity2d.h"
#include "../../objects/material/material.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/sprite3d/sprite3d.h"
#include "../../objects/texture/texture.h"
#include "../../render/context/context.h"
#include "../../render/view/view.h"
#include "../../render/lighting/lighting.h"
#include "../../render/visibility/visibility.h"
#include "../../motion/animation/animation.h"
#include "../../motion/animation/animation_character.h"
#include "../../motion/grid/grid.h"
#include "../../io/audio/audio.h"
#include "../../io/audio/audio_midi.h"
#include "../../io/input/input.h"
#include "../../kernel/entity3d/curve.h"

#include "engine/nmo_engine_render.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/builtin/nmo_camera_schemas.h"
#include "object/builtin/nmo_curve_schemas.h"
#include "object/builtin/nmo_light_schemas.h"
#include "object/builtin/nmo_mesh_schemas.h"
#include "object/builtin/nmo_sound_schemas.h"
#include "object/builtin/nmo_sprite_schemas.h"
#include "object/builtin/nmo_spritetext_schemas.h"
#include "object/builtin/nmo_targetlight_schemas.h"
#include "object/nmo_class_ids.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_ref.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"
#include "type/nmo_type_query.h"
#include "type/nmo_type_system.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define OP_GET_RADIUS NMO_GUID_INIT(0x0ae164ff, 0x3a735fe9)
#define OP_GET_RANGE NMO_GUID_INIT(0x0d2929e5, 0x66f121de)
#define OP_GET_COLOR NMO_GUID_INIT(0x75445df6, 0x3570366b)
#define OP_GET_FOV NMO_GUID_INIT(0x55ba1216, 0x1c255f06)
#define OP_GET_NEAR_CLIP NMO_GUID_INIT(0x12baaf11, 0x2cd5cc09)
#define OP_GET_FAR_CLIP NMO_GUID_INIT(0x15b5fa12, 0xca255f92)
#define OP_GET_ORTHOGRAPHIC_ZOOM NMO_GUID_INIT(0x55ba9574, 0x13469f06)
#define OP_GET_ASPECT_RATIO NMO_GUID_INIT(0x7370134f, 0x004621c6)
#define OP_GET_TARGET NMO_GUID_INIT(0x4e3309de, 0x5de92367)
#define OP_GET_WIDTH NMO_GUID_INIT(0x5a4e13fe, 0x628b7ca2)
#define OP_GET_HEIGHT NMO_GUID_INIT(0x37f9040e, 0x52c05c4e)
#define OP_GET_SLOT_COUNT NMO_GUID_INIT(0x05841a08, 0x3adc7b84)
#define OP_GET_SIZE NMO_GUID_INIT(0x54f52b51, 0x564c4812)
#define OP_GET_GEOMETRIC_CENTER NMO_GUID_INIT(0x6a8c4838, 0x7b026566)
#define OP_GET_HIERARCHICAL_BOX NMO_GUID_INIT(0x31a764af, 0x305e5165)
#define OP_GET_VIEW_RECT NMO_GUID_INIT(0x2a143038, 0x03d126b9)
#define OP_GET_SCREEN_ORIGIN NMO_GUID_INIT(0x2225467a, 0x295e223c)
#define OP_GET_TEXT NMO_GUID_INIT(0x764e2b8b, 0x6b430baf)
#define OP_GET_TEXTURE NMO_GUID_INIT(0x0f9e4f74, 0x0d14175e)
#define OP_GET_VERTEX_COUNT NMO_GUID_INIT(0x7a140f0b, 0x583817f9)
#define OP_GET_FACE_COUNT NMO_GUID_INIT(0x011174f4, 0x42985acb)
#define OP_GET_PM_VERTICES NMO_GUID_INIT(0x011244f4, 0x42985acb)
#define OP_GET_MATERIAL_COUNT NMO_GUID_INIT(0x153768e3, 0x5f576a09)
#define OP_GET_CHANNEL_COUNT NMO_GUID_INIT(0x3db9075c, 0x7718126f)
#define OP_GET_CHANNEL_BY_MATERIAL NMO_GUID_INIT(0x73f70725, 0x39247024)
#define OP_GET_VERTEX_POSITION NMO_GUID_INIT(0x38fa7eba, 0x06cb3ff2)
#define OP_GET_VERTEX_NORMAL NMO_GUID_INIT(0x3abb7401, 0x60923471)
#define OP_GET_VERTEX_UVS NMO_GUID_INIT(0x6ad14794, 0x24c068fd)
#define OP_GET_VERTEX_COLOR NMO_GUID_INIT(0x451764e4, 0x7ded068d)
#define OP_GET_VERTEX_SPECULAR NMO_GUID_INIT(0x06a76830, 0x4f9a7603)
#define OP_GET_VERTEX_WEIGHT NMO_GUID_INIT(0x3e151dbc, 0x4b1036b2)
#define OP_GET_FACE_NORMAL NMO_GUID_INIT(0x584e0516, 0x04ae72ad)
#define OP_GET_FACE_VERTEX NMO_GUID_INIT(0x1e0613be, 0x7c6004b0)
#define OP_GET_FACE_MATERIAL NMO_GUID_INIT(0x38851eb5, 0x1848668b)
#define OP_GET_MESH_LIST NMO_GUID_INIT(0x7ef97c3d, 0x74453060)
#define OP_IS_DERIVED_FROM NMO_GUID_INIT(0x6ab94f5a, 0x1a6376a9)
#define OP_DYNAMIC_CAST NMO_GUID_INIT(0x39697e76, 0x538376ec)
#define OP_IS_COLLISION NMO_GUID_INIT(0x66ae6c61, 0x038658e8)
#define OP_IS_IN NMO_GUID_INIT(0x540e1450, 0x593f1692)
#define OP_IS_VISIBLE NMO_GUID_INIT(0x0a547387, 0x410851af)
#define OP_IS_ACTIVE NMO_GUID_INIT(0x2f6e7455, 0x5fb82ac8)
#define OP_IS_CONTENT_EQUAL NMO_GUID_INIT(0x3dda41e5, 0x036c6833)
#define OP_GET_GROUP_TYPE NMO_GUID_INIT(0x429c3ff2, 0x0e4a4938)
#define OP_GET_CURVE_POSITION NMO_GUID_INIT(0x61323b67, 0x3a282f1c)
#define OP_GET_CURVE_TANGENT NMO_GUID_INIT(0x54ba6299, 0x51bf236d)
#define OP_GET_IN_TANGENT NMO_GUID_INIT(0x19016e82, 0x13ea0f10)
#define OP_GET_OUT_TANGENT NMO_GUID_INIT(0xabc16e82, 0x73ef6952)
#define OP_GET_CURVE_POINT NMO_GUID_INIT(0x4e9426c2, 0x04e50e5f)
#define OP_GET_CHARACTER NMO_GUID_INIT(0x07fd40be, 0x375c1ccf)
#define OP_GET_ROOT NMO_GUID_INIT(0x28ee420c, 0x5ad223e7)
#define OP_GET_BODYPART NMO_GUID_INIT(0x513666b8, 0x24fb34cf)
#define OP_GET_BODYPARTS NMO_GUID_INIT(0x5a605a7f, 0x2dc05974)
#define OP_IS_BODY_PART_OF NMO_GUID_INIT(0x4e084898, 0x52e37010)
#define OP_GET_ANIMATION NMO_GUID_INIT(0x1e705297, 0x352407b6)
#define OP_GET_ANIMATION_COUNT NMO_GUID_INIT(0x1e705297, 0x352407aa)
#define OP_GET_REFERENCE_PLACE NMO_GUID_INIT(0x6b603781, 0x47607025)
#define OP_GET_PORTALS NMO_GUID_INIT(0x38bc419a, 0x7fff0707)
#define OP_PICK_OBJECT NMO_GUID_INIT(0x028e497b, 0x3db86786)
#define OP_GET_SOUND_FILE_NAME NMO_GUID_INIT(0x49e832a5, 0x58e8612c)
#define OP_GET_SAMPLING_RATE NMO_GUID_INIT(0x4b600ce3, 0xf0526471)
#define OP_IS_LOOPING NMO_GUID_INIT(0x1b584b4d, 0x7db27422)
#define OP_IS_STREAMING NMO_GUID_INIT(0x5ac136be, 0x6fd04a75)
#define OP_IS_PLAYING NMO_GUID_INIT(0x026d192c, 0x1dab270e)
#define OP_IS_PAUSED NMO_GUID_INIT(0x11483b48, 0x60642931)
#define OP_GET_GAIN NMO_GUID_INIT(0x144c1161, 0x0ab87cb4)
#define OP_GET_PITCH NMO_GUID_INIT(0x383b2c54, 0x5bff28cb)
#define OP_GET_PAN NMO_GUID_INIT(0x40f22eae, 0x75d53da0)
#define OP_GET_RELATIVE_POSITION NMO_GUID_INIT(0x0d5b2865, 0x4d5f7df7)
#define OP_GET_RELATIVE_DIRECTION NMO_GUID_INIT(0x54cc3c64, 0x55bf239c)
#define OP_GET_CONE NMO_GUID_INIT(0x2da46f8f, 0x33643c47)
#define OP_GET_MIN_MAX NMO_GUID_INIT(0x3de17f0e, 0x5a1c1fe3)
#define OP_GET_VELOCITY NMO_GUID_INIT(0x339f17a4, 0x6c925668)
#define OP_GET_PLAYED_TIME NMO_GUID_INIT(0x33a2705a, 0x3cf97c32)
#define OP_GET_MOUSE_POSITION NMO_GUID_INIT(0x06ea0201, 0x680e3a62)
#define OP_GET_MOUSE_X NMO_GUID_INIT(0x53c51abe, 0x0eba68de)
#define OP_GET_MOUSE_Y NMO_GUID_INIT(0x27af3c9f, 0x0dbc4eb3)

#define OP_IS_NOTE_ACTIVE NMO_GUID_INIT(0x25d70112, 0x683835b8)
#define OP_GET_LAYER_BY_NAME NMO_GUID_INIT(0x470c4e6c, 0x144748b6)
#define OP_GET_PARENT_Q NMO_GUID_INIT(0x5bf9718f, 0x030b698c)
#define OP_GET_DISTANCE_Q NMO_GUID_INIT(0x265c7d00, 0x5c8f1702)
#define OP_GET_LENGTH_Q NMO_GUID_INIT(0x556a69af, 0x076e3f09)
#define OP_GET_COUNT_Q NMO_GUID_INIT(0x44df6f61, 0x5f8f55c8)
#define OP_GET_CURRENT_Q NMO_GUID_INIT(0x6a5c5061, 0x5efe7428)
#define OP_GET_TYPE_Q NMO_GUID_INIT(0x35aa0ddb, 0x7a5e3335)
#define OP_GET_MATERIAL_Q NMO_GUID_INIT(0x6b8c78bd, 0x7b846d3c)
#define OP_GET_PLACE_Q NMO_GUID_INIT(0x1814113a, 0x5dc54c26)
#define OP_GET_BOUNDING_BOX_Q NMO_GUID_INIT(0x31a7649f, 0x305e5164)
#define OP_TRANSFORM_Q NMO_GUID_INIT(0x38865f64, 0x5ec70752)

#define CK_WAVESOUND_FILESTREAMED 0x00002000u


/* ---- Operands and results ---- */

static inline uint32_t param_u32(const nmo_engine_t *engine, const eng_param_t *param)
{
    uint32_t value = 0;
    if (param != NULL && eng_param_value(engine, param)->size >= sizeof(value)) {
        memcpy(&value, eng_param_value(engine, param)->data, sizeof(value));
    }
    return value;
}

static inline float param_float(const nmo_engine_t *engine, const eng_param_t *param)
{
    float value = 0.0f;
    if (param != NULL && eng_param_value(engine, param)->size >= sizeof(value)) {
        memcpy(&value, eng_param_value(engine, param)->data, sizeof(value));
    }
    return value;
}

static inline float param_component(const nmo_engine_t *engine, const eng_param_t *param, size_t index)
{
    float value = 0.0f;
    if (param != NULL && eng_param_value(engine, param)->size >= (index + 1u) * sizeof(float)) {
        memcpy(&value, eng_param_value(engine, param)->data + index * sizeof(float), sizeof(value));
    }
    return value;
}

static inline const char *param_string(const nmo_engine_t *engine, const eng_param_t *param)
{
    return param != NULL && eng_param_value(engine, param)->data != NULL && eng_param_value(engine, param)->size > 0 &&
                   memchr(eng_param_value(engine, param)->data, '\0', eng_param_value(engine, param)->size) != NULL
               ? (const char *)eng_param_value(engine, param)->data
               : NULL;
}

static inline nmo_status_t write_u32(nmo_engine_t *engine, eng_param_t *out, uint32_t value)
{
    return eng_param_write(engine, out, &value, sizeof(value));
}

static inline nmo_status_t write_float(nmo_engine_t *engine, eng_param_t *out, float value)
{
    return eng_param_write(engine, out, &value, sizeof(value));
}

static inline nmo_status_t write_floats(nmo_engine_t *engine, eng_param_t *out, const float *values,
                                 size_t count)
{
    return eng_param_write(engine, out, values, count * sizeof(float));
}

static inline nmo_status_t write_vector(nmo_engine_t *engine, eng_param_t *out, const eng_vector_t *v)
{
    const float values[3] = {v->x, v->y, v->z};
    return write_floats(engine, out, values, 3u);
}

/* A VxBbox: Max, then Min */
static inline nmo_status_t write_box(nmo_engine_t *engine, eng_param_t *out, const eng_vector_t *min,
                              const eng_vector_t *max)
{
    const float box[6] = {max->x, max->y, max->z, min->x, min->y, min->z};
    return write_floats(engine, out, box, 6u);
}

/* The IDs of a collection (XObjectArray) */
static inline nmo_status_t write_ids(nmo_engine_t *engine, eng_param_t *out, const uint32_t *ids,
                              size_t count)
{
    return eng_param_write(engine, out, ids, count * sizeof(uint32_t));
}

/* The state of class `class_id` of the object the operand names; NULL when it is not of it */
static inline const void *param_state(nmo_engine_t *engine, const eng_param_t *param, nmo_class_id_t class_id)
{
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, param);
    return id != 0 && (class_id & NMO_WORLD_REGISTERED_COMPONENT_BIT) == 0u
        ? nmo_world_get(engine->world, id, (nmo_component_id_t)class_id) : NULL;
}

/* The entity the operand names; -1 for none */
static inline int32_t param_entity(nmo_engine_t *engine, const eng_param_t *param)
{
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, param);
    return id != 0 ? eng_entity_index(engine, id) : -1;
}

static inline bool object_is_of_class(nmo_engine_t *engine, nmo_object_id_t id, int32_t class_id)
{
    const nmo_class_id_t class_of = id != 0 ? nmo_world_class(engine->world, id) : 0;
    return class_of > 0 && nmo_type_query_class_is_derived_from(engine->types,
                                                                 (nmo_class_id_t)class_of,
                                                                 (nmo_class_id_t)class_id);
}

/* The class the result type's objects are of (CKParameterManager::TypeToClassID) */
static inline int32_t result_class(const eng_param_t *out)
{
    if (out == NULL || out->type_desc == NULL) {
        return 0;
    }
    return out->type_desc->object_class_id != 0 ? (int32_t)out->type_desc->object_class_id
                                                : (int32_t)out->type_desc->class_id;
}

/* The render context's size: the engine's screen mode */
static inline const eng_screen_mode_t *screen_mode(const nmo_engine_t *engine)
{
    int32_t mode = eng_render_screen_mode(engine);
    return &eng_screen_modes[mode >= 0 && mode < ENG_SCREEN_MODE_COUNT ? mode : 0];
}


static inline nmo_object_id_t param_object_of_class(nmo_engine_t *engine, const eng_param_t *param,
                                             nmo_class_id_t class_id)
{
    return param_state(engine, param, class_id) != NULL ? (nmo_object_id_t)param_u32(engine, param) : 0;
}


nmo_status_t eng_qop_get_fov(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_orthographic_zoom(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_near_clip(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_far_clip(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_aspect_ratio(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_camera_target(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_light_target(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_light_range(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_light_color(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_texture(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_texture_width(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_texture_height(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_texture_slot_count(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_sprite_slot_count(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_2d_width(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_2d_height(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_2d_size(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_rect_size(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_rect_center(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_text(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_view_width(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_view_height(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_view_rect(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_screen_origin(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_is_derived_from(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_dynamic_cast(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_group_type(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_groups_equal(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_arrays_equal(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_curve_position(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_curve_tangent(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_in_tangent(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_out_tangent(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_curve_point(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_character(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_root(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_bodyparts(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_bodypart_named(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_is_bodypart_of(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_character_animations(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_character_animation_named(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_portals(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_portals_between(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_pick_ints(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_pick_2dvector(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_mouse_position(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_mouse_x(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_mouse_y(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_gain(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_pitch(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_pan(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_played_time(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_is_playing(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_is_paused(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_is_looping(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_sound_file_name(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_sampling_rate(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_is_streaming(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_relative_position(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_relative_direction(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_cone(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_min_max(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_velocity(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_parent_2d(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_distance_2d(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_curve_length(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_curve_count(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_curve_point_length(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_animation_length(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_sound_length(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_sound_distance(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_current_texture(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_current_sprite(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_type_beobject(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_material_sprite3d(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_place_portal(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_current_scene(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_current_level(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_render_extents(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_transform_to_screen(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_transform_from_screen(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_transform_rect_size(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_transform_rect_rect(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_get_layer_by_name(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);
nmo_status_t eng_qop_is_note_active(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2, eng_param_t *out);

#endif /* ENG_SERVICES_OPERATIONS_QUERY_INTERNAL_H */
