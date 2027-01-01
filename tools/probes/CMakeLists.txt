cmake_minimum_required(VERSION 3.16)
project(BehaviorSemanticAudit LANGUAGES C CXX)

get_filename_component(audit_repo "${CMAKE_CURRENT_LIST_DIR}/../.." REALPATH)
get_filename_component(audit_binary "${CMAKE_BINARY_DIR}" REALPATH)
file(RELATIVE_PATH audit_build_relative "${audit_repo}" "${audit_binary}")
if(NOT IS_ABSOLUTE "${audit_build_relative}" AND NOT audit_build_relative MATCHES "^\\.\\.(/|$)")
    message(FATAL_ERROR "Configure this audit probe outside the source repository")
endif()
if(NOT EXISTS "${NEMO2_SOURCE_DIR}/Source/CK2/CMakeLists.txt")
    message(FATAL_ERROR "Set NEMO2_SOURCE_DIR to the NeMo2 checkout")
endif()

set(CK2_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(CK2_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(CK2_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CK2_INSTALL OFF CACHE BOOL "" FORCE)
set(VXMATH_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(VXMATH_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(VXMATH_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(VXMATH_INSTALL OFF CACHE BOOL "" FORCE)
# Use the pinned sibling sources, rather than an unrelated installed VxMath.
add_subdirectory("${NEMO2_SOURCE_DIR}/Source/VxMath" vxmath EXCLUDE_FROM_ALL)
add_subdirectory("${NEMO2_SOURCE_DIR}/Source/CK2" ck2)

add_executable(behavior_nemo2_probe behavior_nemo2_probe.cpp
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/AllButOne.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/PerSecond.cpp")
target_compile_features(behavior_nemo2_probe PRIVATE cxx_std_17)
target_compile_definitions(behavior_nemo2_probe PRIVATE CK_LIB)
target_link_libraries(behavior_nemo2_probe PRIVATE CK2Static)
enable_testing()
add_test(NAME behavior_nemo2_probe COMMAND behavior_nemo2_probe)

if(NEMO2_SHARED_AUDIT_BUILD_DIR AND NOT WIN32)
    find_package(SDL3 CONFIG REQUIRED)
    set(nemo2_shared_lib "${NEMO2_SHARED_AUDIT_BUILD_DIR}/lib")
    set(nemo2_shared_ck2 "${nemo2_shared_lib}/${CMAKE_SHARED_LIBRARY_PREFIX}CK2${CMAKE_SHARED_LIBRARY_SUFFIX}")
    set(nemo2_shared_vxmath "${nemo2_shared_lib}/${CMAKE_SHARED_LIBRARY_PREFIX}VxMath${CMAKE_SHARED_LIBRARY_SUFFIX}")
    add_library(behavior_audit_manager_plugin SHARED behavior_audit_manager_plugin.cpp)
    add_executable(behavior_plugin_load_nemo2_probe behavior_plugin_load_nemo2_probe.cpp)
    foreach(target IN ITEMS behavior_audit_manager_plugin behavior_plugin_load_nemo2_probe)
        target_compile_features(${target} PRIVATE cxx_std_20)
        target_include_directories(${target} PRIVATE
            "${NEMO2_SOURCE_DIR}/Source/CK2/include" "${NEMO2_SOURCE_DIR}/Source/VxMath/include")
        target_link_libraries(${target} PRIVATE "${nemo2_shared_ck2}" "${nemo2_shared_vxmath}")
    endforeach()
    target_link_libraries(behavior_plugin_load_nemo2_probe PRIVATE SDL3::SDL3)
    add_test(NAME behavior_plugin_load_nemo2_probe COMMAND behavior_plugin_load_nemo2_probe
        "$<TARGET_FILE:behavior_audit_manager_plugin>"
        "${nemo2_shared_lib}/${CMAKE_SHARED_LIBRARY_PREFIX}SdlInputManager${CMAKE_SHARED_LIBRARY_SUFFIX}"
        "${nemo2_shared_lib}/${CMAKE_SHARED_LIBRARY_PREFIX}SdlSoundManager${CMAKE_SHARED_LIBRARY_SUFFIX}")
    if(NMO_CK2_BRIDGE_AUDIT_BUILD_DIR)
        find_package(Threads REQUIRED)
        load_cache("${NMO_CK2_BRIDGE_AUDIT_BUILD_DIR}" READ_WITH_PREFIX host_ NMO_BUILD_SHARED)
        if(host_NMO_BUILD_SHARED)
            set(host_prefix "${CMAKE_SHARED_LIBRARY_PREFIX}")
            set(host_suffix "${CMAKE_SHARED_LIBRARY_SUFFIX}")
            set(host_engine "")
        else()
            set(host_prefix "${CMAKE_STATIC_LIBRARY_PREFIX}")
            set(host_suffix "${CMAKE_STATIC_LIBRARY_SUFFIX}")
            set(host_engine "${NMO_CK2_BRIDGE_AUDIT_BUILD_DIR}/src/engine/${host_prefix}nmo_engine${host_suffix}")
        endif()
        set(ck2_bridge "${NMO_CK2_BRIDGE_AUDIT_BUILD_DIR}/src/ck2_bridge/${host_prefix}nmo_ck2_bridge${host_suffix}")
        add_executable(behavior_ck2_host_bridge_probe behavior_ck2_host_bridge_probe.cpp)
        target_compile_features(behavior_ck2_host_bridge_probe PRIVATE cxx_std_17)
        target_include_directories(behavior_ck2_host_bridge_probe PRIVATE "${audit_repo}/include"
            "${NEMO2_SOURCE_DIR}/Source/CK2/include" "${NEMO2_SOURCE_DIR}/Source/VxMath/include")
        target_link_libraries(behavior_ck2_host_bridge_probe PRIVATE "${ck2_bridge}"
            ${host_engine} "${NMO_CK2_BRIDGE_AUDIT_BUILD_DIR}/${host_prefix}nmo${host_suffix}"
            "${nemo2_shared_ck2}" "${nemo2_shared_vxmath}" Threads::Threads m ${CMAKE_DL_LIBS})
        add_test(NAME behavior_ck2_host_bridge_probe COMMAND "${CMAKE_COMMAND}" -E env
            "NMO_CK2_PROBE_TRACE=${CMAKE_CURRENT_BINARY_DIR}/ck2-host-bridge.trace"
            "$<TARGET_FILE:behavior_ck2_host_bridge_probe>"
            "$<TARGET_FILE:behavior_audit_manager_plugin>"
            "${CMAKE_CURRENT_BINARY_DIR}/ck2-host-bridge.cmo"
            "${CMAKE_CURRENT_BINARY_DIR}/ck2-host-bridge.trace")
    endif()
    if(LIBNMO_AUDIT_BUILD_DIR)
        add_library(behavior_ck2_abi_audit_bridge SHARED behavior_ck2_abi_audit_bridge.cpp)
        target_compile_features(behavior_ck2_abi_audit_bridge PRIVATE cxx_std_20)
        target_include_directories(behavior_ck2_abi_audit_bridge PRIVATE "${audit_repo}/include"
            "${NEMO2_SOURCE_DIR}/Source/CK2/include" "${NEMO2_SOURCE_DIR}/Source/VxMath/include")
        target_link_libraries(behavior_ck2_abi_audit_bridge PRIVATE "${nemo2_shared_ck2}" "${nemo2_shared_vxmath}")
        add_executable(behavior_ck2_abi_libnmo_probe behavior_ck2_abi_libnmo_probe.c)
        target_compile_features(behavior_ck2_abi_libnmo_probe PRIVATE c_std_17)
        target_include_directories(behavior_ck2_abi_libnmo_probe PRIVATE "${audit_repo}/include")
        target_link_libraries(behavior_ck2_abi_libnmo_probe PRIVATE
            "${LIBNMO_AUDIT_BUILD_DIR}/${CMAKE_STATIC_LIBRARY_PREFIX}nmo${CMAKE_STATIC_LIBRARY_SUFFIX}"
            m ${CMAKE_DL_LIBS})
        add_test(NAME behavior_ck2_abi_libnmo_probe COMMAND "${CMAKE_COMMAND}" -E env
            "NMO_CK2_AUDIT_PLUGIN=$<TARGET_FILE:behavior_audit_manager_plugin>"
            "$<TARGET_FILE:behavior_ck2_abi_libnmo_probe>"
            "$<TARGET_FILE:behavior_audit_manager_plugin>" "$<TARGET_FILE:behavior_ck2_abi_audit_bridge>")
    endif()
endif()

foreach(probe IN ITEMS lifecycle lifetime)
    add_executable(behavior_${probe}_nemo2_probe behavior_${probe}_nemo2_probe.cpp)
    target_compile_features(behavior_${probe}_nemo2_probe PRIVATE cxx_std_17)
    target_compile_definitions(behavior_${probe}_nemo2_probe PRIVATE CK_LIB)
    target_link_libraries(behavior_${probe}_nemo2_probe PRIVATE CK2Static)
    add_test(NAME behavior_${probe}_nemo2_probe COMMAND behavior_${probe}_nemo2_probe)
endforeach()

add_executable(behavior_data_nemo2_probe behavior_data_nemo2_probe.cpp
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/CutString.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/CreateString.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_DatabaseManager_RT/DatabaseManager.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_DatabaseManager_RT/Behaviors/SetDatabaseProperties.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_InterfaceManager_RT/InterfaceManager.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_InterfaceManager_RT/NemoArray.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_InterfaceManager_RT/Behaviors/RestartCMO.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_InterfaceManager_RT/Behaviors/LoadCMO.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_InterfaceManager_RT/Behaviors/ReadArray.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_InterfaceManager_RT/Behaviors/WriteArray.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_InterfaceManager_RT/Behaviors/PlayerActive.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_InterfaceManager_RT/Behaviors/SetTaskSwitchHandler.cpp")
target_include_directories(behavior_data_nemo2_probe PRIVATE
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_DatabaseManager_RT"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_InterfaceManager_RT")
target_compile_features(behavior_data_nemo2_probe PRIVATE cxx_std_17)
target_compile_definitions(behavior_data_nemo2_probe PRIVATE CK_LIB)
target_link_libraries(behavior_data_nemo2_probe PRIVATE CK2Static)
add_test(NAME behavior_data_nemo2_probe COMMAND behavior_data_nemo2_probe)

# A value sampler, not a pass/fail equivalence test. Keep it out of CTest.
set(parameter_operations "${NEMO2_SOURCE_DIR}/Source/Managers/ParameterOperations")
add_executable(behavior_parameter_nemo2_probe behavior_parameter_nemo2_probe.cpp
    "${parameter_operations}/ParameterOperations.cpp"
    "${parameter_operations}/ParameterOperationFunctions.cpp")
target_compile_features(behavior_parameter_nemo2_probe PRIVATE cxx_std_17)
target_compile_definitions(behavior_parameter_nemo2_probe PRIVATE CK_LIB)
target_include_directories(behavior_parameter_nemo2_probe PRIVATE "${parameter_operations}")
target_link_libraries(behavior_parameter_nemo2_probe PRIVATE CK2Static)

add_executable(behavior_math_nemo2_probe behavior_math_nemo2_probe.cpp
    "${parameter_operations}/ParameterOperations.cpp"
    "${parameter_operations}/ParameterOperationFunctions.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/Interpolator.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/hsv_rgb.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/SetComponent.cpp")
target_compile_features(behavior_math_nemo2_probe PRIVATE cxx_std_17)
target_compile_definitions(behavior_math_nemo2_probe PRIVATE CK_LIB)
target_include_directories(behavior_math_nemo2_probe PRIVATE "${parameter_operations}")
target_link_libraries(behavior_math_nemo2_probe PRIVATE CK2Static)

add_executable(behavior_collision_nemo2_probe behavior_collision_nemo2_probe.cpp
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Collision/CalcCollision.cpp")
target_compile_features(behavior_collision_nemo2_probe PRIVATE cxx_std_17)
target_compile_definitions(behavior_collision_nemo2_probe PRIVATE CK_LIB)
target_include_directories(behavior_collision_nemo2_probe PRIVATE
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Collision")
target_link_libraries(behavior_collision_nemo2_probe PRIVATE CK2Static)

add_executable(behavior_physics_audio_nemo2_probe behavior_physics_audio_nemo2_probe.cpp
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Sounds/Behaviors/FadeIn.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Sounds/Behaviors/FadeOut.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Sounds/Behaviors/SoundManagerSetup.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Sounds/Behaviors/SetListener.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Sounds/Behaviors/PlaySoundInstance.cpp"
    "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/BuildingBlocksAddons1/Behaviors/ListenerProperties.cpp")
target_compile_features(behavior_physics_audio_nemo2_probe PRIVATE cxx_std_17)
target_compile_definitions(behavior_physics_audio_nemo2_probe PRIVATE CK_LIB)
target_link_libraries(behavior_physics_audio_nemo2_probe PRIVATE CK2Static)
add_test(NAME behavior_physics_audio_nemo2_probe COMMAND behavior_physics_audio_nemo2_probe)

set(toolbox "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_Toolbox_RT")
add_executable(behavior_toolbox_nemo2_probe behavior_toolbox_nemo2_probe.cpp
    "${toolbox}/Behaviors/WriteBack.cpp" "${toolbox}/Behaviors/ReplacePath.cpp"
    "${toolbox}/Behaviors/GetFullAngle.cpp" "${toolbox}/Behaviors/IsObjectActive.cpp"
    "${toolbox}/Behaviors/OperationSystem.cpp" "${toolbox}/Behaviors/Timer.cpp"
    "${toolbox}/Behaviors/GetTime.cpp" "${toolbox}/TimeManager.cpp")
target_compile_features(behavior_toolbox_nemo2_probe PRIVATE cxx_std_17)
target_compile_definitions(behavior_toolbox_nemo2_probe PRIVATE CK_LIB)
target_include_directories(behavior_toolbox_nemo2_probe PRIVATE "${toolbox}")
target_link_libraries(behavior_toolbox_nemo2_probe PRIVATE CK2Static)
add_test(NAME behavior_toolbox_nemo2_probe COMMAND behavior_toolbox_nemo2_probe)

# Optional CPU RenderEngine audit. Build the pinned source independently first;
# the Null backend does not establish real device or pixel-output equivalence.
if(NEMO2_RENDER_AUDIT_BUILD_DIR)
    target_compile_features(behavior_physics_audio_nemo2_probe PRIVATE cxx_std_20)
    target_compile_definitions(behavior_physics_audio_nemo2_probe PRIVATE NMO_PROBE_SOUND_ENTITY)
    target_include_directories(behavior_physics_audio_nemo2_probe PRIVATE
        "${NEMO2_SOURCE_DIR}/Source/RenderEngine/include")
    target_link_libraries(behavior_physics_audio_nemo2_probe PRIVATE
        "${NEMO2_RENDER_AUDIT_BUILD_DIR}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}CK2_3DStatic${CMAKE_STATIC_LIBRARY_SUFFIX}"
        "${NEMO2_RENDER_AUDIT_BUILD_DIR}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}CKRasterizerLib${CMAKE_STATIC_LIBRARY_SUFFIX}")
    add_executable(behavior_core_fixes_nemo2_probe behavior_core_fixes_nemo2_probe.cpp
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/BuildingBlocksAddons1/Behaviors/PixelValue.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/BuildingBlocksAddons1/Behaviors/SetMaterialEffect.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/3DTrans/Behaviors/PlayGlobalAnimation.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/CreateString.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/ModifyComponent.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/ModifyComponent_Base.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Logics/Behaviors/ModifyComponent_Functions.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Cameras/Behaviors/CameraMouseOrbit.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Cameras/Behaviors/GeneralCameraOrbit.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Cameras/Behaviors/GenericCameraOrbit.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Cameras/Behaviors/JoystickCameraOrbit.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Cameras/Behaviors/LimitedCameraOrbit.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/MeshModifiers/Behaviors/LODManager.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Narratives/Behaviors/AttachScript.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Narratives/Behaviors/LaunchScene.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Narratives/Behaviors/RemoveFromScene.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Narratives/Behaviors/ObjectCopier.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Visuals/Behaviors/Stats.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Sounds/Behaviors/VolumeControl.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Sounds/Behaviors/FrequencyControl.cpp"
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Sounds/Behaviors/PanningControl.cpp")
    target_compile_features(behavior_core_fixes_nemo2_probe PRIVATE cxx_std_20)
    target_compile_definitions(behavior_core_fixes_nemo2_probe PRIVATE CK_LIB)
    target_include_directories(behavior_core_fixes_nemo2_probe PRIVATE
        "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/MeshModifiers/Behaviors"
        "${NEMO2_SOURCE_DIR}/Source/RenderEngine/include")
    target_link_libraries(behavior_core_fixes_nemo2_probe PRIVATE
        "${NEMO2_RENDER_AUDIT_BUILD_DIR}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}CK2_3DStatic${CMAKE_STATIC_LIBRARY_SUFFIX}"
        "${NEMO2_RENDER_AUDIT_BUILD_DIR}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}CKRasterizerLib${CMAKE_STATIC_LIBRARY_SUFFIX}"
        CK2Static)
    find_package(SDL3 CONFIG QUIET)
    if(TARGET SDL3::SDL3)
        set(sound_manager_source "${NEMO2_SOURCE_DIR}/Source/Managers/SdlSoundManager")
        target_sources(behavior_core_fixes_nemo2_probe PRIVATE "${sound_manager_source}/SdlSoundManager.cpp")
        target_include_directories(behavior_core_fixes_nemo2_probe PRIVATE "${sound_manager_source}")
        target_compile_definitions(behavior_core_fixes_nemo2_probe PRIVATE NMO_PROBE_SDL_SOUND)
        target_link_libraries(behavior_core_fixes_nemo2_probe PRIVATE SDL3::SDL3)
        set(input_manager_source "${NEMO2_SOURCE_DIR}/Source/Managers/SdlInputManager")
        target_sources(behavior_core_fixes_nemo2_probe PRIVATE
            "${input_manager_source}/SdlInputManager.cpp"
            "${input_manager_source}/Cursor.cpp"
            "${input_manager_source}/Gamepad.cpp"
            "${input_manager_source}/Mouse.cpp"
            "${input_manager_source}/Parameters.cpp")
        target_include_directories(behavior_core_fixes_nemo2_probe PRIVATE "${input_manager_source}")
        target_compile_definitions(behavior_core_fixes_nemo2_probe PRIVATE NMO_PROBE_SDL_INPUT)
    endif()
    add_test(NAME behavior_core_fixes_nemo2_probe COMMAND behavior_core_fixes_nemo2_probe)
    if(UNIX)
        add_test(NAME behavior_single_script_detach_nemo2_probe
                 COMMAND behavior_core_fixes_nemo2_probe --single-script-detach)
        set_tests_properties(behavior_single_script_detach_nemo2_probe PROPERTIES TIMEOUT 10)
    endif()

    add_executable(behavior_render_resource_nemo2_probe behavior_render_resource_nemo2_probe.cpp)
    target_compile_features(behavior_render_resource_nemo2_probe PRIVATE cxx_std_20)
    target_compile_definitions(behavior_render_resource_nemo2_probe PRIVATE CK_LIB)
    target_include_directories(behavior_render_resource_nemo2_probe PRIVATE
        "${NEMO2_SOURCE_DIR}/Source/RenderEngine/include")
    target_link_libraries(behavior_render_resource_nemo2_probe PRIVATE
        "${NEMO2_RENDER_AUDIT_BUILD_DIR}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}CK2_3DStatic${CMAKE_STATIC_LIBRARY_SUFFIX}"
        "${NEMO2_RENDER_AUDIT_BUILD_DIR}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}CKRasterizerLib${CMAKE_STATIC_LIBRARY_SUFFIX}"
        CK2Static)
    add_test(NAME behavior_render_resource_nemo2_probe COMMAND behavior_render_resource_nemo2_probe)

    set(grids "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/Grids")
    set(gravity "${NEMO2_SOURCE_DIR}/Source/BuildingBlocks/TT_Gravity_RT/Behaviors")
    add_executable(behavior_grid_gravity_nemo2_probe behavior_grid_gravity_nemo2_probe.cpp
        "${gravity}/SpeedOMeter.cpp" "${gravity}/ProximityVolumeControl.cpp" "${gravity}/TextureSine.cpp"
        "${grids}/GridManager.cpp" "${grids}/GridPathManager.cpp" "${grids}/GridPathManagerFollow.cpp"
        "${grids}/FollowProblem.cpp" "${grids}/PathProblem.cpp" "${grids}/Path.cpp"
        "${grids}/NodeGrid.cpp" "${grids}/NodeLinker.cpp" "${grids}/OpenList.cpp"
        "${grids}/GridInfo.cpp" "${grids}/ContextInfo.cpp")
    target_compile_features(behavior_grid_gravity_nemo2_probe PRIVATE cxx_std_20)
    target_compile_definitions(behavior_grid_gravity_nemo2_probe PRIVATE CK_LIB)
    target_include_directories(behavior_grid_gravity_nemo2_probe PRIVATE
        "${grids}" "${NEMO2_SOURCE_DIR}/Source/RenderEngine/include")
    target_link_libraries(behavior_grid_gravity_nemo2_probe PRIVATE
        "${NEMO2_RENDER_AUDIT_BUILD_DIR}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}CK2_3DStatic${CMAKE_STATIC_LIBRARY_SUFFIX}"
        "${NEMO2_RENDER_AUDIT_BUILD_DIR}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}CKRasterizerLib${CMAKE_STATIC_LIBRARY_SUFFIX}"
        CK2Static)
    add_test(NAME behavior_grid_gravity_nemo2_probe COMMAND behavior_grid_gravity_nemo2_probe)
endif()

# Optional manual libnmo acceptance probes. These intentionally remain red
# until the ledger items are fixed; none is registered with CTest.
if(LIBNMO_AUDIT_BUILD_DIR)
    find_package(ZLIB REQUIRED)
    set(audit_archive "${CMAKE_STATIC_LIBRARY_PREFIX}")
    set(audit_suffix "${CMAKE_STATIC_LIBRARY_SUFFIX}")
    add_executable(behavior_kernel_libnmo_probe behavior_kernel_libnmo_probe.c
        "${audit_repo}/src/engine/kernel/object/param.c")
    target_compile_definitions(behavior_kernel_libnmo_probe PRIVATE NMO_KERNEL_PROBE_COPIES)
    target_compile_features(behavior_kernel_libnmo_probe PRIVATE c_std_17)
    target_include_directories(behavior_kernel_libnmo_probe PRIVATE "${audit_repo}/include" "${audit_repo}/src")
    target_link_libraries(behavior_kernel_libnmo_probe PRIVATE
        "${LIBNMO_AUDIT_BUILD_DIR}/src/bb/${audit_archive}nmo_bb_virtools${audit_suffix}"
        "${LIBNMO_AUDIT_BUILD_DIR}/src/engine/${audit_archive}nmo_engine${audit_suffix}"
        "${LIBNMO_AUDIT_BUILD_DIR}/${audit_archive}nmo${audit_suffix}" ZLIB::ZLIB)
    if(UNIX)
        target_link_libraries(behavior_kernel_libnmo_probe PRIVATE m)
    endif()
    foreach(probe IN ITEMS blocks lifecycle lifetime parameter data math collision physics_audio render_resource grid_gravity toolbox)
        add_executable(behavior_${probe}_libnmo_probe behavior_${probe}_libnmo_probe.c)
        target_compile_features(behavior_${probe}_libnmo_probe PRIVATE c_std_17)
        target_include_directories(behavior_${probe}_libnmo_probe PRIVATE
            "${audit_repo}/include" "${audit_repo}/src" "${audit_repo}/tests"
            "${audit_repo}/tests/support" "${audit_repo}/tests/engine/support"
            "${audit_repo}/tests/bb/support" "${audit_repo}/deps/miniz"
            "${LIBNMO_AUDIT_BUILD_DIR}/deps/miniz")
        target_compile_definitions(behavior_${probe}_libnmo_probe PRIVATE
            NMO_TEST_DATA_DIR="${audit_repo}/data"
            NMO_TEST_SCRATCH_DIR="${CMAKE_CURRENT_BINARY_DIR}/libnmo-scratch")
        target_link_libraries(behavior_${probe}_libnmo_probe PRIVATE
            "${LIBNMO_AUDIT_BUILD_DIR}/tests/${audit_archive}test_framework${audit_suffix}"
            "${LIBNMO_AUDIT_BUILD_DIR}/src/bb/${audit_archive}nmo_bb_virtools${audit_suffix}"
            "${LIBNMO_AUDIT_BUILD_DIR}/src/bb/${audit_archive}nmo_bb_physics${audit_suffix}"
            "${LIBNMO_AUDIT_BUILD_DIR}/src/bb/${audit_archive}nmo_bb_terratools${audit_suffix}"
            "${LIBNMO_AUDIT_BUILD_DIR}/src/engine/${audit_archive}nmo_engine${audit_suffix}"
            "${LIBNMO_AUDIT_BUILD_DIR}/src/edit/${audit_archive}nmo_edit${audit_suffix}"
            "${LIBNMO_AUDIT_BUILD_DIR}/${audit_archive}nmo${audit_suffix}"
            ZLIB::ZLIB)
        if(UNIX)
            target_link_libraries(behavior_${probe}_libnmo_probe PRIVATE m)
        endif()
    endforeach()
endif()
