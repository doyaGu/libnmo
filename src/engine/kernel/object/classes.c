/* Objects' classes as the engine asks about them */
#include "../../engine_internal.h"
#include "type/nmo_type_query.h"

nmo_class_id_t eng_object_class(nmo_engine_t *engine, nmo_object_id_t id)
{
    nmo_object_t *object = id != 0 ? eng_find_object(engine, id)
                                                   : NULL;
    return object != NULL ? nmo_object_get_class_id(object) : 0;
}

bool eng_is_child_class(nmo_engine_t *engine, nmo_class_id_t class_id, nmo_class_id_t base)
{
    return class_id != 0 &&
           (class_id == base || nmo_type_query_class_is_derived_from(engine->types, class_id, base));
}
