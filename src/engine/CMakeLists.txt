# Engine component: the behavior engine, which runs the behavior graphs of a
# document frame by frame. It builds on the core library (nmo); the core does
# not depend on it. Consumers link nmo::engine (target nmo_engine).

# kernel/: the CK2 runtime the graphs run in, in layers (kernel_layers in
# tests/layering_audit.cmake): base/ (containers, trace, text, colors),
# object/ (modules, objects, classes, object kinds, attributes, arrays,
# parameters, 2D curve values, managers, host), entity3d/ (3D entities: their
# matrices, hierarchy, curves, geometry and frustum queries), graph/ (the
# behavior graph machine: blocks, messages, scheduling, time) and world/ (the
# engine, its frames, scenes, copies and checkpoints). It reaches everything
# else through the managers (CKBaseManager) and object kinds: the block packs (src/bb) add theirs, and modules.c, the
# engine's composition and the only file that names a module, adds the
# modules'. What is not the kernel lives in a directory of its own beside it.
# The engine registers no blocks.
# audio/: the sound and MIDI managers, which the kernel reaches through their
# managers and engine_audio.h / engine_audio_midi.h.
# operations/: the Parameter Operations the engine runs itself, which the
# parameter code reaches through engine_operations.h.
# The objects' own run time data, one module per class before the render
# state: texture/ (textures, bitmap slots, movies), material/, mesh/ (meshes as
# blocks change them, and the meshes the engine makes).
# render/: the render context blocks change (settings, viewport, the draw list,
# screen quads, view tints), which 3D sprites (sprite3d/) and 2D entities and
# sprites (entity2d/) draw into.
# frame/: the frame a host draws, assembled from the render state, cameras,
# lights and portals (engine_frame.h).
# The other modules, one directory each: animation/ (animations, keyed
# animations, morphs, characters), kinematic/, collision/, physics/, grid/,
# floor/, lighting/ (lights, lightmaps, floor shadows), visibility/ (portals,
# LOD), view/ (cameras, projection, billboards, screen mapping), mesh_edit/
# (what blocks do to meshes), media/ (fonts, bitmap edits and effects, texture
# files), particles/, render_effects/, scene_effects/ (sky, environment),
# input/, database/, interface/.
# A part reaches another through the engine-wide headers here (engine_*.h)
# and the managers, never through a header in its directory.
# engine_<module>[_x].h declares only the module's functions, the others only
# the kernel's (tests/layering_calls_audit.py).
set(NMO_ENGINE_SOURCES
    modules.c
    audio/midi.c
    audio/sound.c
    audio/sound_control.c
    operations/dispatch.c
    operations/operations.c
    operations/query.c
    operations/values.c
    entity2d/entities2d.c
    entity2d/entity2d_api.c
    render/state.c
    frame/frame.c
    material/materials.c
    material/material_properties.c
    mesh/meshes.c
    sprite3d/sprites3d.c
    texture/textures.c
    kernel/entity3d/affine.c
    kernel/object/array.c
    kernel/graph/array_ports.c
    kernel/entity3d/group_queries.c
    kernel/object/attributes.c
    kernel/graph/block.c
    kernel/graph/expression.c
    kernel/graph/block_ports.c
    kernel/graph/behavior_lifetime.c
    view/billboard.c
    view/camera.c
    lighting/light.c
    lighting/lightmap.c
    scene_effects/environment.c
    scene_effects/sky.c
    scene_effects/manager.c
    scene_effects/sky_prism.c
    scene_effects/floor_projection.c
    scene_effects/toolbox_scene.c
    kernel/object/build.c
    kernel/world/copy.c
    kernel/object/curve2d.c
    kernel/entity3d/curve_properties.c
    kernel/entity3d/curve_points.c
    kernel/entity3d/curvepoint_properties.c
    database/manager.c
    database/tables.c
    kernel/world/engine.c
    kernel/entity3d/entity_queries.c
    kernel/object/files.c
    kernel/object/host.c
    input/input.c
    input/text.c
    interface/manager.c
    interface/game_info.c
    interface/arrays.c
    interface/display.c
    kernel/object/manager.c
    animation/animation.c
    animation/keys.c
    animation/recording.c
    animation/clock.c
    animation/binding.c
    animation/share.c
    animation/control.c
    animation/blend.c
    animation/merge.c
    kernel/world/checkpoint.c
    animation/character.c
    floor/character_floor.c
    floor/floor.c
    lighting/floor_shadow.c
    collision/geometry.c
    collision/ray_query.c
    collision/floor_motion.c
    collision/manager.c
    collision/motion.c
    collision/nodal_path.c
    grid/layers.c
    grid/path.c
    grid/slide.c
    grid/storage.c
    kinematic/kinematic.c
    animation/keyed_animation.c
    kernel/world/lifecycle.c
    animation/morph.c
    mesh_edit/edit.c
    mesh_edit/deform.c
    mesh_edit/morph.c
    mesh_edit/join.c
    mesh_edit/lighting.c
    visibility/lod.c
    mesh_edit/material.c
    mesh_edit/mapping.c
    mesh_edit/shading.c
    mesh_edit/waves.c
    view/screen_mapping.c
    media/bitmap_edit.c
    media/bitmap_effects.c
    texture/texture_state.c
    audio/motor_sound.c
    texture/movie.c
    kernel/graph/message.c
    kernel/object/module.c
    kernel/object/module_cache.c
    kernel/entity3d/object_hierarchy.c
    kernel/object/object_visibility.c
    kernel/object/object_kind.c
    kernel/object/classes.c
    kernel/base/containers.c
    kernel/base/trace.c
    kernel/base/text.c
    kernel/base/color.c
    kernel/graph/owner.c
    kernel/object/param.c
    kernel/object/param_text.c
    kernel/object/parameter_sources.c
    physics/runtime.c
    visibility/portal.c
    visibility/portal_visibility.c
    visibility/place_fit.c
    particles/manager.c
    particles/emission.c
    particles/evolution.c
    particles/interactors.c
    particles/deflectors.c
    particles/render.c
    view/projection.c
    kernel/object/registry.c
    render/overlay.c
    view/sprite_coordinates.c
    media/texture_files.c
    render_effects/manager.c
    render_effects/entities.c
    render_effects/overlays.c
    render_effects/geometry.c
    render_effects/marks.c
    render_effects/mesh_effects.c
    render_effects/planes.c
    render_effects/passes.c
    render_effects/projected_decal.c
    render_effects/projected_shadows.c
    render_effects/scene_draw_queue.c
    render_effects/stencil_shadows.c
    media/font.c
    kernel/world/run.c
    kernel/world/scene.c
    kernel/world/scene_membership.c
    kernel/graph/schedule.c
    kernel/graph/synchro.c
    kernel/graph/time.c
    kernel/graph/toolbox_state.c
    kernel/entity3d/transform.c
    kernel/entity3d/frustum.c
    animation/transition.c
)
list(TRANSFORM NMO_ENGINE_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
# src/region: the fixed-address storage the engine's world lives in and the
# checkpoint images of it, which the IVP adapter's images reuse the patches of.
if(NMO_ENABLE_CHECKPOINTS)
    list(APPEND NMO_ENGINE_SOURCES
        "${PROJECT_SOURCE_DIR}/src/region/memory_region.c"
        "${PROJECT_SOURCE_DIR}/src/region/region_patch.c"
        "${PROJECT_SOURCE_DIR}/src/region/checkpoint_words.c"
        $<TARGET_OBJECTS:nmo_lz4_objects>)
endif()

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
# A path that no longer exists would drop the option silently, so check them.
set(NMO_ENGINE_EXACT_MATH_SOURCES kernel/object/curve2d.c animation/animation.c)
list(TRANSFORM NMO_ENGINE_EXACT_MATH_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
foreach(source IN LISTS NMO_ENGINE_EXACT_MATH_SOURCES)
    if(NOT EXISTS "${source}")
        message(FATAL_ERROR "NMO_ENGINE_EXACT_MATH_SOURCES names a missing file: ${source}")
    endif()
endforeach()
set_source_files_properties(${NMO_ENGINE_EXACT_MATH_SOURCES}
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
