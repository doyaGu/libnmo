# Engine component: the behavior engine, which runs the behavior graphs of a
# document frame by frame. It builds on the core library (nmo); the core does
# not depend on it. Consumers link nmo::engine (target nmo_engine).

# core/: the CK2 runtime the graphs run in, its managers and the manager hooks
# the block packs (src/bb) add theirs through. The engine registers no blocks.
# audio/: the sound and MIDI managers, which the core reaches through the
# subsystem table and engine_audio.h / engine_midi.h.
# operations/: the Parameter Operations the engine runs itself, which the
# parameter code reaches through engine_operations.h.
# render/: the render state blocks change (materials, meshes, 2D entities, 3D
# sprites, texture images) and the frame a host draws (engine_render*.h).
# store/: the libnmo operations the engine needs that libnmo does not publish
# (engine_store.h); the only engine code that includes libnmo's internals.
set(NMO_ENGINE_SOURCES
    audio/midi.c
    audio/sound.c
    audio/sound_control.c
    operations/dispatch.c
    operations/operations.c
    operations/query.c
    operations/values.c
    render/entities2d.c
    render/frame.c
    render/materials.c
    render/meshes.c
    render/sprites3d.c
    render/textures.c
    store/store.c
    core/affine.c
    core/array.c
    core/array_ports.c
    core/group_queries.c
    core/attributes.c
    core/block.c
    core/expression.c
    core/block_ports.c
    core/behavior_lifetime.c
    core/billboard.c
    core/camera.c
    core/light.c
    core/lightmap.c
    core/environment.c
    core/sky.c
    core/scene_effects/manager.c
    core/scene_effects/sky_prism.c
    core/scene_effects/floor_projection.c
    core/scene_effects/toolbox_scene.c
    core/build.c
    core/copy.c
    core/curve.c
    core/curve_properties.c
    core/curve_points.c
    core/curvepoint_properties.c
    core/database/manager.c
    core/database/tables.c
    core/engine.c
    core/entity_queries.c
    core/files.c
    core/host.c
    core/input.c
    core/input_text.c
    core/interface/manager.c
    core/interface/game_info.c
    core/interface/arrays.c
    core/interface/display.c
    core/manager.c
    core/animation.c
    core/animation_keys.c
    core/animation_recording.c
    core/animation_clock.c
    core/animation_binding.c
    core/animation_share.c
    core/animation_control.c
    core/animation_blend.c
    core/animation_merge.c
    core/checkpoint.c
    core/character.c
    core/character_floor.c
    core/floor.c
    core/floor_shadow.c
    core/collision/geometry.c
    core/collision/ray_query.c
    core/collision/floor_motion.c
    core/collision/manager.c
    core/collision/motion.c
    core/collision/nodal_path.c
    core/grid/layers.c
    core/grid/path.c
    core/grid/slide.c
    core/grid/storage.c
    core/kinematic.c
    core/keyed_animation.c
    core/lifecycle.c
    core/morph.c
    core/material.c
    core/mesh_edit.c
    core/mesh_deform.c
    core/mesh_morph.c
    core/mesh_join.c
    core/mesh_lighting.c
    core/lod.c
    core/mesh_material.c
    core/mesh_mapping.c
    core/mesh_shading.c
    core/mesh_waves.c
    core/screen_mapping.c
    core/bitmap_edit.c
    core/bitmap_effects.c
    core/media.c
    core/motor_sound.c
    core/movie.c
    core/message.c
    core/module.c
    core/object_hierarchy.c
    core/owner.c
    core/param.c
    core/param_text.c
    core/parameter_sources.c
    core/physics/runtime.c
    core/portal.c
    core/portal_visibility.c
    core/place_fit.c
    core/particles/manager.c
    core/particles/emission.c
    core/particles/evolution.c
    core/particles/interactors.c
    core/particles/deflectors.c
    core/particles/render.c
    core/projection.c
    core/registry.c
    core/render_overlay.c
    core/sprite_coordinates.c
    core/subsystems.c
    core/texture_files.c
    core/render_effects/manager.c
    core/render_effects/entities.c
    core/render_effects/overlays.c
    core/render_effects/geometry.c
    core/render_effects/marks.c
    core/render_effects/mesh_effects.c
    core/render_effects/planes.c
    core/render_effects/passes.c
    core/render_effects/projected_decal.c
    core/render_effects/projected_shadows.c
    core/render_effects/scene_draw_queue.c
    core/render_effects/stencil_shadows.c
    core/font.c
    core/run.c
    core/scene.c
    core/scene_membership.c
    core/schedule.c
    core/synchro.c
    core/time.c
    core/toolbox_state.c
    core/transform.c
    core/transition.c
)
list(TRANSFORM NMO_ENGINE_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")

if(NMO_BUILD_SHARED)
    # A shared build is a single library: the component compiles into nmo, and
    # nmo_engine is an interface target so consumers link it the same way.
    target_sources(nmo PRIVATE ${NMO_ENGINE_SOURCES})
    add_library(nmo_engine INTERFACE)
    target_link_libraries(nmo_engine INTERFACE nmo)
    set(NMO_ENGINE_PC_LIBS "")
else()
    add_library(nmo_engine STATIC ${NMO_ENGINE_SOURCES})
    target_link_libraries(nmo_engine PUBLIC nmo)
    set(NMO_ENGINE_PC_LIBS "-lnmo_engine")
endif()
# Curve and pose results are exposed directly to scripts. Keep the same
# rounding boundaries as NeMo2's Hermite and quaternion calculations.
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/core/curve.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/core/animation.c"
    TARGET_DIRECTORY nmo nmo_engine
    PROPERTIES COMPILE_OPTIONS "$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-ffp-contract=off>")
add_library(nmo::engine ALIAS nmo_engine)
set_target_properties(nmo_engine PROPERTIES EXPORT_NAME engine)

install(TARGETS nmo_engine EXPORT libnmoTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

# pkg-config: libnmo-engine requires libnmo.
configure_file("${PROJECT_SOURCE_DIR}/cmake/libnmo-engine.pc.in"
    "${PROJECT_BINARY_DIR}/libnmo-engine.pc" @ONLY)
install(FILES "${PROJECT_BINARY_DIR}/libnmo-engine.pc"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
)
