/* Vector math the engine shares */
#include "../../engine_internal.h"

float eng_vector_magnitude(const eng_vector_t *v)
{
    return nmo_vector_magnitude(v);
}
