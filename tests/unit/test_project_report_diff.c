#include "test_framework.h"

#include "object/nmo_class_ids.h"
#include "object/nmo_context.h"
#include "document/nmo_save_options.h"
#include "project/nmo_asset_plan.h"
#include "project/nmo_project_executor.h"
#include "project/nmo_project_plan.h"
#include "project/nmo_scene_authoring.h"

#include <stdio.h>

static bool cancel_after_write(void *user, nmo_save_phase_t phase, float progress, const char *text)
{
    (void)user;
    (void)text;
    return phase != NMO_SAVE_PHASE_POST_HOOKS || progress < 1.0f;
}

TEST(project_report_diff, reports_created_scene_object_and_asset)
{
    const char *sound_path = "test_project_report_sound.wav";
    const char *output_path = "test_project_report_diff.cmo";
    remove(sound_path);
    remove(output_path);
    const char *neighbor = "test_project_report_diff.cmo.tmp";
    FILE *sentinel = fopen(neighbor, "wb");
    ASSERT_NOT_NULL(sentinel);
    fputs("independent", sentinel);
    fclose(sentinel);
    FILE *sound_file = fopen(sound_path, "wb");
    ASSERT_NOT_NULL(sound_file);
    fputs("RIFF", sound_file);
    fclose(sound_file);

    nmo_project_plan_t *plan = NULL;
    uint32_t scene = 0u;
    uint32_t cube = 0u;
    uint32_t sound = 0u;
    uint32_t animation = 0u;
    nmo_project_report_t report;
    nmo_project_report_t write_report;
    float position_keys[] = {
        0.0f, 1.0f, 2.0f, 3.0f,
        1.0f, 4.0f, 5.0f, 6.0f,
    };
    nmo_objanim_controller_t controllers[] = {
        {
            .type = 1669088001u,
            .key_count = 2u,
            .data_size = sizeof(position_keys),
            .data = position_keys,
        },
    };
    float morph_payload[] = {
        1.0f, 2.0f, 3.0f,
        4.0f, 5.0f, 6.0f,
    };
    nmo_objanim_morph_key_t morph_keys[] = {
        {
            .time_step = 0.5f,
            .data_size = sizeof(morph_payload),
            .data = morph_payload,
        },
    };

    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_document_name(plan, "Diff"));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_scene(plan, "Level", &scene));
    nmo_project_object_spec_t cube_spec = {
        .scene_handle = scene,
        .class_id = NMO_CID_3DENTITY,
        .name = "Cube",
        .flags = NMO_PROJECT_OBJECT_FLAG_ACTIVE,
    };
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_object(plan, &cube_spec, &cube));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_set_primitive_mesh(
                  plan,
                  cube,
                  NMO_PRIMITIVE_CUBE));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_set_material_diffuse(
                  plan,
                  cube,
                  1.0f,
                  0.0f,
                  0.0f,
                  1.0f));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_set_material_ambient(
                  plan,
                  cube,
                  0.1f,
                  0.2f,
                  0.3f,
                  1.0f));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_set_material_specular_power(plan, cube, 8.0f));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_object(
                  plan,
                  &(nmo_project_object_spec_t){
                      .class_id = NMO_CID_WAVESOUND,
                      .name = "Sound",
                  },
                  &sound));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_wavesound_file(
                          plan,
                          sound,
                          sound_path));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_wavesound_attached_object(
                          plan,
                          sound,
                          cube));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_add_object(
                  plan,
                  &(nmo_project_object_spec_t){
                      .class_id = NMO_CID_OBJECTANIMATION,
                      .name = "Animation",
                  },
                  &animation));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_set_object_animation(
                  plan,
                  animation,
                  cube,
                  CKOBJANIM_FORMAT_NEWDATA,
                  false,
                  0.0f,
                  0.0f,
                  0.0f,
                  false,
                  0u,
                  true,
                  1.25f));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_set_object_animation_controllers(
                  plan,
                  animation,
                  controllers,
                  sizeof(controllers) / sizeof(controllers[0])));
    ASSERT_EQ(NMO_OK,
              nmo_project_plan_set_object_animation_morph_keys(
                  plan,
                  animation,
                  morph_keys,
                  sizeof(morph_keys) / sizeof(morph_keys[0])));

    nmo_project_report_init(&report);
    ASSERT_EQ(NMO_OK, nmo_project_executor_execute_dry_run(plan, &report));
    ASSERT_TRUE(report.ok);
    ASSERT_TRUE(report.dry_run);
    ASSERT_TRUE(nmo_project_report_diff_has_created_scene(&report, "Level"));
    ASSERT_TRUE(nmo_project_report_diff_has_created_object(&report, "Cube"));
    ASSERT_TRUE(nmo_project_report_diff_has_created_asset(&report, "Cube_Mesh"));
    ASSERT_TRUE(nmo_project_report_diff_has_created_asset(&report, "Cube_Material"));
    ASSERT_EQ(3u, report.evidence.object_count);
    ASSERT_EQ(cube, report.evidence.objects[0].plan_handle);
    ASSERT_EQ(0u, report.evidence.objects[0].object_id);
    ASSERT_EQ(NMO_CID_3DENTITY, report.evidence.objects[0].class_id);
    ASSERT_STR_EQ("Cube", report.evidence.objects[0].name);
    ASSERT_EQ(NMO_CID_WAVESOUND, report.evidence.objects[1].class_id);
    ASSERT_STR_EQ("Sound", report.evidence.objects[1].name);
    ASSERT_EQ(NMO_CID_OBJECTANIMATION, report.evidence.objects[2].class_id);
    ASSERT_STR_EQ("Animation", report.evidence.objects[2].name);
    ASSERT_EQ(2u, report.evidence.asset_binding_count);
    ASSERT_STR_EQ("Cube", report.evidence.asset_bindings[0].owner_name);
    ASSERT_STR_EQ("Cube_Mesh", report.evidence.asset_bindings[0].asset_name);
    ASSERT_STR_EQ("primitive_mesh", report.evidence.asset_bindings[0].kind);
    ASSERT_STR_EQ("Cube", report.evidence.asset_bindings[1].owner_name);
    ASSERT_STR_EQ("Cube_Material", report.evidence.asset_bindings[1].asset_name);
    ASSERT_STR_EQ("material", report.evidence.asset_bindings[1].kind);
    ASSERT_EQ(1u, report.evidence.material_channel_count);
    ASSERT_STR_EQ("Cube_Material", report.evidence.material_channels[0].material_name);
    ASSERT_TRUE(report.evidence.material_channels[0].has_diffuse);
    ASSERT_TRUE(report.evidence.material_channels[0].has_ambient);
    ASSERT_FALSE(report.evidence.material_channels[0].has_specular);
    ASSERT_FALSE(report.evidence.material_channels[0].has_emissive);
    ASSERT_TRUE(report.evidence.material_channels[0].has_specular_power);
    ASSERT_EQ(1u, report.evidence.sound_binding_count);
    ASSERT_STR_EQ("Sound", report.evidence.sound_bindings[0].name);
    ASSERT_STR_EQ(sound_path, report.evidence.sound_bindings[0].file);
    ASSERT_STR_EQ("Cube", report.evidence.sound_bindings[0].attached_object_name);
    ASSERT_EQ(1u, report.evidence.animation_binding_count);
    ASSERT_STR_EQ("Animation", report.evidence.animation_bindings[0].name);
    ASSERT_STR_EQ("Cube", report.evidence.animation_bindings[0].target_name);
    ASSERT_EQ(CKOBJANIM_FORMAT_NEWDATA,
              report.evidence.animation_bindings[0].format);
    ASSERT_TRUE(report.evidence.animation_bindings[0].has_length);
    ASSERT_FLOAT_EQ(1.25f, report.evidence.animation_bindings[0].length, 0.0001f);
    ASSERT_EQ(1u, report.evidence.animation_bindings[0].controller_count);
    ASSERT_NOT_NULL(report.evidence.animation_bindings[0].controllers);
    ASSERT_EQ(1669088001u,
              report.evidence.animation_bindings[0].controllers[0].type);
    ASSERT_EQ(sizeof(position_keys),
              report.evidence.animation_bindings[0].controllers[0].data_size);
    ASSERT_EQ(1u, report.evidence.animation_bindings[0].morph_key_count);
    ASSERT_NOT_NULL(report.evidence.animation_bindings[0].morph_keys);
    ASSERT_FLOAT_EQ(
        0.5f,
        report.evidence.animation_bindings[0].morph_keys[0].time_step,
        0.0001f);
    ASSERT_EQ(sizeof(morph_payload),
              report.evidence.animation_bindings[0].morph_keys[0].data_size);

    nmo_project_report_init(&write_report);
    nmo_context_t *ctx = nmo_context_create(NULL);
    ASSERT_NOT_NULL(ctx);
    FILE *previous = fopen(output_path, "wb");
    ASSERT_NOT_NULL(previous);
    fputs("old", previous);
    fclose(previous);
    nmo_save_options_t options = nmo_save_options_default();
    options.allow_cancel = true;
    options.progress_fn = cancel_after_write;
    ASSERT_EQ(NMO_ERR_CANCELLED, nmo_project_executor_execute_to_file_ex(
        ctx, plan, output_path, &options, NULL, NULL, &write_report));
    ASSERT_FALSE(write_report.evidence.post_load_checked);
    previous = fopen(output_path, "rb");
    ASSERT_NOT_NULL(previous);
    char old[4] = {0};
    ASSERT_EQ(3u, fread(old, 1, sizeof(old), previous));
    ASSERT_STR_EQ("old", old);
    fclose(previous);
    nmo_context_release(ctx);

    ASSERT_EQ(NMO_OK,
              nmo_project_executor_execute_to_file(plan, output_path, &write_report));
    ASSERT_TRUE(write_report.ok);
    ASSERT_TRUE(write_report.evidence.post_save_validate_ok);
    sentinel = fopen(neighbor, "rb");
    ASSERT_NOT_NULL(sentinel);
    char bytes[32] = {0};
    ASSERT_EQ(11u, fread(bytes, 1, sizeof(bytes), sentinel));
    ASSERT_STR_EQ("independent", bytes);
    fclose(sentinel);
    remove(neighbor);
    ASSERT_FALSE(write_report.dry_run);
    ASSERT_EQ(report.document_diff.created.count,
              write_report.document_diff.created.count);
    ASSERT_EQ(report.scene_diff.created.count,
              write_report.scene_diff.created.count);
    ASSERT_EQ(report.object_diff.created.count,
              write_report.object_diff.created.count);
    ASSERT_EQ(report.asset_diff.created.count,
              write_report.asset_diff.created.count);
    ASSERT_EQ(report.script_diff.created.count,
              write_report.script_diff.created.count);
    ASSERT_EQ(report.manager_diff.created.count,
              write_report.manager_diff.created.count);
    ASSERT_EQ(report.evidence.object_count, write_report.evidence.object_count);
    ASSERT_EQ(report.evidence.asset_binding_count,
              write_report.evidence.asset_binding_count);
    ASSERT_EQ(report.evidence.material_channel_count,
              write_report.evidence.material_channel_count);
    ASSERT_EQ(report.evidence.sound_binding_count,
              write_report.evidence.sound_binding_count);
    ASSERT_EQ(report.evidence.animation_binding_count,
              write_report.evidence.animation_binding_count);
    ASSERT_STR_EQ(report.evidence.objects[0].name,
                  write_report.evidence.objects[0].name);
    ASSERT_EQ(0u, report.evidence.objects[0].object_id);
    ASSERT_NE(0u, write_report.evidence.objects[0].object_id);
    ASSERT_FALSE(report.evidence.post_load_checked);
    ASSERT_TRUE(write_report.evidence.post_load_checked);
    ASSERT_TRUE(write_report.evidence.post_load_ok);

    nmo_project_report_dispose(&write_report);
    nmo_project_report_dispose(&report);
    nmo_project_plan_destroy(plan);
    remove(output_path);
    remove(sound_path);
}

