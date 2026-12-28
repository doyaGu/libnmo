# Engine component: the behavior engine, which runs the behavior graphs of a
# document frame by frame. It builds on the core library (nmo); the core does
# not depend on it. Consumers link nmo::engine (target nmo_engine).

# Layout. kernel/ is the CK2 runtime the graphs run in, in layers (kernel_layers in
# tests/layering_audit.cmake): base/ (containers, trace, text, colors), object/
# (modules, objects, classes, object kinds, attributes, arrays, parameters, 2D
# curve values, managers, host), entity3d/ (3D entities: matrices, hierarchy,
# curves, geometry and frustum queries), graph/ (the behavior graph machine) and
# world/ (the engine, its frames, scenes, copies and checkpoints). It reaches
# everything else through the managers (CKBaseManager) and object kinds.
# The modules, one directory each, grouped by domain:
#   objects/   texture, material, mesh, sprite3d, entity2d: the classes' run time data
#   render/    context (the render context and draw list), view (cameras,
#              projection), lighting, visibility (portals, LOD), frame (the frame
#              a host draws), effects (render effects), environment (sky, scene
#              environment, floor projection)
#   motion/    animation (animations, characters), kinematic, collision, physics,
#              floor, grid
#   io/        input, audio (sound, MIDI), media (fonts, bitmap edits, texture files)
#   services/  database, interface, particles, operations (Parameter
#              Operations), mesh_edit (what blocks do to meshes)
# modules.c, the composition, is the one file that names the modules; it adds
# their managers and object kinds to every engine. engine_internal.h includes
# every part's public header.
# A part reaches another through its public headers (<module>.h, <module>_<x>.h,
# beside its code; any kernel header) and the managers, never a *_internal.h;
# each header declares only its part's functions, and each module keeps its
# state to itself (tests/layering_audit.cmake, tests/layering_calls_audit.py).
set(NMO_ENGINE_SOURCES
    modules.c
    io/audio/midi.c
    io/audio/sound.c
    io/audio/sound_control.c
    services/operations/dispatch.c
    services/operations/operations.c
    services/operations/query.c
    services/operations/query_scene.c
    services/operations/query_media.c
    services/operations/values.c
    objects/entity2d/entities2d.c
    objects/entity2d/entity2d_api.c
    render/context/state.c
    render/frame/frame.c
    objects/material/materials.c
    objects/material/material_properties.c
    objects/mesh/meshes.c
    objects/sprite3d/sprites3d.c
    objects/texture/textures.c
    kernel/entity3d/affine.c
    kernel/object/array.c
    kernel/object/array_ops.c
    kernel/object/group.c
    kernel/graph/array_ports.c
    kernel/entity3d/group_queries.c
    kernel/object/attributes.c
    kernel/graph/block.c
    kernel/graph/expression.c
    kernel/graph/block_ports.c
    kernel/graph/block_struct.c
    kernel/lifecycle/behavior_lifetime.c
    render/view/billboard.c
    render/view/camera.c
    render/lighting/light.c
    render/lighting/lightmap.c
    render/lighting/lightmap_generate.c
    render/environment/environment.c
    render/environment/sky.c
    render/environment/manager.c
    render/environment/sky_prism.c
    render/environment/floor_projection.c
    render/environment/toolbox_scene.c
    kernel/object/build.c
    kernel/lifecycle/copy.c
    kernel/object/curve2d.c
    kernel/entity3d/curve_properties.c
    kernel/entity3d/curve_points.c
    kernel/entity3d/curvepoint_properties.c
    kernel/lifecycle/engine.c
    kernel/lifecycle/export.c
    kernel/lifecycle/export_deps.c
    kernel/lifecycle/export_graph.c
    kernel/lifecycle/export_managers.c
    kernel/lifecycle/export_params.c
    kernel/lifecycle/export_scene.c
    kernel/lifecycle/export_sidecars.c
    kernel/lifecycle/load.c
    kernel/entity3d/entity_queries.c
    kernel/object/files.c
    kernel/object/host.c
    io/input/input.c
    io/input/text.c
    kernel/object/manager.c
    motion/animation/animation.c
    motion/animation/keys.c
    motion/animation/recording.c
    motion/animation/clock.c
    motion/animation/binding.c
    motion/animation/share.c
    motion/animation/control.c
    motion/animation/blend.c
    motion/animation/merge.c
    kernel/lifecycle/checkpoint.c
    motion/animation/character.c
    motion/floor/character_floor.c
    motion/floor/floor.c
    render/lighting/floor_shadow.c
    motion/collision/geometry.c
    motion/collision/ray_query.c
    motion/collision/floor_motion.c
    motion/collision/manager.c
    motion/collision/motion.c
    motion/collision/nodal_path.c
    motion/grid/layers.c
    motion/grid/path.c
    motion/grid/path_search.c
    motion/grid/path_follower.c
    motion/grid/slide.c
    motion/grid/storage.c
    motion/kinematic/kinematic.c
    motion/animation/keyed_animation.c
    kernel/lifecycle/lifecycle.c
    motion/animation/morph.c
    services/mesh_edit/edit.c
    services/mesh_edit/deform.c
    services/mesh_edit/morph.c
    services/mesh_edit/join.c
    services/mesh_edit/lighting.c
    render/visibility/lod.c
    services/mesh_edit/material.c
    services/mesh_edit/mapping.c
    services/mesh_edit/shading.c
    services/mesh_edit/waves.c
    render/view/screen_mapping.c
    io/media/bitmap_edit.c
    io/media/bitmap_effects.c
    objects/texture/texture_state.c
    objects/texture/texture_export.c
    objects/texture/movie.c
    kernel/graph/message.c
    kernel/object/module.c
    kernel/object/module_cache.c
    kernel/world/world.c
    kernel/world/storage.c
    kernel/world/storage_query.c
    kernel/entity3d/object_hierarchy.c
    kernel/object/object_visibility.c
    kernel/object/object_kind.c
    kernel/object/classes.c
    kernel/base/map.c
    kernel/base/trace.c
    kernel/object/message_types.c
    kernel/object/scenes.c
    kernel/lifecycle/owner.c
    kernel/object/param.c
    kernel/object/param_text.c
    kernel/object/parameter_sources.c
    motion/physics/runtime.c
    motion/physics/calls.c
    motion/physics/collisions.c
    render/visibility/portal.c
    render/visibility/portal_visibility.c
    render/visibility/place_fit.c
    services/particles/manager.c
    services/particles/emission.c
    services/particles/evolution.c
    services/particles/interactors.c
    services/particles/deflectors.c
    services/particles/render.c
    render/view/projection.c
    kernel/object/registry.c
    render/context/overlay.c
    render/view/sprite_coordinates.c
    io/media/texture_files.c
    render/effects/manager.c
    render/effects/entities.c
    render/effects/overlays.c
    render/effects/geometry.c
    render/effects/marks.c
    render/effects/mesh_effects.c
    render/effects/planes.c
    render/effects/passes.c
    render/effects/projected_decal.c
    render/effects/projected_shadows.c
    render/effects/scene_draw_queue.c
    render/effects/stencil_shadows.c
    io/media/font.c
    io/media/font_system.c
    kernel/lifecycle/run.c
    kernel/lifecycle/scene.c
    kernel/lifecycle/scene_membership.c
    kernel/world/store_abi.c
    kernel/graph/schedule.c
    kernel/graph/vm_compile.c
    kernel/graph/vm_effects.c
    kernel/graph/vm_exec.c
    kernel/lifecycle/verify.c
    kernel/graph/synchro.c
    kernel/graph/time.c
    kernel/entity3d/transform.c
    kernel/entity3d/math3d.c
    kernel/entity3d/raycast.c
    kernel/entity3d/curve_eval.c
    kernel/entity3d/frustum.c
    motion/animation/transition.c
)
list(TRANSFORM NMO_ENGINE_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
# The macros the engine's sources and its consumers build with. The core uses
# none of them, so they reach consumers through nmo_engine, never through nmo.
set(NMO_ENGINE_DEFINITIONS "")
# Public: the engine's module records, which tests read, carry the fingerprint
if(NMO_ENGINE_GUARD_DOCUMENTS)
    list(APPEND NMO_ENGINE_DEFINITIONS NMO_ENGINE_GUARD_DOCUMENTS=1)
endif()
# src/region: the fixed-address storage the engine's world lives in and the
# checkpoint images of it, which the IVP adapter's images reuse the patches of.
# src/platform/checkpoint_pages.c is the platform code only the region uses.
if(NMO_ENABLE_CHECKPOINTS)
    list(APPEND NMO_ENGINE_DEFINITIONS NMO_HAS_CHECKPOINTS=1)
    set(NMO_PC_CHECKPOINT_CFLAGS " -DNMO_HAS_CHECKPOINTS=1")
    option(NMO_COMPACT_CHECKPOINTS "Use compact encoding for large engine checkpoints" OFF)
    option(NMO_COW_ENABLED "Enable cross-thread graph and parameter hot-page forks (experimental)" OFF)
    if(NMO_COW_ENABLED)
        list(APPEND NMO_ENGINE_DEFINITIONS NMO_COW_ENABLED=1)
        list(APPEND NMO_ENGINE_SOURCES
            "${CMAKE_CURRENT_SOURCE_DIR}/kernel/graph/graph_snapshot.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/kernel/object/param_snapshot.c")
    endif()
    list(APPEND NMO_ENGINE_SOURCES
        "${PROJECT_SOURCE_DIR}/src/platform/checkpoint_pages.c"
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
    target_compile_definitions(nmo PRIVATE ${NMO_ENGINE_DEFINITIONS})
    target_compile_definitions(nmo_engine INTERFACE ${NMO_ENGINE_DEFINITIONS})
    set(NMO_ENGINE_PC_LIBS "")
else()
    add_library(nmo_engine STATIC ${NMO_ENGINE_SOURCES})
    target_include_directories(nmo_engine PRIVATE ${PROJECT_SOURCE_DIR}/deps)
    target_link_libraries(nmo_engine PUBLIC nmo)
    target_compile_definitions(nmo_engine PUBLIC ${NMO_ENGINE_DEFINITIONS})
    set(NMO_ENGINE_PC_LIBS "-lnmo_engine")
endif()
if(NMO_ENABLE_CHECKPOINTS AND NMO_COMPACT_CHECKPOINTS)
    set_property(SOURCE "${PROJECT_SOURCE_DIR}/src/region/region_patch.c"
        "${CMAKE_CURRENT_SOURCE_DIR}/kernel/lifecycle/checkpoint.c"
        "${PROJECT_SOURCE_DIR}/src/region/memory_region.c"
        TARGET_DIRECTORY nmo nmo_engine APPEND PROPERTY COMPILE_DEFINITIONS NMO_COMPACT_CHECKPOINTS=1)
endif()

# Curve and pose results are exposed directly to scripts. Keep the same
# rounding boundaries as NeMo2's Hermite and quaternion calculations.
# A path that no longer exists would drop the option silently, so check them.
set(NMO_ENGINE_EXACT_MATH_SOURCES kernel/object/curve2d.c motion/animation/animation.c kernel/graph/vm_exec.c)
list(TRANSFORM NMO_ENGINE_EXACT_MATH_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
foreach(source IN LISTS NMO_ENGINE_EXACT_MATH_SOURCES)
    if(NOT EXISTS "${source}")
        message(FATAL_ERROR "NMO_ENGINE_EXACT_MATH_SOURCES names a missing file: ${source}")
    endif()
endforeach()
set_source_files_properties(${NMO_ENGINE_EXACT_MATH_SOURCES}
    TARGET_DIRECTORY nmo nmo_engine
    PROPERTIES COMPILE_OPTIONS "$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-ffp-contract=off>")
# A shared build compiles the source in the directory that defined nmo.
# Set the source properties in both target directories, as for exact math.
option(NMO_VM_FORCE_SWITCH "Use portable C17 bytecode dispatch" OFF)
if(NMO_ENABLE_X87_EMULATION)
    set_property(SOURCE kernel/graph/vm_exec.c TARGET_DIRECTORY nmo nmo_engine
        APPEND PROPERTY COMPILE_DEFINITIONS NMO_ENABLE_X87_EMULATION=1)
endif()
if(NMO_VM_FORCE_SWITCH OR MSVC OR EMSCRIPTEN)
    set_property(SOURCE kernel/graph/vm_exec.c TARGET_DIRECTORY nmo nmo_engine
        APPEND PROPERTY COMPILE_DEFINITIONS NMO_VM_FORCE_SWITCH=1)
endif()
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
