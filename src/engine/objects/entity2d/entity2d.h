/**
 * @file objects/entity2d/entity2d.h
 * @brief 2D entities as the world keeps them and blocks change them (rects,
 *        parents, Z order), sprite texts, and the 2D draws a frame makes
 *        (objects/entity2d/entities2d.c).
 */

#ifndef ENG_OBJECTS_ENTITY2D_ENTITY2D_H
#define ENG_OBJECTS_ENTITY2D_ENTITY2D_H

#include "../../kernel/base/base.h"
#include "../../kernel/entity3d/transform.h"
#include "engine/nmo_engine_render.h"
#include "object/builtin/nmo_2dentity_schemas.h"

/* The extents a 2D entity's last render left (RCK2dEntity's m_VtxPos and m_SrcRect) */
typedef struct eng_2d_extents {
    nmo_object_id_t id;
    nmo_rect_t extents;        /* m_VtxPos, as UpdateExtents left it */
    nmo_rect_t source_extents; /* m_SrcRect */
} eng_2d_extents_t;
typedef struct eng_sprite_text_owned {
    nmo_object_id_t id;
    char *text;
} eng_sprite_text_owned_t;

/* The 2D entity module's state: the extents renders left, and the sprite texts' run time texts */
typedef struct eng_entities2d {
    ENG_VEC(eng_2d_extents_t) extents;
    eng_map_t extents_map;
    /* The texts CKSpriteText::SetText gave sprite texts at run time, which their world states
       point at: the module owns them so that each new text frees the one before (the world's
       arena frees nothing before the world goes) */
    ENG_VEC(eng_sprite_text_owned_t) sprite_texts;
} eng_entities2d_t;

/* The world's CK2dEntity, to read; NULL for no 2D entity (or a destroyed one) */
const nmo_2dentity_state_t *eng_2d(const nmo_engine_t *engine, nmo_object_id_t id);
/* The same, to write (other objects' writes may move it: fetch it again after them) */
nmo_2dentity_state_t *eng_2d_mut(nmo_engine_t *engine, nmo_object_id_t id);
/* The 2D entity's parent; 0 for a child of the background or foreground root */
nmo_object_id_t eng_2d_parent(const nmo_engine_t *engine, nmo_object_id_t id);
/* The 2D entity's material; 0 for none or a destroyed one */
nmo_object_id_t eng_2d_material(const nmo_engine_t *engine, nmo_object_id_t id);
bool eng_2d_set_material(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t material);
/* m_HomogeneousRect: the file's, or the rect while it has none */
nmo_rect_t eng_2d_homogeneous(const nmo_2dentity_state_t *state);
/* CK2dEntity::SetSourceRect */
bool eng_2d_set_source(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t source);
/* CK2dEntity::ModifyFlags' result: the flags as given */
bool eng_2d_set_flags(nmo_engine_t *engine, nmo_object_id_t id, uint32_t flags);
/* The 2D entity's children (0: the roots' children), in engine order, in a list the caller frees */
size_t eng_2d_children(const nmo_engine_t *engine, nmo_object_id_t parent, nmo_object_id_t **out);
/* The extents the entity's last render left (zero before it rendered) */
nmo_rect_t eng_2d_extents(const nmo_engine_t *engine, nmo_object_id_t id);

/* CKSpriteText::GetText: the world's text (the file's, or the one SetText gave) */
const char *eng_sprite_text_get(const nmo_engine_t *engine, nmo_object_id_t id);
/* CKSpriteText::SetText: the text its state holds from now on (copied); false for no sprite text */
bool eng_sprite_text_set(nmo_engine_t *engine, nmo_object_id_t id, const char *text);
/* CK2dEntity::Render in a render callback: the entity's draws (when it is shown and in the
   scene), then its children's, pushed onto the frame being made */
void eng_render_2d_entity(nmo_engine_t *engine, nmo_object_id_t id, float width, float height);
/* CK2dEntity::SetRect: the rect, the homogeneous one with it, and unless `keep_children`
   the children moved along (their STICK flags, or their homogeneous rects); false for no
   2D entity */
bool eng_2d_set_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect, bool keep_children);
/* CK2dEntity::SetHomogeneousRect: the rect in fractions of the parent's (the render context's) */
bool eng_2d_set_homogeneous_rect(nmo_engine_t *engine, nmo_object_id_t id, nmo_rect_t rect, bool keep_children);
/* CK2dEntity::SetPosition: the top left corner, in homogeneous coordinates or in pixels
   from `ref`'s (0: the render context's) */
bool eng_2d_set_position(nmo_engine_t *engine, nmo_object_id_t id, float x, float y, bool homogeneous,
                         bool keep_children, nmo_object_id_t ref);
/* CK2dEntity::SetSize, the same way */
bool eng_2d_set_size(nmo_engine_t *engine, nmo_object_id_t id, float width, float height, bool homogeneous,
                     bool keep_children);
/* CK2dEntity::SetBackground: a root entity moves to the background or foreground root,
   its children with it; a child stays as its parent has it */
bool eng_2d_set_background(nmo_engine_t *engine, nmo_object_id_t id, bool back);
/* CK2dEntity::SetParent: 0 for none; a background parent makes the entity background,
   another foreground. False for no 2D entity or a parent among its children. */
bool eng_2d_set_parent(nmo_engine_t *engine, nmo_object_id_t id, nmo_object_id_t parent);


void eng_render_2d_root(nmo_engine_t *engine, bool background, float width, float height);

/* The module's object kind, which src/engine/modules.c adds to every engine */
extern const eng_object_kind_t eng_entity_2d_kind;

/* The module's manager, which src/engine/modules.c adds to every engine */
extern const eng_manager_desc_t eng_entities2d_desc;

#endif /* ENG_OBJECTS_ENTITY2D_ENTITY2D_H */
