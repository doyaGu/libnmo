/**
 * @file operations.c
 * @brief Parameter operations the engine runs itself: on strings and on objects.
 *
 * The operation registry computes values of a fixed size. The operations of
 * the Parameter Operations plugin that make strings, or need the objects the
 * engine runs, are here, by the functions the plugin registers for them
 * (CKStringAddStringString, CKStringSetGeneric, CKGenericSetString,
 * CKStringGetNameObject, CKIntGetTypeObject, CKObjectGetObjectByNameString,
 * CKIntGetScriptCountBeObject, CKScriptGetScriptBeObjectInt and ...String,
 * CKIntGetRowCountDataArray, CKIntGetColumnCountDataArray, CKIntGetCountGroup,
 * CKMeshGetCurrent3dEntity), and the ones on 3D entities, which read the
 * engine's matrices (CKVectorGetPosition3dEntity3dEntity and the others).
 * The registry has no conversions, so the plugin's between numbers and
 * vectors are here too (CKIntSetFloat and the others), and it has no vector
 * components either (CKFloatGetXEuler and the others).
 * Per Second reads the engine's clock and Random its random sequence
 * (CKFloatPerSecondFloat, CKFloatRandomFloatFloat and the others), so they
 * are here as well.
 * The engine looks an operation up in this table and in the registry
 * together, as CK looks one up (see eng_operation_find()).
 */

#include "operations_internal.h"
#include "../../objects/entity2d/entity2d.h"
#include "../../objects/material/material.h"
#include "../../objects/mesh/mesh.h"
#include "../../objects/sprite3d/sprite3d.h"
#include "../../render/view/view.h"
#include "../../render/visibility/visibility.h"
#include "../../render/lighting/lighting.h"
#include "../../motion/animation/animation.h"
#include "../../motion/animation/animation_character.h"
#include "type/nmo_scalar_words.h"
#include "type/nmo_parameter_math.h"

#include "engine/nmo_engine_render.h"
#include "format/nmo_object.h"
#include "object/builtin/nmo_2dentity_schemas.h"
#include "object/builtin/nmo_3dentity_schemas.h"
#include "object/nmo_object_enum_defs.h"
#include "object/nmo_ref.h"
#include "type/nmo_type_query.h"
#include "type/nmo_object_guids.h"
#include "type/nmo_operations.h"
#include "type/nmo_param_guids.h"
#include "type/nmo_type_guids.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define OP_ADDITION NMO_GUID_INIT(0x33cc6b49, 0x3589282b)
#define OP_CONVERT NMO_GUID_INIT(0x428009b4, 0x1caa5c78)
#define OP_GET_NAME NMO_GUID_INIT(0x5939156e, 0x62ab3472)
#define OP_GET_TYPE NMO_GUID_INIT(0x35aa0ddb, 0x7a5e3335)
#define OP_GET_OBJECT_BY_NAME NMO_GUID_INIT(0x599203f6, 0x23b06096)
#define OP_GET_SCRIPT_COUNT NMO_GUID_INIT(0x551c20ba, 0x20da6d50)
#define OP_GET_SCRIPT NMO_GUID_INIT(0x250020d4, 0x10d51b91)
#define OP_GET_LENGTH NMO_GUID_INIT(0x556a69af, 0x076e3f09)
#define OP_CONTAIN_STRING NMO_GUID_INIT(0x5e866012, 0x5860306d)
#define OP_EQUAL NMO_GUID_INIT(0x6c62476b, 0x7a922973)
#define OP_GET_COUNT NMO_GUID_INIT(0x44df6f61, 0x5f8f55c8)
#define OP_GET_ROW_COUNT NMO_GUID_INIT(0xfb556b23, 0x69b22a75)
#define OP_GET_COLUMN_COUNT NMO_GUID_INIT(0x2b554b23, 0x69b22a72)
#define OP_GET_CURRENT NMO_GUID_INIT(0x6a5c5061, 0x5efe7428)
#define OP_GET_X NMO_GUID_INIT(0x12926657, 0x6228322e)
#define OP_GET_Y NMO_GUID_INIT(0x389f72bd, 0x7aef3482)
#define OP_GET_Z NMO_GUID_INIT(0x093d5158, 0x53ef47a0)
#define OP_GET_PARENT NMO_GUID_INIT(0x5bf9718f, 0x030b698c)
#define OP_GET_CHILDREN NMO_GUID_INIT(0x0dd635d5, 0x47e62a28)
#define OP_GET_DISTANCE NMO_GUID_INIT(0x265c7d00, 0x5c8f1702)
#define OP_GET_WORLD_MATRIX NMO_GUID_INIT(0x472851ba, 0x5ccc2831)
#define OP_GET_LOCAL_MATRIX NMO_GUID_INIT(0x14a024c7, 0x050d4228)
#define OP_GET_BOUNDING_BOX NMO_GUID_INIT(0x31a7649f, 0x305e5164)
#define OP_GET_MATERIAL NMO_GUID_INIT(0x6b8c78bd, 0x7b846d3c)
#define OP_GET_MATERIAL_LIST NMO_GUID_INIT(0x765f7aa3, 0x33d679b2)
#define OP_GET_ELEMENT NMO_GUID_INIT(0x660f5c52, 0x0adf7be9)
#define OP_GET_DIFFUSE NMO_GUID_INIT(0x0f9e20cc, 0x6ea10a47)
#define OP_GET_AMBIENT NMO_GUID_INIT(0x62280787, 0x1e5a3cb9)
#define OP_GET_SPECULAR NMO_GUID_INIT(0x5c7d536d, 0x439e65e3)
#define OP_GET_SPECULAR_POWER NMO_GUID_INIT(0x1ddb48ef, 0x0adb4eae)
#define OP_GET_EMISSIVE NMO_GUID_INIT(0x13684596, 0x0ab57f34)
#define OP_GET_POSITION NMO_GUID_INIT(0x4bc87aea, 0x6b5b643e)
#define OP_GET_EULER_ANGLES NMO_GUID_INIT(0x4faa099f, 0x2dcc48a5)
#define OP_GET_DIR NMO_GUID_INIT(0x48c20ded, 0xfed12252)
#define OP_GET_UP NMO_GUID_INIT(0x48c20ded, 0xfed12457)
#define OP_GET_RIGHT NMO_GUID_INIT(0x48c20ded, 0xf15a5781)
#define OP_GET_SCALE NMO_GUID_INIT(0x25991e7e, 0x32cc55e7)
#define OP_IS_CHILD_OF NMO_GUID_INIT(0x08333942, 0x00973fd1)
#define OP_TRANSFORM NMO_GUID_INIT(0x38865f64, 0x5ec70752)
#define OP_TRANSFORM_VECTOR NMO_GUID_INIT(0x5fd15589, 0x6652037f)
#define OP_INVERSE_TRANSFORM NMO_GUID_INIT(0x09ae53f3, 0x0dc769d6)
#define OP_INVERSE_TRANSFORM_VECTOR NMO_GUID_INIT(0x72213b67, 0x52fb2b56)
#define OP_MIN NMO_GUID_INIT(0x6EA214CB, 0x43BE6B56)
#define OP_PER_SECOND NMO_GUID_INIT(0x68ec3c11, 0x41f36a69)
#define OP_RANDOM NMO_GUID_INIT(0x3dcb6039, 0x7b744e45)
#define OP_MAX NMO_GUID_INIT(0x7C2E01A8, 0x6E702206)


