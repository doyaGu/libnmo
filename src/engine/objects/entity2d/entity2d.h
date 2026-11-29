/**
 * @file objects/entity2d/entity2d.h
 * @brief 2D entities as blocks change them: their rects, parents and Z order,
 *        sprite texts, the stencil bits, and the 2D draws a frame makes
 *        (objects/entity2d/entities2d.c).
 */

#ifndef ENG_OBJECTS_ENTITY2D_ENTITY2D_H
#define ENG_OBJECTS_ENTITY2D_ENTITY2D_H

#include "../../kernel/base/base.h"
#include "../../kernel/entity3d/transform.h"
#include "engine/nmo_engine_render.h"

/* A CK2dEntity as CK2_3D keeps it (RCK2dEntity's members) */
typedef struct eng_2d {
    nmo_object_id_t id;
    uint32_t flags;          /* CK_2DENTITY_FLAGS */
    nmo_rect_t rect;         /* m_Rect, in render context pixels */
    nmo_rect_t homogeneous;  /* m_HomogeneousRect, with CK_2DENTITY_USEHOMOGENEOUSCOORD */
    nmo_rect_t source;       /* m_SourceRect */
    int32_t z_order;
    nmo_object_id_t material;
    nmo_object_id_t parent;  /* 0: a child of the background or foreground root */
    nmo_rect_t extents;      /* m_VtxPos, as UpdateExtents left it */
    nmo_rect_t source_extents; /* m_SrcRect */
    bool destroyed;
} eng_2d_t;
typedef struct eng_sprite_text_owned {
    nmo_object_id_t id;
    char *text;
} eng_sprite_text_owned_t;

/* The 2D entity module's state (the engine's entities2d) */
typedef struct eng_entities2d {
    ENG_VEC(eng_2d_t) entities_2d;
    eng_map_t entity_2d_map;
    size_t entities_2d_modules; /* the modules whose 2D entities are in entities_2d */
    /* The texts CKSpriteText::SetText gave sprite texts at run time, which their states point at */
    ENG_VEC(eng_sprite_text_owned_t) sprite_texts;
} eng_entities2d_t;
/* Every 2D entity of the files loaded so far, `*count` of them */
const eng_2d_t *eng_2d_list(nmo_engine_t *engine, size_t *count);

/* CKSpriteText::GetText: the runtime text override or the file's text */
const char *eng_sprite_text_get(const nmo_engine_t *engine, nmo_object_id_t id);
/* CKSpriteText::SetText: the text its state holds from now on (copied); false for no sprite text */
bool eng_sprite_text_set(nmo_engine_t *engine, nmo_object_id_t id, const char *text);
/* The 2D entity's run time state; NULL for no CK2dEntity */
eng_2d_t *eng_2d_entity(nmo_engine_t *engine, nmo_object_id_t id);
/* CK2dEntity::Render in a render callback: the entity's draws (when it is shown and in the
   scene), then its children's, pushed onto the frame being made */
void eng_render_2d_entity(nmo_engine_t *engine, nmo_object_id_t id, float width, float height);
/* Every 2D entity of the files loaded so far in entities2d.entities_2d (their children found there) */
void eng_load_2d_entities(nmo_engine_t *engine);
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
