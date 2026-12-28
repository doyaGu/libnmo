/**
 * @file test_engine_headers_standalone.c
 * @brief Compile gate verifying consumer, engine SDK, and promoted Advanced-C headers
 *        build strictly from public include directories without src/ paths.
 */

#include "test_framework.h"
#include "nmo.h"
#include "nmo_engine.h"
#ifdef NMO_ENGINE_BLOCK_H
#error "nmo_engine.h must not pull in block-pack SDK headers"
#endif
#include "engine/nmo_ck2_bridge.h"
#include "engine/nmo_engine_checkpoint.h"
#include "engine/nmo_engine_diagnostics.h"
#include "engine/nmo_engine_export.h"
#include "engine/nmo_engine_host.h"
#include "engine/sdk/nmo_engine_block.h"
#include "engine/sdk/nmo_engine_manager_sdk.h"
#include "core/nmo_allocator_util.h"
#include "core/nmo_rotation.h"
#include "platform/nmo_platform.h"
#include "platform/nmo_threads.h"
#include "type/nmo_builtin_operations.h"
#include "type/nmo_parameter_math.h"
#include "type/nmo_scalar_words.h"
#ifdef NMO_HAS_CHECKPOINTS
#include "region/nmo_memory_region_checkpoint.h"
#endif

TEST(engine_headers_standalone, promoted_headers_and_tier_macros_compile)
{
    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_EXCLUDED, NMO_ALLOCATOR_UTIL_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_EXCLUDED, NMO_ROTATION_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_EXCLUDED, NMO_PLATFORM_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_EXCLUDED, NMO_THREADS_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_EXCLUDED, NMO_BUILTIN_OPERATIONS_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_EXCLUDED, NMO_PARAMETER_MATH_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_EXCLUDED, NMO_SCALAR_WORDS_PUBLIC_HEADER_KIND);
#ifdef NMO_HAS_CHECKPOINTS
    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_EXCLUDED, NMO_MEMORY_REGION_CHECKPOINT_PUBLIC_HEADER_KIND);
#endif

    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_SINGLE_TIER, NMO_ENGINE_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_API_TIER_ADVANCED_C, NMO_ENGINE_API_TIER);

    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_SINGLE_TIER, NMO_ENGINE_CHECKPOINT_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_API_TIER_ADVANCED_C, NMO_ENGINE_CHECKPOINT_API_TIER);

    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_SINGLE_TIER, NMO_ENGINE_HOST_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_API_TIER_ADVANCED_C, NMO_ENGINE_HOST_API_TIER);

    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_SINGLE_TIER, NMO_ENGINE_DIAGNOSTICS_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_API_TIER_ADVANCED_C, NMO_ENGINE_DIAGNOSTICS_API_TIER);

    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_SINGLE_TIER, NMO_ENGINE_EXPORT_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_API_TIER_ADVANCED_C, NMO_ENGINE_EXPORT_API_TIER);

    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_SINGLE_TIER, NMO_CK2_BRIDGE_PUBLIC_HEADER_KIND);
    ASSERT_EQ(NMO_API_TIER_ADVANCED_C, NMO_CK2_BRIDGE_API_TIER);

    ASSERT_EQ(NMO_PUBLIC_HEADER_KIND_EXCLUDED, NMO_ENGINE_BLOCK_PUBLIC_HEADER_KIND);

    const float ident[3][3] = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
    };
    float q[4] = {0};
    nmo_quaternion_from_rotation_rows(ident, q);
    ASSERT_FLOAT_EQ(1.0f, q[3], 1e-6f);
    ASSERT_EQ(42u, trunc_low_word(42.9f));
    ASSERT_FLOAT_EQ(5.0f, nmo_param_add(2.0f, 3.0f), 1e-6f);

#ifdef NMO_HAS_CHECKPOINTS
    nmo_platform_mutex_t mutex;
    ASSERT_TRUE(nmo_platform_mutex_init(&mutex));
    nmo_platform_mutex_lock(&mutex);
    nmo_platform_mutex_unlock(&mutex);
    nmo_platform_mutex_destroy(&mutex);
#endif
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(engine_headers_standalone, promoted_headers_and_tier_macros_compile);
TEST_MAIN_END()