static const char *param_string(const nmo_engine_t *engine, const eng_param_t *param)
{
    return param != NULL && eng_param_value(engine, param)->data != NULL && eng_param_value(engine, param)->size > 0 &&
                   memchr(eng_param_value(engine, param)->data, '\0', eng_param_value(engine, param)->size) != NULL
               ? (const char *)eng_param_value(engine, param)->data
               : NULL;
}

static uint32_t param_u32(const nmo_engine_t *engine, const eng_param_t *param)
{
    uint32_t value = 0;
    if (param != NULL && eng_param_value(engine, param)->size >= sizeof(value)) {
        memcpy(&value, eng_param_value(engine, param)->data, sizeof(value));
    }
    return value;
}

static nmo_status_t write_u32(nmo_engine_t *engine, eng_param_t *out, uint32_t value)
{
    return eng_param_write(engine, out, &value, sizeof(value));
}

static nmo_status_t write_string(nmo_engine_t *engine, eng_param_t *out, const char *text)
{
    return eng_param_write(engine, out, text, strlen(text) + 1u);
}

/* CKStringAddStringString: the first string, then the second. */
static nmo_status_t op_string_add(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                  eng_param_t *out)
{
    const char *a = param_string(engine, src1), *b = param_string(engine, src2);
    a = a != NULL ? a : "";
    b = b != NULL ? b : "";
    size_t la = strlen(a), lb = strlen(b);
    char *joined = (char *)eng_storage_alloc(engine->host_allocator, la + lb + 1u);
    if (joined == NULL) {
        return NMO_ERR_NOMEM;
    }
    memcpy(joined, a, la);
    memcpy(joined + la, b, lb + 1u);
    nmo_status_t status = eng_param_write(engine, out, joined, la + lb + 1u);
    eng_storage_free(engine->host_allocator, joined);
    return status;
}

/* CKStringSetGeneric: a value as text (GetStringValue). */
static nmo_status_t op_string_from(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src2;
    char *text = eng_param_text(engine, src1);
    nmo_status_t status = write_string(engine, out, text != NULL ? text : "");
    eng_storage_free(engine->host_allocator, text);
    return status;
}

/* CKGenericSetString: a value read from text (SetStringValue). */
static nmo_status_t op_from_string(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src2;
    const char *text = param_string(engine, src1);
    return text != NULL ? eng_param_set_text(engine, out, text) : NMO_OK;
}

/* CKIntGetLengthString: strlen, 0 without a string. */
static nmo_status_t op_get_length(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                  eng_param_t *out)
{
    (void)src2;
    const char *text = param_string(engine, src1);
    return write_u32(engine, out, text != NULL ? (uint32_t)strlen(text) : 0u);
}

/* CKBoolContainStringString: whether the second string is in the first. */
static nmo_status_t op_contain_string(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    const char *a = param_string(engine, src1), *b = param_string(engine, src2);
    return write_u32(engine, out, a != NULL && b != NULL && strstr(a, b) != NULL ? 1u : 0u);
}

/* CKBoolEqualStringString: equal strings, both there. */
static nmo_status_t op_string_equal(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    const char *a = param_string(engine, src1), *b = param_string(engine, src2);
    return write_u32(engine, out, a != NULL && b != NULL && strcmp(a, b) == 0 ? 1u : 0u);
}

/* CKStringGetNameObject: the object's name, "" without one. */
static nmo_status_t op_get_name(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                eng_param_t *out)
{
    (void)src2;
    const char *name = nmo_engine_object_name(engine, (nmo_object_id_t)param_u32(engine, src1));
    return write_string(engine, out, name != NULL ? name : "");
}

/* CKIntGetTypeObject: the object's class, written only for an object there is. */
static nmo_status_t op_get_type(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                eng_param_t *out)
{
    (void)src2;
    nmo_class_id_t class_id = nmo_world_class(engine->world, (nmo_object_id_t)param_u32(engine, src1));
    return class_id != 0 ? write_u32(engine, out, (uint32_t)class_id) : NMO_OK;
}

/* CKObjectGetObjectByNameString: the first object of that name of the output's class. */
static nmo_status_t op_get_object_by_name(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const char *name = param_string(engine, src1);
    uint32_t class_id = out->type_desc != NULL ? out->type_desc->object_class_id : 0u;
    return write_u32(engine, out, name != NULL ? (uint32_t)eng_object_named(engine, name, class_id)
                                               : 0u);
}

/* The engine's scripts of a behavioral object; NULL when it has none. */
static const eng_object_t *script_owner(nmo_engine_t *engine, nmo_object_id_t id)
{
    return eng_beobject_find(engine, id);
}

static nmo_object_id_t owner_script(nmo_engine_t *engine, const eng_object_t *owner, uint32_t index)
{
    int32_t node = *eng_index(engine, owner->first_script + index);
    return NMO_ARRAY_DATA(eng_node_t, &engine->nodes)[node].id;
}

/* CKIntGetScriptCountBeObject: written only for an object there is. */
static nmo_status_t op_get_script_count(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    if (!nmo_world_has(engine->world, id)) {
        return NMO_OK;
    }
    const eng_object_t *owner = script_owner(engine, id);
    return write_u32(engine, out, owner != NULL ? owner->script_count : 0u);
}

/* CKScriptGetScriptBeObjectInt: the script at an index, 0 for none. */
static nmo_status_t op_get_script_index(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    if (!nmo_world_has(engine->world, id)) {
        return NMO_OK;
    }
    const eng_object_t *owner = script_owner(engine, id);
    int32_t index = (int32_t)param_u32(engine, src2);
    nmo_object_id_t script = owner != NULL && index >= 0 && (uint32_t)index < owner->script_count
                                 ? owner_script(engine, owner, (uint32_t)index)
                                 : 0u;
    return write_u32(engine, out, (uint32_t)script);
}

/* CKScriptGetScriptBeObjectString: the first script whose name contains the text. */
static nmo_status_t op_get_script_named(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    const eng_object_t *owner = script_owner(engine, (nmo_object_id_t)param_u32(engine, src1));
    const char *search = param_string(engine, src2);
    for (uint32_t i = 0; owner != NULL && search != NULL && i < owner->script_count; i++) {
        nmo_object_id_t script = owner_script(engine, owner, i);
        const char *name = nmo_engine_object_name(engine, script);
        if (name != NULL && strstr(name, search) != NULL) {
            return write_u32(engine, out, (uint32_t)script);
        }
    }
    return NMO_OK;
}