typedef struct report_oom_tracker {
    size_t alloc_calls;
    size_t fail_at;
    size_t live_allocs;
} report_oom_tracker_t;

static void *report_oom_alloc(void *user_data, size_t size, size_t alignment)
{
    (void)alignment;
    report_oom_tracker_t *tracker = (report_oom_tracker_t *)user_data;
    tracker->alloc_calls++;
    if (tracker->fail_at != 0u && tracker->alloc_calls == tracker->fail_at) {
        return NULL;
    }
    void *ptr = malloc(size > 0u ? size : 1u);
    if (ptr) {
        tracker->live_allocs++;
    }
    return ptr;
}

static void report_oom_free(void *user_data, void *ptr)
{
    report_oom_tracker_t *tracker = (report_oom_tracker_t *)user_data;
    if (ptr) {
        ASSERT_TRUE(tracker->live_allocs > 0u);
        tracker->live_allocs--;
        free(ptr);
    }
}

TEST(project_report_diff, project_report_oom_mid_loop_leaves_zero_leaks_and_clean_state)
{
    const char *sound_path = "test_project_report_oom_sound.wav";
    remove(sound_path);
    FILE *sound_file = fopen(sound_path, "wb");
    ASSERT_NOT_NULL(sound_file);
    fputs("RIFF", sound_file);
    fclose(sound_file);

    nmo_project_plan_t *plan = NULL;
    uint32_t scene = 0u;
    uint32_t cube = 0u;
    uint32_t sound = 0u;
    uint32_t animation = 0u;
    float position_keys[] = {0.0f, 1.0f, 2.0f, 3.0f};
    nmo_objanim_controller_t controllers[] = {
        {.type = 1669088001u, .key_count = 1u, .data_size = sizeof(position_keys), .data = position_keys},
    };
    float morph_payload[] = {1.0f, 2.0f, 3.0f};
    nmo_objanim_morph_key_t morph_keys[] = {
        {.time_step = 0.5f, .data_size = sizeof(morph_payload), .data = morph_payload},
    };

    ASSERT_EQ(NMO_OK, nmo_project_plan_create(&plan));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_document_name(plan, "OomDiff"));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_scene(plan, "Level", &scene));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_object(
        plan,
        &(nmo_project_object_spec_t){.scene_handle = scene, .class_id = NMO_CID_3DENTITY, .name = "Cube"},
        &cube));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_material_diffuse(plan, cube, 1.0f, 0.0f, 0.0f, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_object(
        plan, &(nmo_project_object_spec_t){.class_id = NMO_CID_WAVESOUND, .name = "Sound"}, &sound));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_wavesound_file(plan, sound, sound_path));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_wavesound_attached_object(plan, sound, cube));
    ASSERT_EQ(NMO_OK, nmo_project_plan_add_object(
        plan, &(nmo_project_object_spec_t){.class_id = NMO_CID_OBJECTANIMATION, .name = "Anim"}, &animation));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_animation(
        plan, animation, cube, CKOBJANIM_FORMAT_NEWDATA, false, 0.0f, 0.0f, 0.0f, false, 0u, true, 1.0f));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_animation_controllers(plan, animation, controllers, 1u));
    ASSERT_EQ(NMO_OK, nmo_project_plan_set_object_animation_morph_keys(plan, animation, morph_keys, 1u));

    report_oom_tracker_t probe = {0u, 0u, 0u};
    nmo_allocator_t probe_alloc = nmo_allocator_custom(report_oom_alloc, report_oom_free, &probe);
    nmo_project_report_t report;
    nmo_project_report_init_with_allocator(&report, &probe_alloc);
    ASSERT_EQ(NMO_OK, nmo_project_executor_execute_dry_run(plan, &report));
    ASSERT_TRUE(report.ok);
    const size_t total_allocs = probe.alloc_calls;
    ASSERT_TRUE(total_allocs > 10u);
    nmo_project_report_dispose(&report);
    ASSERT_EQ(0u, probe.live_allocs);

    for (size_t fail_at = 1u; fail_at <= total_allocs; ++fail_at) {
        report_oom_tracker_t tracker = {0u, fail_at, 0u};
        nmo_allocator_t oom_alloc = nmo_allocator_custom(report_oom_alloc, report_oom_free, &tracker);
        nmo_project_report_init_with_allocator(&report, &oom_alloc);
        ASSERT_EQ(NMO_ERR_NOMEM, nmo_project_executor_execute_dry_run(plan, &report));
        ASSERT_FALSE(report.ok);
        ASSERT_EQ(0u, report.document_diff.created.count);
        ASSERT_EQ(0u, report.scene_diff.created.count);
        ASSERT_EQ(0u, report.object_diff.created.count);
        ASSERT_EQ(0u, report.asset_diff.created.count);
        ASSERT_EQ(0u, report.script_diff.created.count);
        ASSERT_EQ(0u, report.group_diff.created.count);
        ASSERT_EQ(0u, report.evidence.object_count);
        ASSERT_EQ(0u, report.evidence.asset_binding_count);
        ASSERT_EQ(0u, report.evidence.material_channel_count);
        ASSERT_EQ(0u, report.evidence.sound_binding_count);
        ASSERT_EQ(0u, report.evidence.animation_binding_count);
        nmo_project_report_dispose(&report);
        ASSERT_EQ(0u, tracker.live_allocs);
    }

    nmo_project_plan_destroy(plan);
    remove(sound_path);
}

TEST_MAIN_BEGIN()
REGISTER_TEST(project_report_diff, reports_created_scene_object_and_asset);
REGISTER_TEST(project_report_diff, project_report_oom_mid_loop_leaves_zero_leaks_and_clean_state);
TEST_MAIN_END()
