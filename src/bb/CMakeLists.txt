# Block packs contain the building blocks and managers for a set of DLLs.
# Sources are organized by DLL and by category within Logics.dll.
# Blocks use public engine interfaces. Applications select packs through
# nmo_bb_<pack>_register().
#
#   nmo_bb_virtools    the stock building block DLLs (bb/nmo_bb_virtools.h)
#   nmo_bb_physics     Physics_RT (bb/nmo_bb_physics.h)
#   nmo_bb_terratools  the TT_* DLLs and the Terratools managers (bb/nmo_bb_terratools.h)

set(NMO_BB_VIRTOOLS_SOURCES
    virtools/virtools.c
    virtools/3dtransfo.c
    virtools/position.c
    virtools/matrix.c
    virtools/billboard.c
    virtools/portals.c
    virtools/portal_management.c
    virtools/move_to.c
    virtools/curve_follow.c
    virtools/curve_properties.c
    virtools/mimic.c
    virtools/addons/addons.c
    virtools/addons/animation.c
    virtools/addons/bitmaps.c
    virtools/addons/rendering.c
    virtools/addons/runtime.c
    virtools/addons/synchro.c
    virtools/addons/lightmap.c
    virtools/cameras/cameras.c
    virtools/cameras/orbit.c
    virtools/cameras/settings.c
    virtools/characters/characters.c
    virtools/characters/share_animation.c
    virtools/characters/character_controller.c
    virtools/characters/ik_position.c
    virtools/characters/character_goto.c
    virtools/characters/character_curve.c
    virtools/characters/enhanced_character_curve.c
    virtools/characters/animation_sync.c
    virtools/characters/unlimited_controller.c
    virtools/collisions/collisions.c
    virtools/collisions/intersections.c
    virtools/collisions/floors.c
    virtools/collisions/obstacles.c
    virtools/collisions/motion.c
    virtools/collisions/paths.c
    virtools/controllers.c
    virtools/grids/grids.c
    virtools/grids/path.c
    virtools/interface.c
    virtools/interface_layouts.c
    virtools/lights/lights.c
    virtools/lights/settings.c
    virtools/lights/progression.c
    virtools/lights/sprite.c
    virtools/materials/materials.c
    virtools/materials/bitmaps.c
    virtools/materials/mapping.c
    virtools/mesh_modifiers/mesh_modifiers.c
    virtools/mesh_modifiers/deform.c
    virtools/mesh_modifiers/morph.c
    virtools/mesh_modifiers/geometry.c
    virtools/mesh_modifiers/lod.c
    virtools/narratives/narratives.c
    virtools/narratives/media_load.c
    virtools/narratives/script_activity.c
    virtools/sounds/sounds.c
    virtools/sounds/playback.c
    virtools/sounds/placement.c
    virtools/sounds/manager.c
    virtools/sound_spectrum.c
    virtools/midi/midi.c
    virtools/slot_playback.c
    virtools/visuals/visuals.c
    virtools/visuals/entities.c
    virtools/visuals/statistics.c
    virtools/visuals/overlays.c
    virtools/visuals/geometry.c
    virtools/visuals/mesh_effects.c
    virtools/visuals/planes.c
    virtools/visuals/passes.c
    virtools/world_environments/world_environments.c
    virtools/world_environments/settings.c
    virtools/world_environments/sky.c
    virtools/logics/array.c
    virtools/logics/attribute.c
    virtools/logics/calculator.c
    virtools/logics/groups.c
    virtools/logics/interpolator.c
    virtools/logics/loops.c
    virtools/logics/message.c
    virtools/logics/streaming.c
    virtools/logics/strings.c
    virtools/logics/test.c
)
set(NMO_BB_PHYSICS_SOURCES
    physics/blocks.c
)
set(NMO_BB_TERRATOOLS_SOURCES
    terratools/terratools.c
    terratools/database/database.c
    terratools/database/manager.c
    terratools/gravity/gravity.c
    terratools/gravity/extra.c
    terratools/gravity/shadows.c
    terratools/gravity/sky.c
    terratools/gravity/sound.c
    terratools/gravity/speedometer.c
    terratools/gravity/texture_sine.c
    terratools/interface_manager/register.c
    terratools/interface_manager/manager.c
    terratools/interface_manager/game_info.c
    terratools/interface_manager/player.c
    terratools/interface_manager/arrays.c
    terratools/interface_manager/registry.c
    terratools/particles/particles.c
    terratools/particles/system.c
    terratools/toolbox/controls.c
    terratools/toolbox/deform.c
    terratools/toolbox/effects.c
    terratools/toolbox/files.c
    terratools/toolbox/geometry.c
    terratools/toolbox/manager.c
    terratools/toolbox/mapping.c
    terratools/toolbox/motion.c
    terratools/toolbox/objects.c
    terratools/toolbox/parameters.c
    terratools/toolbox/register.c
    terratools/toolbox/shadows.c
    terratools/toolbox/sound.c
    terratools/toolbox/sprites.c
    terratools/toolbox/system.c
    terratools/toolbox/textures.c
    terratools/toolbox/time.c
)

set(NMO_BB_PC_LIBS "")

# These Toolbox blocks were historically available from the Virtools pack.
# Include the same implementations in both standalone archives and once in the shared library.
set(NMO_BB_TOOLBOX_COMPAT_SOURCES
    terratools/toolbox/initial_conditions.c
    terratools/toolbox/keyboard.c
    terratools/toolbox/legacy.c
    terratools/toolbox/look_at.c
    terratools/toolbox/render_resources.c
)
list(APPEND NMO_BB_TERRATOOLS_SOURCES ${NMO_BB_TOOLBOX_COMPAT_SOURCES})
if(NOT NMO_BUILD_SHARED)
    list(APPEND NMO_BB_VIRTOOLS_SOURCES ${NMO_BB_TOOLBOX_COMPAT_SOURCES})
endif()
foreach(_pack virtools physics terratools)
    string(TOUPPER "${_pack}" _PACK)
    set(_sources ${NMO_BB_${_PACK}_SOURCES})
    list(TRANSFORM _sources PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
    if(NMO_BUILD_SHARED)
        # A shared build is a single library: the pack compiles into nmo, and
        # nmo_bb_<pack> is an interface target so consumers link it the same way.
        target_sources(nmo PRIVATE ${_sources})
        add_library(nmo_bb_${_pack} INTERFACE)
        target_link_libraries(nmo_bb_${_pack} INTERFACE nmo_engine)
    else()
        add_library(nmo_bb_${_pack} STATIC ${_sources})
        target_link_libraries(nmo_bb_${_pack} PUBLIC nmo_engine)
        string(APPEND NMO_BB_PC_LIBS " -lnmo_bb_${_pack}")
    endif()
    add_library(nmo::bb_${_pack} ALIAS nmo_bb_${_pack})
    set_target_properties(nmo_bb_${_pack} PROPERTIES EXPORT_NAME bb_${_pack})
    install(TARGETS nmo_bb_${_pack} EXPORT libnmoTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    )
endforeach()
string(STRIP "${NMO_BB_PC_LIBS}" NMO_BB_PC_LIBS)

# pkg-config: libnmo-bb (the three packs) requires libnmo-engine.
configure_file("${PROJECT_SOURCE_DIR}/cmake/libnmo-bb.pc.in"
    "${PROJECT_BINARY_DIR}/libnmo-bb.pc" @ONLY)
install(FILES "${PROJECT_BINARY_DIR}/libnmo-bb.pc"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig
)