/* CKIntGetRowCountDataArray: written only for an array there is. */
static nmo_status_t op_get_row_count(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    return eng_find_array(engine, id) != NULL
               ? write_u32(engine, out, (uint32_t)nmo_engine_array_row_count(engine, id))
               : NMO_OK;
}

/* CKIntGetColumnCountDataArray: written only for an array there is. */
static nmo_status_t op_get_column_count(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    return eng_find_array(engine, id) != NULL
               ? write_u32(engine, out, (uint32_t)nmo_engine_array_column_count(engine, id))
               : NMO_OK;
}

/* CKIntGetCountGroup: written only for a group there is. */
static nmo_status_t op_get_group_count(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    int32_t count = nmo_engine_group_count(engine, (nmo_object_id_t)param_u32(engine, src1));
    return count >= 0 ? write_u32(engine, out, (uint32_t)count) : NMO_OK;
}

/* CKMeshGetCurrent3dEntity: the entity's current mesh, 0 for none. */
static nmo_status_t op_get_current_mesh(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                        eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t id = (nmo_object_id_t)param_u32(engine, src1);
    const nmo_3dentity_state_t *entity = nmo_world_get(engine->world, id, NMO_CID_3DENTITY);
    nmo_object_id_t mesh = entity != NULL ? nmo_ref_runtime_id(&entity->current_mesh) : 0u;
    return write_u32(engine, out, (uint32_t)mesh);
}

/* ============================================================================
 * Conversions between numbers and vectors
 * ============================================================================ */

static float param_float(const nmo_engine_t *engine, const eng_param_t *param)
{
    float value = 0.0f;
    if (param != NULL && eng_param_value(engine, param)->size >= sizeof(value)) {
        memcpy(&value, eng_param_value(engine, param)->data, sizeof(value));
    }
    return value;
}

static nmo_status_t write_floats(nmo_engine_t *engine, eng_param_t *out, const float *values,
                                 size_t count)
{
    return eng_param_write(engine, out, values, count * sizeof(float));
}

/* CKIntSetFloat: truncated */
static nmo_status_t op_int_from_float(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    (void)src2;
    return write_u32(engine, out, trunc_low_word(param_float(engine, src1)));
}

/* CKIntSetBool, CKBoolSetInt (the value is a whole int there) */
static nmo_status_t op_int_from_bool(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    return write_u32(engine, out, eng_param_bool_byte(engine, src1) ? 1u : 0u);
}

static nmo_status_t op_bool_from_int(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src2;
    return write_u32(engine, out, param_u32(engine, src1) != 0u ? 1u : 0u);
}

/* CKFloatSetInt, CKFloatSetBool */
static nmo_status_t op_float_from_int(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    (void)src2;
    float value = (float)(int32_t)param_u32(engine, src1);
    return write_floats(engine, out, &value, 1u);
}

static nmo_status_t op_float_from_bool(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    float value = eng_param_bool_byte(engine, src1) ? 1.0f : 0.0f;
    return write_floats(engine, out, &value, 1u);
}

/* CKBoolSetFloat */
static nmo_status_t op_bool_from_float(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    return write_u32(engine, out, param_float(engine, src1) != 0.0f ? 1u : 0u);
}

/* CK2dVectorSetFloat, CK2dVectorSetIntInt: x from the first, y from the second */
static nmo_status_t op_2dvector_from_floats(nmo_engine_t *engine, eng_param_t *src1,
                                            eng_param_t *src2, eng_param_t *out)
{
    const float xy[2] = {param_float(engine, src1), param_float(engine, src2)};
    return write_floats(engine, out, xy, 2u);
}

static nmo_status_t op_2dvector_from_ints(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    const float xy[2] = {(float)(int32_t)param_u32(engine, src1), (float)(int32_t)param_u32(engine, src2)};
    return write_floats(engine, out, xy, 2u);
}

/* The `index`th float of a vector parameter, 0 past its end */
static float param_component(const nmo_engine_t *engine, const eng_param_t *param, size_t index)
{
    float value = 0.0f;
    if (param != NULL && eng_param_value(engine, param)->size >= (index + 1u) * sizeof(float)) {
        memcpy(&value, eng_param_value(engine, param)->data + index * sizeof(float), sizeof(value));
    }
    return value;
}

/* CK2dVectorSetVector: x and y of the vector */
static nmo_status_t op_2dvector_from_vector(nmo_engine_t *engine, eng_param_t *src1,
                                            eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const float xy[2] = {param_component(engine, src1, 0), param_component(engine, src1, 1)};
    return write_floats(engine, out, xy, 2u);
}

/* CKVectorSetVector2DVector: x and y of the 2D vector, z of the vector */
static nmo_status_t op_vector_from_vector_2dvector(nmo_engine_t *engine, eng_param_t *src1,
                                                   eng_param_t *src2, eng_param_t *out)
{
    const float xyz[3] = {param_component(engine, src2, 0), param_component(engine, src2, 1),
                          param_component(engine, src1, 2)};
    return write_floats(engine, out, xyz, 3u);
}

/* ============================================================================
 * 3D entities
 * ============================================================================ */

/* The engine's entity an operand names; -1 for none. */
static int32_t op_entity(nmo_engine_t *engine, const eng_param_t *param)
{
    return eng_entity_index(engine, (nmo_object_id_t)param_u32(engine, param));
}

static nmo_status_t write_vector(nmo_engine_t *engine, eng_param_t *out, eng_vector_t v)
{
    const float xyz[3] = {v.x, v.y, v.z};
    return write_floats(engine, out, xyz, 3u);
}

static eng_vector_t param_vector(const nmo_engine_t *engine, const eng_param_t *param)
{
    eng_vector_t v = {param_component(engine, param, 0), param_component(engine, param, 1),
                      param_component(engine, param, 2)};
    return v;
}

/* CKVectorGetPosition3dEntity3dEntity: in the second entity's space given one. */
static nmo_status_t op_get_position(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    int32_t entity = op_entity(engine, src1);
    if (entity < 0) {
        return NMO_OK;
    }
    int32_t ref = src2 != NULL ? op_entity(engine, src2) : -1;
    return write_vector(engine, out, eng_entity_position(engine, entity, ref));
}

/*
 * CK2dVectorGetPosition2dEntity: the top left corner of the entity's
 * rectangle, as the file has it (the engine does not move 2D entities).
 */
