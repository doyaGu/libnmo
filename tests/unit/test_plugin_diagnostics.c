/**
 * @file test_plugin_diagnostics.c
 * @brief Unit tests for plugin dependency diagnostics.
 */

#include "test_framework.h"
#include "object/nmo_context.h"
#include "../../src/document/document_internal.h"
#include "extension/nmo_extension_abi.h"
#include "extension/nmo_extension_registry.h"
#include "format/nmo_header1.h"
#include "core/nmo_guid.h"
#include "core/nmo_arena.h"
#include <stdalign.h>

static const nmo_guid_t TEST_GUID_A = {0x12345678u, 0x9ABCDEF0u};
static const nmo_guid_t TEST_GUID_B = {0xCAFEBABEu, 0x0BADF00Du};

static nmo_extension_plugin_t make_plugin(
    const char *name,
    nmo_guid_t guid,
    uint32_t version,
    nmo_plugin_category_t category)
{
    nmo_extension_plugin_t plugin = {
        .abi_version = NMO_EXTENSION_ABI_VERSION,
        .struct_size = sizeof(nmo_extension_plugin_t),
        .name = name,
        .version = version,
        .guid = guid,
        .category = category,
        .init = NULL,
        .shutdown = NULL
    };
    return plugin;
}

TEST(plugin_diagnostics, missing_plugin_sets_status_flags) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);

    nmo_plugin_dep_t *deps = (nmo_plugin_dep_t *) nmo_arena_alloc(
        arena,
        sizeof(nmo_plugin_dep_t),
        alignof(nmo_plugin_dep_t));
    ASSERT_NOT_NULL(deps);
    deps[0].guid = TEST_GUID_A;
    deps[0].category = NMO_PLUGIN_MANAGER_DLL;
    deps[0].version = 5;

    ASSERT_EQ(NMO_OK, nmo_document_internal_set_plugin_dependencies(document, deps, 1));

    const nmo_plugin_diagnostics_t *diag = nmo_document_get_plugin_diagnostics(document);
    ASSERT_NOT_NULL(diag);
    ASSERT_EQ(1u, diag->entry_count);
    ASSERT_NOT_NULL(diag->entries);
    ASSERT_EQ(1u, diag->missing_count);
    ASSERT_EQ(0u, diag->outdated_count);

    const nmo_plugin_dependency_status_t *entry = &diag->entries[0];
    ASSERT_TRUE((entry->status_flags & NMO_PLUGIN_DEP_STATUS_MISSING) != 0);
    ASSERT_EQ(deps[0].version, entry->required_version);
    ASSERT_EQ(NMO_PLUGIN_MANAGER_DLL, entry->category);
    ASSERT_EQ(0u, entry->resolved_version);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(plugin_diagnostics, outdated_plugin_marks_version) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_extension_registry_t *registry =
        nmo_context_get_extension_registry(ctx);
    ASSERT_NOT_NULL(registry);

    const uint32_t registered_version = 2;
    nmo_extension_plugin_t plugin = make_plugin(
        "DiagTestPlugin",
        TEST_GUID_B,
        registered_version,
        NMO_PLUGIN_MANAGER_DLL);
    ASSERT_EQ(
        NMO_OK,
        nmo_extension_registry_register_static(registry, &plugin, 1));

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_arena_t *arena = nmo_document_internal_arena(document);
    ASSERT_NOT_NULL(arena);

    nmo_plugin_dep_t *deps = (nmo_plugin_dep_t *) nmo_arena_alloc(
        arena,
        sizeof(nmo_plugin_dep_t),
        alignof(nmo_plugin_dep_t));
    ASSERT_NOT_NULL(deps);
    deps[0].guid = TEST_GUID_B;
    deps[0].category = NMO_PLUGIN_MANAGER_DLL;
    deps[0].version = registered_version + 3;

    ASSERT_EQ(NMO_OK, nmo_document_internal_set_plugin_dependencies(document, deps, 1));

    const nmo_plugin_diagnostics_t *diag = nmo_document_get_plugin_diagnostics(document);
    ASSERT_NOT_NULL(diag);
    ASSERT_EQ(1u, diag->entry_count);
    ASSERT_NOT_NULL(diag->entries);

    const nmo_plugin_dependency_status_t *entry = &diag->entries[0];
    ASSERT_TRUE((entry->status_flags & NMO_PLUGIN_DEP_STATUS_VERSION_TOO_OLD) != 0);
    ASSERT_EQ(deps[0].version, entry->required_version);
    ASSERT_EQ(registered_version, entry->resolved_version);
    ASSERT_TRUE(entry->resolved_name != NULL);
    ASSERT_TRUE(strcmp(entry->resolved_name, plugin.name) == 0);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(plugin_diagnostics, mismatched_category_is_unsatisfied) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_extension_registry_t *registry =
        nmo_context_get_extension_registry(ctx);
    ASSERT_NOT_NULL(registry);

    nmo_extension_plugin_t plugin = make_plugin(
        "WrongCategory",
        TEST_GUID_B,
        7,
        NMO_PLUGIN_MANAGER_DLL);
    ASSERT_EQ(
        NMO_OK,
        nmo_extension_registry_register_static(registry, &plugin, 1));

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_plugin_dep_t dep = {
        .guid = TEST_GUID_B,
        .category = NMO_PLUGIN_BEHAVIOR_DLL,
        .version = 1
    };
    ASSERT_EQ(NMO_OK, nmo_document_internal_set_plugin_dependencies(document, &dep, 1));

    const nmo_plugin_diagnostics_t *diag =
        nmo_document_get_plugin_diagnostics(document);
    ASSERT_NOT_NULL(diag);
    ASSERT_EQ(1u, diag->missing_count);
    ASSERT_EQ(0u, diag->outdated_count);
    ASSERT_TRUE(
        (diag->entries[0].status_flags &
         NMO_PLUGIN_DEP_STATUS_MISSING) != 0);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(plugin_diagnostics, custom_category_accepts_registered_plugin) {
    nmo_context_desc_t desc = {0};
    nmo_context_t *ctx = nmo_context_create(&desc);
    ASSERT_NOT_NULL(ctx);

    nmo_extension_registry_t *registry =
        nmo_context_get_extension_registry(ctx);
    ASSERT_NOT_NULL(registry);

    nmo_extension_plugin_t plugin = make_plugin(
        "WildcardCategory",
        TEST_GUID_B,
        7,
        NMO_PLUGIN_MANAGER_DLL);
    ASSERT_EQ(
        NMO_OK,
        nmo_extension_registry_register_static(registry, &plugin, 1));

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_plugin_dep_t dep = {
        .guid = TEST_GUID_B,
        .category = NMO_PLUGIN_CUSTOM_DLL,
        .version = 1
    };
    ASSERT_EQ(NMO_OK, nmo_document_internal_set_plugin_dependencies(document, &dep, 1));

    const nmo_plugin_diagnostics_t *diag =
        nmo_document_get_plugin_diagnostics(document);
    ASSERT_NOT_NULL(diag);
    ASSERT_EQ(0u, diag->missing_count);
    ASSERT_EQ(0u, diag->outdated_count);
    ASSERT_EQ(0u, diag->entries[0].status_flags);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST(plugin_diagnostics, registered_plugin_name_is_optional) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);

    nmo_extension_registry_t *registry =
        nmo_context_get_extension_registry(ctx);
    ASSERT_NOT_NULL(registry);

    nmo_extension_plugin_t plugin = make_plugin(
        NULL,
        TEST_GUID_B,
        7,
        NMO_PLUGIN_MANAGER_DLL);
    ASSERT_EQ(
        NMO_OK,
        nmo_extension_registry_register_static(registry, &plugin, 1));

    nmo_document_t *document = nmo_document_create(ctx, NULL);
    ASSERT_NOT_NULL(document);

    nmo_plugin_dep_t dep = {
        .guid = TEST_GUID_B,
        .category = NMO_PLUGIN_MANAGER_DLL,
        .version = 7,
    };
    ASSERT_EQ(NMO_OK, nmo_document_internal_set_plugin_dependencies(document, &dep, 1));

    const nmo_plugin_diagnostics_t *diag =
        nmo_document_get_plugin_diagnostics(document);
    ASSERT_NOT_NULL(diag);
    ASSERT_EQ(1u, diag->entry_count);
    ASSERT_EQ(0u, diag->missing_count);
    ASSERT_NULL(diag->entries[0].resolved_name);

    nmo_document_release(document);
    nmo_context_release(ctx);
}

TEST_MAIN_BEGIN()
    REGISTER_TEST(plugin_diagnostics, missing_plugin_sets_status_flags);
    REGISTER_TEST(plugin_diagnostics, outdated_plugin_marks_version);
    REGISTER_TEST(plugin_diagnostics, mismatched_category_is_unsatisfied);
    REGISTER_TEST(plugin_diagnostics, custom_category_accepts_registered_plugin);
    REGISTER_TEST(plugin_diagnostics, registered_plugin_name_is_optional);
TEST_MAIN_END()

