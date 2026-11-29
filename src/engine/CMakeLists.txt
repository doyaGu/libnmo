# Engine component: the behavior engine, which runs the behavior graphs of a
# document frame by frame. It builds on the core library (nmo); the core does
# not depend on it. Consumers link nmo::engine (target nmo_engine).

# kernel/: the CK2 runtime the graphs run in: the world and frame driver, the
# behavior graph machine, parameters, modules and copies, checkpoints, scenes,
# the scene graph, the subsystem table and the manager hooks the block packs
# (src/bb) add theirs through. Subsystems that are not this live in their own
# directories beside it. The engine registers no blocks.
# audio/: the sound and MIDI managers, which the kernel reaches through the
# subsystem table and engine_audio.h / engine_midi.h.
# operations/: the Parameter Operations the engine runs itself, which the
# parameter code reaches through engine_operations.h.
# render/: the render state blocks change (materials, meshes, 2D entities, 3D
# sprites, texture images) and the frame a host draws (engine_render*.h).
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
    kernel/spatial/affine.c
    kernel/array.c
    kernel/array_ports.c
    kernel/spatial/group_queries.c
    kernel/attributes.c
    kernel/block.c
    kernel/expression.c
    kernel/block_ports.c
    kernel/behavior_lifetime.c
    kernel/billboard.c
    kernel/camera.c
    kernel/light.c
    kernel/lightmap.c
    kernel/environment.c
    kernel/sky.c
    kernel/scene_effects/manager.c
    kernel/scene_effects/sky_prism.c
    kernel/scene_effects/floor_projection.c
    kernel/scene_effects/toolbox_scene.c
    kernel/build.c
    kernel/copy.c
    kernel/curve.c
    kernel/curve_properties.c
    kernel/curve_points.c
    kernel/curvepoint_properties.c
    kernel/database/manager.c
    kernel/database/tables.c
    kernel/engine.c
    kernel/spatial/entity_queries.c
    kernel/files.c
    kernel/host.c
    kernel/input.c
    kernel/input_text.c
    kernel/interface/manager.c
    kernel/interface/game_info.c
    kernel/interface/arrays.c
    kernel/interface/display.c
    kernel/manager.c
    kernel/animation.c
    kernel/animation_keys.c
    kernel/animation_recording.c
    kernel/animation_clock.c
    kernel/animation_binding.c
    kernel/animation_share.c
    kernel/animation_control.c
    kernel/animation_blend.c
    kernel/animation_merge.c
    kernel/checkpoint.c
    kernel/character.c
    kernel/character_floor.c
    kernel/floor.c
    kernel/floor_shadow.c
    kernel/collision/geometry.c
    kernel/collision/ray_query.c
    kernel/collision/floor_motion.c
    kernel/collision/manager.c
    kernel/collision/motion.c
    kernel/collision/nodal_path.c
    kernel/grid/layers.c
    kernel/grid/path.c
    kernel/grid/slide.c
    kernel/grid/storage.c
    kernel/kinematic.c
    kernel/keyed_animation.c
    kernel/lifecycle.c
    kernel/morph.c
    kernel/material.c
    kernel/mesh_edit.c
    kernel/mesh_deform.c
    kernel/mesh_morph.c
    kernel/mesh_join.c
    kernel/mesh_lighting.c
    kernel/lod.c
    kernel/mesh_material.c
    kernel/mesh_mapping.c
    kernel/mesh_shading.c
    kernel/mesh_waves.c
    kernel/screen_mapping.c
    kernel/bitmap_edit.c
    kernel/bitmap_effects.c
    kernel/media.c
    kernel/motor_sound.c
    kernel/movie.c
    kernel/message.c
    kernel/module.c
    kernel/module_cache.c
    kernel/spatial/object_hierarchy.c
    kernel/owner.c
    kernel/param.c
    kernel/param_text.c
    kernel/parameter_sources.c
    kernel/physics/runtime.c
    kernel/portal.c
    kernel/portal_visibility.c
    kernel/spatial/place_fit.c
    kernel/particles/manager.c
    kernel/particles/emission.c
    kernel/particles/evolution.c
    kernel/particles/interactors.c
    kernel/particles/deflectors.c
    kernel/particles/render.c
    kernel/projection.c
    kernel/registry.c
    kernel/render_overlay.c
    kernel/sprite_coordinates.c
    kernel/subsystems.c
    kernel/texture_files.c
    kernel/render_effects/manager.c
    kernel/render_effects/entities.c
    kernel/render_effects/overlays.c
    kernel/render_effects/geometry.c
    kernel/render_effects/marks.c
    kernel/render_effects/mesh_effects.c
    kernel/render_effects/planes.c
    kernel/render_effects/passes.c
    kernel/render_effects/projected_decal.c
    kernel/render_effects/projected_shadows.c
    kernel/render_effects/scene_draw_queue.c
    kernel/render_effects/stencil_shadows.c
    kernel/font.c
    kernel/run.c
    kernel/scene.c
    kernel/scene_membership.c
    kernel/schedule.c
    kernel/synchro.c
    kernel/time.c
    kernel/toolbox_state.c
    kernel/spatial/transform.c
    kernel/transition.c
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
set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/kernel/curve.c"
    "${CMAKE_CURRENT_SOURCE_DIR}/kernel/animation.c"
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