static nmo_status_t op_get_position_2d(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                       eng_param_t *out)
{
    (void)src2;
    const nmo_2dentity_state_t *entity = nmo_world_get(engine->world, (nmo_object_id_t)param_u32(engine, src1), NMO_CID_2DENTITY);
    if (entity == NULL) {
        return NMO_OK;
    }
    const float xy[2] = {entity->rect.left, entity->rect.top};
    return write_floats(engine, out, xy, 2u);
}

/* CKFloatGetDistance3dEntity: between the world positions. */
static nmo_status_t op_get_distance(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    int32_t a = op_entity(engine, src1), b = op_entity(engine, src2);
    if (a < 0 || b < 0) {
        return NMO_OK;
    }
    eng_vector_t pa = eng_entity_position(engine, a, -1), pb = eng_entity_position(engine, b, -1);
    const float dx = pa.x - pb.x, dy = pa.y - pb.y, dz = pa.z - pb.z;
    const float distance = sqrtf(dx * dx + dy * dy + dz * dz);
    return write_floats(engine, out, &distance, 1u);
}

/* CKVectorGetDistance3dEntity3dEntity: the second's world position minus the first's. */
static nmo_status_t op_get_distance_vector(nmo_engine_t *engine, eng_param_t *src1,
                                           eng_param_t *src2, eng_param_t *out)
{
    int32_t a = op_entity(engine, src1), b = op_entity(engine, src2);
    if (a < 0 || b < 0) {
        return NMO_OK;
    }
    eng_vector_t pa = eng_entity_position(engine, a, -1), pb = eng_entity_position(engine, b, -1);
    eng_vector_t d = {pb.x - pa.x, pb.y - pa.y, pb.z - pa.z};
    return write_vector(engine, out, d);
}

/* CKFloatGetX3dEntity and its Y and Z: a world position's component. */
static nmo_status_t op_entity_component(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *out,
                                        int component)
{
    int32_t entity = op_entity(engine, src1);
    if (entity < 0) {
        return NMO_OK;
    }
    eng_vector_t p = eng_entity_position(engine, entity, -1);
    const float v = component == 0 ? p.x : component == 1 ? p.y : p.z;
    return write_floats(engine, out, &v, 1u);
}

static nmo_status_t op_get_x_entity(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    return op_entity_component(engine, src1, out, 0);
}

static nmo_status_t op_get_y_entity(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    return op_entity_component(engine, src1, out, 1);
}

static nmo_status_t op_get_z_entity(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    return op_entity_component(engine, src1, out, 2);
}

/* CKFloatGetXEuler (vectors, angles), CKFloatGetX2dVector, ... : a component. */
static nmo_status_t op_get_x(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                             eng_param_t *out)
{
    (void)src2;
    const float v = param_component(engine, src1, 0);
    return write_floats(engine, out, &v, 1u);
}

static nmo_status_t op_get_y(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                             eng_param_t *out)
{
    (void)src2;
    const float v = param_component(engine, src1, 1);
    return write_floats(engine, out, &v, 1u);
}

static nmo_status_t op_get_z(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                             eng_param_t *out)
{
    (void)src2;
    const float v = param_component(engine, src1, 2);
    return write_floats(engine, out, &v, 1u);
}

/* CKVectorGetScale: the local scale. */
static nmo_status_t op_get_scale(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                 eng_param_t *out)
{
    (void)src2;
    int32_t entity = op_entity(engine, src1);
    return entity >= 0 ? write_vector(engine, out, eng_entity_scale(engine, entity, true)) : NMO_OK;
}

/* CKVectorGetDir3dEntity, ...Up..., ...Right...: a unit world axis. */
static nmo_status_t op_entity_axis(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *out,
                                   int axis)
{
    int32_t entity = op_entity(engine, src1);
    if (entity < 0) {
        return NMO_OK;
    }
    eng_vector_t axes[3];
    eng_entity_orientation(engine, entity, &axes[2], &axes[1], &axes[0], -1);
    return write_vector(engine, out, axes[axis]);
}

static nmo_status_t op_get_dir(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                               eng_param_t *out)
{
    (void)src2;
    return op_entity_axis(engine, src1, out, 2);
}

static nmo_status_t op_get_up(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                              eng_param_t *out)
{
    (void)src2;
    return op_entity_axis(engine, src1, out, 1);
}

static nmo_status_t op_get_right(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                 eng_param_t *out)
{
    (void)src2;
    return op_entity_axis(engine, src1, out, 0);
}

/* CKVectorTransformVector3dEntity and the other three: the vector through the entity. */
static nmo_status_t op_entity_transform(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out, bool direction,
                                        bool inverse)
{
    int32_t entity = op_entity(engine, src2);
    if (entity < 0) {
        return NMO_OK;
    }
    eng_vector_t in = param_vector(engine, src1), result;
    if (direction) {
        eng_entity_transform_vector(engine, entity, &result, &in, -1, inverse);
    } else if (inverse) {
        eng_entity_inverse_transform(engine, entity, &result, &in, -1);
    } else {
        eng_entity_transform(engine, entity, &result, &in, -1);
    }
    return write_vector(engine, out, result);
}

static nmo_status_t op_transform(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                 eng_param_t *out)
{
    return op_entity_transform(engine, src1, src2, out, false, false);
}

static nmo_status_t op_transform_vector(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                        eng_param_t *out)
{
    return op_entity_transform(engine, src1, src2, out, true, false);
}

static nmo_status_t op_inverse_transform(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    return op_entity_transform(engine, src1, src2, out, false, true);
}

static nmo_status_t op_inverse_transform_vector(nmo_engine_t *engine, eng_param_t *src1,
                                                eng_param_t *src2, eng_param_t *out)
{
    return op_entity_transform(engine, src1, src2, out, true, true);
}

/* CKEulerGetEuler3dEntity3dEntity: the angles of the world matrix, in the second's space. */
static nmo_status_t op_get_euler_angles(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    int32_t entity = op_entity(engine, src1);
    if (entity < 0) {
        return NMO_OK;
    }
    int32_t ref = src2 != NULL ? op_entity(engine, src2) : -1;
    eng_matrix_t m = eng_entity_at(engine, entity)->world;
    if (ref >= 0) {
        eng_matrix_t inverse = eng_entity_at(engine, ref)->world;
        nmo_matrix_inverse_affine(&inverse, &eng_entity_at(engine, ref)->world);
        eng_matrix_multiply(&m, &inverse, &m);
    }
    eng_vector_t angles;
    eng_matrix_to_euler(&m, &angles.x, &angles.y, &angles.z);
    return write_vector(engine, out, angles);
}

/* CKMatrixGetWorldMatrix3dEntity, CKMatrixGetLocalMatrix3dEntity */
static nmo_status_t op_get_world_matrix(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    int32_t entity = op_entity(engine, src1);
    return entity >= 0 ? eng_param_write(engine, out, eng_entity_at(engine, entity)->world.m,
                                         sizeof(eng_matrix_t))
                       : NMO_OK;
}

static nmo_status_t op_get_local_matrix(nmo_engine_t *engine, eng_param_t *src1,
                                        eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    int32_t entity = op_entity(engine, src1);
    return entity >= 0 ? eng_param_write(engine, out, eng_entity_at(engine, entity)->local.m,
                                         sizeof(eng_matrix_t))
                       : NMO_OK;
}

/* CKBoolIsChildOf3dEntity3dEntity: whether the second is an ancestor of the first. */
static nmo_status_t op_is_child_of(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    int32_t entity = op_entity(engine, src1), ancestor = op_entity(engine, src2);
    if (entity < 0 || ancestor < 0) {
        return NMO_OK;
    }
    int32_t parent = eng_entity_at(engine, entity)->parent;
    while (parent >= 0 && parent != ancestor) {
        parent = eng_entity_at(engine, parent)->parent;
    }
    return write_u32(engine, out, parent >= 0 ? 1u : 0u);
}

/* CK3dEntityGetParent3dEntity: 0 for none. */
static nmo_status_t op_get_parent(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                  eng_param_t *out)
{
    (void)src2;
    return write_u32(engine, out,
                     (uint32_t)nmo_engine_entity_parent(engine, (nmo_object_id_t)param_u32(engine, src1)));
}

/* CKObjectArrayGetChildren3dEntity: the children's IDs, in order. */
static nmo_status_t op_get_children(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    int32_t entity = op_entity(engine, src1);
    size_t count = 0;
    for (int32_t c = entity >= 0 ? eng_entity_at(engine, entity)->first_child : -1; c >= 0;
         c = eng_entity_at(engine, c)->next_sibling) {
        count++;
    }
    uint32_t *ids =
        count > 0 ? (uint32_t *)eng_storage_alloc(engine->host_allocator, count * sizeof(uint32_t)) : NULL;
    if (count > 0 && ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    size_t n = 0;
    for (int32_t c = entity >= 0 ? eng_entity_at(engine, entity)->first_child : -1; c >= 0;
         c = eng_entity_at(engine, c)->next_sibling) {
        ids[n++] = (uint32_t)eng_entity_at(engine, c)->id;
    }
    nmo_status_t status = eng_param_write(engine, out, ids, n * sizeof(uint32_t));
    eng_storage_free(engine->host_allocator, ids);
    return status;
}

/* A VxBbox: Max, then Min */
static nmo_status_t write_box(nmo_engine_t *engine, eng_param_t *out, const eng_vector_t *min,
                              const eng_vector_t *max)
{
    const float box[6] = {max->x, max->y, max->z, min->x, min->y, min->z};
    return eng_param_write(engine, out, box, sizeof(box));
}

/* CKBoxGetBoundingBox3dEntity: the world box (GetBoundingBox(FALSE)) */
static nmo_status_t op_get_box_entity(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                      eng_param_t *out)
{
    (void)src2;
    int32_t entity = op_entity(engine, src1);
    eng_vector_t min = {0.0f, 0.0f, 0.0f}, max = {0.0f, 0.0f, 0.0f};
    if (entity >= 0) {
        eng_entity_world_box(engine, entity, &min, &max);
    }
    return write_box(engine, out, &min, &max);
}

/* CKBoxGetBoundingBoxMesh: the mesh's local box */
static nmo_status_t op_get_box_mesh(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    nmo_engine_mesh_t mesh;
    eng_vector_t min = {0.0f, 0.0f, 0.0f}, max = {0.0f, 0.0f, 0.0f};
    if (nmo_engine_mesh(engine, (nmo_object_id_t)param_u32(engine, src1), &mesh)) {
        for (int32_t v = 0; v < mesh.vertex_count; v++) {
            const nmo_vector_t *p = &mesh.vertices[v].position;
            if (v == 0) {
                min.x = max.x = p->x, min.y = max.y = p->y, min.z = max.z = p->z;
            }
            min.x = fminf(min.x, p->x), min.y = fminf(min.y, p->y), min.z = fminf(min.z, p->z);
            max.x = fmaxf(max.x, p->x), max.y = fmaxf(max.y, p->y), max.z = fmaxf(max.z, p->z);
        }
    }
    return write_box(engine, out, &min, &max);
}

/* CKRectGetBoundingBox2dEntity: the entity's rect */
static nmo_status_t op_get_box_2d(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                  eng_param_t *out)
{
    (void)src2;
    const nmo_2dentity_state_t *entity = eng_2d(engine, (nmo_object_id_t)param_u32(engine, src1));
    nmo_rect_t rect = {0.0f, 0.0f, 0.0f, 0.0f};
    if (entity != NULL) {
        rect = entity->rect;
    }
    return eng_param_write(engine, out, &rect, sizeof(rect));
}

/* CKVectorMinBox, CKVectorMaxBox: a corner of the box */
static nmo_status_t op_box_corner(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *out,
                                  int corner)
{
    float box[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    if (src1 != NULL && eng_param_value(engine, src1)->data != NULL && eng_param_value(engine, src1)->size >= sizeof(box)) {
        memcpy(box, eng_param_value(engine, src1)->data, sizeof(box));
    }
    eng_vector_t v = {box[corner * 3], box[corner * 3 + 1], box[corner * 3 + 2]};
    return write_vector(engine, out, v);
}

static nmo_status_t op_min_box(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                               eng_param_t *out)
{
    (void)src2;
    return op_box_corner(engine, src1, out, 1);
}

static nmo_status_t op_max_box(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                               eng_param_t *out)
{
    (void)src2;
    return op_box_corner(engine, src1, out, 0);
}

/* CKMaterialGetMaterial2dEntity: the entity's material as it is now */
static nmo_status_t op_get_material_2d(nmo_engine_t *engine, eng_param_t *src1,
                                       eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    return write_u32(engine, out, (uint32_t)eng_2d_material(engine, (nmo_object_id_t)param_u32(engine, src1)));
}

/* CKMaterialGetMaterialMeshInt: CKMesh::GetMaterial, past the mesh's no-material group 0 */
static nmo_status_t op_get_material_mesh(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    return write_u32(engine, out,
                     (uint32_t)nmo_engine_mesh_material(engine, (nmo_object_id_t)param_u32(engine, src1),
                                                        (int32_t)param_u32(engine, src2) + 1));
}

/* CKObjectArrayGetMaterialListMesh: CKMesh::GetMaterial of each group past group 0; no mesh
   leaves the output as it was */
static nmo_status_t op_get_material_list(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    nmo_object_id_t mesh_id = (nmo_object_id_t)param_u32(engine, src1);
    nmo_engine_mesh_t mesh;
    if (!nmo_engine_mesh(engine, mesh_id, &mesh)) {
        return NMO_OK;
    }
    size_t count = mesh.material_count > 1 ? (size_t)mesh.material_count - 1u : 0u;
    uint32_t *ids =
        count > 0 ? (uint32_t *)eng_storage_alloc(engine->host_allocator, count * sizeof(uint32_t)) : NULL;
    if (count > 0 && ids == NULL) {
        return NMO_ERR_NOMEM;
    }
    for (size_t i = 0; i < count; i++) {
        ids[i] = (uint32_t)nmo_engine_mesh_material(engine, mesh_id, (int32_t)i + 1);
    }
    nmo_status_t status = eng_param_write(engine, out, ids, count * sizeof(uint32_t));
    eng_storage_free(engine->host_allocator, ids);
    return status;
}

/* CKObjectGetElementObjectArrayInt: the object at the index, 0 past the end or for none */
static nmo_status_t op_get_element_array(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    int32_t index = (int32_t)param_u32(engine, src2);
    uint32_t id = 0;
    if (src1 != NULL && eng_param_value(engine, src1)->data != NULL && index >= 0 &&
        ((size_t)index + 1u) * sizeof(uint32_t) <= eng_param_value(engine, src1)->size) {
        memcpy(&id, eng_param_value(engine, src1)->data + (size_t)index * sizeof(uint32_t), sizeof(id));
    }
    return write_u32(engine, out, id != 0 && nmo_world_has(engine->world, id) ? id : 0u);
}

/* CKObjectGetElementGroupInt: the group's object at the index, 0 for none */
static nmo_status_t op_get_element_group(nmo_engine_t *engine, eng_param_t *src1,
                                         eng_param_t *src2, eng_param_t *out)
{
    return write_u32(engine, out,
                     (uint32_t)nmo_engine_group_object(engine, (nmo_object_id_t)param_u32(engine, src1),
                                                       (int32_t)param_u32(engine, src2)));
}

/* CKColorGetDiffuseMaterial and the like: the material's color as it is now; no material
   leaves the output as it was */
static nmo_status_t op_material_color(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *out,
                                      size_t offset)
{
    const nmo_material_state_t *material = eng_material(engine, (nmo_object_id_t)param_u32(engine, src1));
    if (material == NULL) {
        return NMO_OK;
    }
    return write_floats(engine, out, (const float *)((const char *)material + offset), 4);
}

static nmo_status_t op_get_diffuse(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src2;
    return op_material_color(engine, src1, out, offsetof(nmo_material_state_t, diffuse));
}

static nmo_status_t op_get_ambient(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src2;
    return op_material_color(engine, src1, out, offsetof(nmo_material_state_t, ambient));
}

static nmo_status_t op_get_specular(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    return op_material_color(engine, src1, out, offsetof(nmo_material_state_t, specular));
}

static nmo_status_t op_get_emissive(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src2;
    return op_material_color(engine, src1, out, offsetof(nmo_material_state_t, emissive));
}

/* CKColorGetSpecularPowerMaterial */
static nmo_status_t op_get_specular_power(nmo_engine_t *engine, eng_param_t *src1,
                                          eng_param_t *src2, eng_param_t *out)
{
    (void)src2;
    const nmo_material_state_t *material = eng_material(engine, (nmo_object_id_t)param_u32(engine, src1));
    return material != NULL ? write_floats(engine, out, &material->power, 1) : NMO_OK;
}

/* The timer scale is stored as FLOAT before the active input getter runs.
 * VECTOR has its own registered factor and samples the whole input once. */
static nmo_status_t per_second(nmo_engine_t *engine, eng_param_t *src, eng_param_t *out,
                               bool vector, bool active)
{
    const float scale = nmo_param_scale(engine->delta, vector ? 0.0001f : 0.001f);
    if (active) {
        eng_param_update(engine, src);
        if (engine->failed) return NMO_ERR_VALIDATION_FAILED;
    }
    const size_t count = vector ? 3 : 1;
    float result[3];
    for (size_t i = 0; i < count; ++i)
        result[i] = nmo_param_scale(param_component(engine, src, i), scale);
    return write_floats(engine, out, result, count);
}

static nmo_status_t op_per_second_float(nmo_engine_t *engine, eng_param_t *src,
                                        eng_param_t *unused, eng_param_t *out)
{
    (void)unused;
    return per_second(engine, src, out, false, false);
}

static nmo_status_t op_per_second_vector(nmo_engine_t *engine, eng_param_t *src,
                                         eng_param_t *unused, eng_param_t *out)
{
    (void)unused;
    return per_second(engine, src, out, true, false);
}

bool eng_per_second_binding(eng_builtin_op_fn fn)
{
    return fn == op_per_second_float || fn == op_per_second_vector;
}

nmo_status_t eng_per_second_active(nmo_engine_t *engine, eng_builtin_op_fn fn, eng_param_t *src, eng_param_t *out)
{
    return per_second(engine, src, out, fn == op_per_second_vector, true);
}

/* The plugin's rand() scaled to [0, 1), from the engine's own sequence */
static float random_unit(nmo_engine_t *engine)
{
    return (float)eng_random_u15(engine) * 3.0518499e-05f;
}

/* CKFloatRandomFloatFloat: between the bounds */
static nmo_status_t op_random_float(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    const float low = param_float(engine, src1), high = param_float(engine, src2);
    const float value = low + random_unit(engine) * (high - low);
    return write_floats(engine, out, &value, 1u);
}

/* CKIntRandomIntInt: between the bounds inclusive; an empty range counts as one */
static nmo_status_t op_random_int(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                  eng_param_t *out)
{
    const int32_t low = (int32_t)param_u32(engine, src1), high = (int32_t)param_u32(engine, src2);
    int32_t range = (int32_t)((uint32_t)high - (uint32_t)low + 1u);
    if (range == 0) {
        range = 1;
    }
    const int32_t value = low + (int32_t)eng_random_u15(engine) % range;
    return write_u32(engine, out, (uint32_t)value);
}

eng_scalar_reads_t eng_random_reads(eng_builtin_op_fn fn)
{
    if (fn == op_random_int) return ENG_READ_RANDOM_INT;
    if (fn == op_random_float) return ENG_READ_RANDOM_FLOAT;
    return ENG_READ_DEFAULT;
}

/* CKBoolRandom */
static nmo_status_t op_random_bool(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                   eng_param_t *out)
{
    (void)src1;
    (void)src2;
    return write_u32(engine, out, eng_random_u15(engine) & 1u);
}

/* CKVectorRandom, CK2dVectorRandom, CKColorRandom: components in [0, 1), alpha 1 */
static nmo_status_t random_components(nmo_engine_t *engine, eng_param_t *out, size_t count,
                                      bool alpha)
{
    float v[4];
    for (size_t i = 0; i < count; i++) {
        v[i] = random_unit(engine);
    }
    if (alpha) {
        v[count++] = 1.0f;
    }
    return write_floats(engine, out, v, count);
}

static nmo_status_t op_random_vector(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                     eng_param_t *out)
{
    (void)src1;
    (void)src2;
    return random_components(engine, out, 3u, false);
}

static nmo_status_t op_random_2dvector(nmo_engine_t *engine, eng_param_t *src1,
                                       eng_param_t *src2, eng_param_t *out)
{
    (void)src1;
    (void)src2;
    return random_components(engine, out, 2u, false);
}

static nmo_status_t op_random_color(nmo_engine_t *engine, eng_param_t *src1, eng_param_t *src2,
                                    eng_param_t *out)
{
    (void)src1;
    (void)src2;
    return random_components(engine, out, 3u, true);
}

typedef struct engine_op {
    nmo_guid_t operation;
    nmo_guid_t result, input1, input2; /* a null input2 is no second input */
    eng_builtin_op_fn fn;
} engine_op_t;

static const engine_op_t engine_ops[] = {
    {OP_ADDITION, CKPGUID_STRING_INIT, CKPGUID_STRING_INIT, CKPGUID_STRING_INIT, op_string_add},
    {OP_GET_LENGTH, CKPGUID_INT_INIT, CKPGUID_STRING_INIT, {0, 0}, op_get_length},
    {OP_CONTAIN_STRING, CKPGUID_BOOL_INIT, CKPGUID_STRING_INIT, CKPGUID_STRING_INIT, op_contain_string},
    {OP_EQUAL, CKPGUID_BOOL_INIT, CKPGUID_STRING_INIT, CKPGUID_STRING_INIT, op_string_equal},
    {OP_GET_NAME, CKPGUID_STRING_INIT, CKPGUID_OBJECT_INIT, {0, 0}, op_get_name},
    {OP_GET_TYPE, CKPGUID_CLASSID_INIT, CKPGUID_OBJECT_INIT, {0, 0}, op_get_type},
    {OP_GET_OBJECT_BY_NAME, CKPGUID_OBJECT_INIT, CKPGUID_STRING_INIT, {0, 0}, op_get_object_by_name},
    {OP_GET_SCRIPT_COUNT, CKPGUID_INT_INIT, CKPGUID_BEOBJECT_INIT, {0, 0}, op_get_script_count},
    {OP_GET_SCRIPT, CKPGUID_SCRIPT_INIT, CKPGUID_BEOBJECT_INIT, CKPGUID_INT_INIT, op_get_script_index},
    {OP_GET_SCRIPT, CKPGUID_SCRIPT_INIT, CKPGUID_BEOBJECT_INIT, CKPGUID_STRING_INIT, op_get_script_named},
    {OP_GET_COUNT, CKPGUID_INT_INIT, CKPGUID_DATAARRAY_INIT, {0, 0}, op_get_row_count},
    {OP_GET_COUNT, CKPGUID_INT_INIT, CKPGUID_GROUP_INIT, {0, 0}, op_get_group_count},
    {OP_GET_ROW_COUNT, CKPGUID_INT_INIT, CKPGUID_DATAARRAY_INIT, {0, 0}, op_get_row_count},
    {OP_GET_COLUMN_COUNT, CKPGUID_INT_INIT, CKPGUID_DATAARRAY_INIT, {0, 0}, op_get_column_count},
    {OP_GET_CURRENT, CKPGUID_MESH_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_current_mesh},
    {OP_CONVERT, CKPGUID_INT_INIT, CKPGUID_FLOAT_INIT, {0, 0}, op_int_from_float},
    {OP_CONVERT, CKPGUID_INT_INIT, CKPGUID_BOOL_INIT, {0, 0}, op_int_from_bool},
    {OP_CONVERT, CKPGUID_FLOAT_INIT, CKPGUID_INT_INIT, {0, 0}, op_float_from_int},
    {OP_CONVERT, CKPGUID_FLOAT_INIT, CKPGUID_BOOL_INIT, {0, 0}, op_float_from_bool},
    {OP_CONVERT, CKPGUID_BOOL_INIT, CKPGUID_INT_INIT, {0, 0}, op_bool_from_int},
    {OP_CONVERT, CKPGUID_BOOL_INIT, CKPGUID_FLOAT_INIT, {0, 0}, op_bool_from_float},
    {OP_CONVERT, CKPGUID_2DVECTOR_INIT, CKPGUID_FLOAT_INIT, CKPGUID_FLOAT_INIT, op_2dvector_from_floats},
    {OP_CONVERT, CKPGUID_2DVECTOR_INIT, CKPGUID_INT_INIT, CKPGUID_INT_INIT, op_2dvector_from_ints},
    {OP_CONVERT, CKPGUID_2DVECTOR_INIT, CKPGUID_VECTOR_INIT, {0, 0}, op_2dvector_from_vector},
    {OP_CONVERT, CKPGUID_VECTOR_INIT, CKPGUID_VECTOR_INIT, CKPGUID_2DVECTOR_INIT, op_vector_from_vector_2dvector},
    {OP_GET_POSITION, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, CKPGUID_3DENTITY_INIT, op_get_position},
    {OP_GET_POSITION, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_position},
    {OP_GET_POSITION, CKPGUID_2DVECTOR_INIT, CKPGUID_2DENTITY_INIT, {0, 0}, op_get_position_2d},
    {OP_GET_DISTANCE, CKPGUID_FLOAT_INIT, CKPGUID_3DENTITY_INIT, CKPGUID_3DENTITY_INIT, op_get_distance},
    {OP_GET_DISTANCE, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, CKPGUID_3DENTITY_INIT, op_get_distance_vector},
    {OP_GET_X, CKPGUID_FLOAT_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_x_entity},
    {OP_GET_Y, CKPGUID_FLOAT_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_y_entity},
    {OP_GET_Z, CKPGUID_FLOAT_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_z_entity},
    {OP_GET_X, CKPGUID_FLOAT_INIT, CKPGUID_VECTOR_INIT, {0, 0}, op_get_x},
    {OP_GET_Y, CKPGUID_FLOAT_INIT, CKPGUID_VECTOR_INIT, {0, 0}, op_get_y},
    {OP_GET_Z, CKPGUID_FLOAT_INIT, CKPGUID_VECTOR_INIT, {0, 0}, op_get_z},
    {OP_GET_X, CKPGUID_FLOAT_INIT, CKPGUID_2DVECTOR_INIT, {0, 0}, op_get_x},
    {OP_GET_Y, CKPGUID_FLOAT_INIT, CKPGUID_2DVECTOR_INIT, {0, 0}, op_get_y},
    {OP_GET_X, CKPGUID_FLOAT_INIT, CKPGUID_EULERANGLES_INIT, {0, 0}, op_get_x},
    {OP_GET_Y, CKPGUID_FLOAT_INIT, CKPGUID_EULERANGLES_INIT, {0, 0}, op_get_y},
    {OP_GET_Z, CKPGUID_FLOAT_INIT, CKPGUID_EULERANGLES_INIT, {0, 0}, op_get_z},
    {OP_GET_SCALE, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_scale},
    {OP_GET_DIR, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_dir},
    {OP_GET_UP, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_up},
    {OP_GET_RIGHT, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_right},
    {OP_TRANSFORM, CKPGUID_VECTOR_INIT, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, op_transform},
    {OP_TRANSFORM_VECTOR, CKPGUID_VECTOR_INIT, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, op_transform_vector},
    {OP_INVERSE_TRANSFORM, CKPGUID_VECTOR_INIT, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT, op_inverse_transform},
    {OP_INVERSE_TRANSFORM_VECTOR, CKPGUID_VECTOR_INIT, CKPGUID_VECTOR_INIT, CKPGUID_3DENTITY_INIT,
     op_inverse_transform_vector},
    {OP_GET_EULER_ANGLES, CKPGUID_EULERANGLES_INIT, CKPGUID_3DENTITY_INIT, CKPGUID_3DENTITY_INIT,
     op_get_euler_angles},
    {OP_GET_WORLD_MATRIX, CKPGUID_MATRIX_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_world_matrix},
    {OP_GET_LOCAL_MATRIX, CKPGUID_MATRIX_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_local_matrix},
    {OP_IS_CHILD_OF, CKPGUID_BOOL_INIT, CKPGUID_3DENTITY_INIT, CKPGUID_3DENTITY_INIT, op_is_child_of},
    {OP_GET_PARENT, CKPGUID_3DENTITY_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_parent},
    {OP_GET_CHILDREN, CKPGUID_OBJECTARRAY_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_children},
    {OP_GET_BOUNDING_BOX, CKPGUID_BOX_INIT, CKPGUID_3DENTITY_INIT, {0, 0}, op_get_box_entity},
    {OP_GET_BOUNDING_BOX, CKPGUID_BOX_INIT, CKPGUID_MESH_INIT, {0, 0}, op_get_box_mesh},
    {OP_GET_BOUNDING_BOX, CKPGUID_RECT_INIT, CKPGUID_2DENTITY_INIT, {0, 0}, op_get_box_2d},
    {OP_MIN, CKPGUID_VECTOR_INIT, CKPGUID_BOX_INIT, {0, 0}, op_min_box},
    {OP_MAX, CKPGUID_VECTOR_INIT, CKPGUID_BOX_INIT, {0, 0}, op_max_box},
    {OP_GET_MATERIAL, CKPGUID_MATERIAL_INIT, CKPGUID_2DENTITY_INIT, {0, 0}, op_get_material_2d},
    {OP_GET_MATERIAL, CKPGUID_MATERIAL_INIT, CKPGUID_MESH_INIT, CKPGUID_INT_INIT, op_get_material_mesh},
    {OP_GET_MATERIAL_LIST, CKPGUID_OBJECTARRAY_INIT, CKPGUID_MESH_INIT, {0, 0}, op_get_material_list},
    {OP_GET_ELEMENT, CKPGUID_OBJECT_INIT, CKPGUID_OBJECTARRAY_INIT, CKPGUID_INT_INIT, op_get_element_array},
    {OP_GET_ELEMENT, CKPGUID_OBJECT_INIT, CKPGUID_GROUP_INIT, CKPGUID_INT_INIT, op_get_element_group},
    {OP_GET_DIFFUSE, CKPGUID_COLOR_INIT, CKPGUID_MATERIAL_INIT, {0, 0}, op_get_diffuse},
    {OP_GET_AMBIENT, CKPGUID_COLOR_INIT, CKPGUID_MATERIAL_INIT, {0, 0}, op_get_ambient},
    {OP_GET_SPECULAR, CKPGUID_COLOR_INIT, CKPGUID_MATERIAL_INIT, {0, 0}, op_get_specular},
    {OP_GET_EMISSIVE, CKPGUID_COLOR_INIT, CKPGUID_MATERIAL_INIT, {0, 0}, op_get_emissive},
    {OP_GET_SPECULAR_POWER, CKPGUID_FLOAT_INIT, CKPGUID_MATERIAL_INIT, {0, 0}, op_get_specular_power},
    {OP_PER_SECOND, CKPGUID_FLOAT_INIT, CKPGUID_FLOAT_INIT, {0, 0}, op_per_second_float},
    {OP_PER_SECOND, CKPGUID_VECTOR_INIT, CKPGUID_VECTOR_INIT, {0, 0}, op_per_second_vector},
    {OP_RANDOM, CKPGUID_FLOAT_INIT, CKPGUID_FLOAT_INIT, CKPGUID_FLOAT_INIT, op_random_float},
    {OP_RANDOM, CKPGUID_INT_INIT, CKPGUID_INT_INIT, CKPGUID_INT_INIT, op_random_int},
    {OP_RANDOM, CKPGUID_BOOL_INIT, {0, 0}, {0, 0}, op_random_bool},
    {OP_RANDOM, CKPGUID_VECTOR_INIT, {0, 0}, {0, 0}, op_random_vector},
    {OP_RANDOM, CKPGUID_2DVECTOR_INIT, {0, 0}, {0, 0}, op_random_2dvector},
    {OP_RANDOM, CKPGUID_COLOR_INIT, {0, 0}, {0, 0}, op_random_color},
};

eng_builtin_op_fn eng_operation_builtin(nmo_guid_t operation, nmo_guid_t result,
                                        nmo_guid_t input1, nmo_guid_t input2)
{
    for (size_t i = 0; i < sizeof(engine_ops) / sizeof(engine_ops[0]); i++) {
        const engine_op_t *op = &engine_ops[i];
        if (nmo_guid_equals(op->operation, operation) && nmo_guid_equals(op->result, result) &&
            nmo_guid_equals(op->input1, input1) && nmo_guid_equals(op->input2, input2)) {
            return op->fn;
        }
    }
    return eng_operation_builtin_query(operation, result, input1, input2);
}

eng_builtin_op_fn eng_operation_builtin_text(nmo_guid_t operation, nmo_guid_t result,
                                             nmo_guid_t input1, nmo_guid_t input2)
{
    /* Convert to text from any type that has text, and from text to one */
    if (!nmo_guid_equals(operation, (nmo_guid_t)OP_CONVERT) || !nmo_guid_is_null(input2) ||
        nmo_guid_is_null(input1)) {
        return NULL;
    }
    if (nmo_guid_equals(result, CKPGUID_STRING) && !nmo_guid_equals(input1, CKPGUID_STRING)) {
        return op_string_from;
    }
    if (nmo_guid_equals(input1, CKPGUID_STRING) && !nmo_guid_equals(result, CKPGUID_STRING)) {
        return op_from_string;
    }
    return NULL;
}
