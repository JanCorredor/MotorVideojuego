cmake_minimum_required(VERSION 3.14)

# Dynamically download vcpkg if toolchain file is not defined/found
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    include(FetchContent)
    FetchContent_Declare(
        vcpkg
        GIT_REPOSITORY https://github.com/microsoft/vcpkg.git
        GIT_TAG        a1cae005c39be7b18ba319fced856b68d7276271
    )
    FetchContent_MakeAvailable(vcpkg)
    set(CMAKE_TOOLCHAIN_FILE "${vcpkg_SOURCE_DIR}/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "")
endif()

project(MotorVideojuego VERSION 0.2.0)

# Genera build/generated/Version.h con nombre, versión y hash de git
set(ENGINE_NAME "Maruja Engine")
set(ENGINE_GIT_HASH "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        OUTPUT_VARIABLE ENGINE_GIT_HASH_OUT
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE ENGINE_GIT_RESULT
    )
    if(ENGINE_GIT_RESULT EQUAL 0 AND ENGINE_GIT_HASH_OUT)
        set(ENGINE_GIT_HASH "${ENGINE_GIT_HASH_OUT}")
    endif()
endif()
string(TIMESTAMP ENGINE_CONFIGURE_DATE "%Y-%m-%d")
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/Source/Engine/Version.h.in
    ${CMAKE_BINARY_DIR}/generated/Version.h
    @ONLY
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(SDL3 CONFIG REQUIRED)
find_package(glad CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(DevIL REQUIRED)
find_package(assimp CONFIG REQUIRED)
find_package(Tracy CONFIG REQUIRED)
find_package(imguizmo CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

# imnodes (no tiene port en vcpkg)
include(FetchContent)
FetchContent_Declare(
    imnodes
    GIT_REPOSITORY https://github.com/Nelarius/imnodes.git
    GIT_TAG        2d0c280b07b2f62b120034811cc6e41251673961
    SOURCE_SUBDIR  _no_cmake_
)
FetchContent_MakeAvailable(imnodes)
add_library(imnodes STATIC ${imnodes_SOURCE_DIR}/imnodes.cpp)
target_include_directories(imnodes PUBLIC ${imnodes_SOURCE_DIR})
target_link_libraries(imnodes PUBLIC imgui::imgui)

file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS
    "Source/*.cpp"
    "Source/*.h"
    "Source/*.hpp"
)
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/Source" PREFIX "Source" FILES ${SOURCES})

add_executable(MotorVideojuego ${SOURCES} Source/Engine/Version.h.in)
# Release sin ventana de consola
target_link_options(MotorVideojuego PRIVATE $<$<CONFIG:Release>:/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup>)
target_include_directories(MotorVideojuego PRIVATE ${CMAKE_BINARY_DIR}/generated)
# Utils/TracyMemory.cpp: con Tracy on-demand no cuesta nada mientras el perfilador no esté conectado
option(ENGINE_TRACY_MEMORY "Registrar en Tracy cada new/delete (solo Debug)" ON)
target_compile_definitions(MotorVideojuego PRIVATE $<$<BOOL:${ENGINE_TRACY_MEMORY}>:ENGINE_TRACY_MEMORY>)


target_link_libraries(MotorVideojuego PRIVATE 
SDL3::SDL3 
glad::glad 
glm::glm 
imgui::imgui
DevIL::ILU
DevIL::ILUT
assimp::assimp
Tracy::TracyClient
imguizmo::imguizmo
imnodes
nlohmann_json::nlohmann_json
)

# Copy required DLLs (TracyClient.dll, SDL3.dll, assimp.dll, etc.) to executable directory
if(WIN32)
    add_custom_command(TARGET MotorVideojuego POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:MotorVideojuego>
            $<TARGET_FILE_DIR:MotorVideojuego>
        COMMAND_EXPAND_LISTS
    )

    # Recursos del editor (fuentes) junto al ejecutable
    add_custom_command(TARGET MotorVideojuego POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/EditorResources
            $<TARGET_FILE_DIR:MotorVideojuego>/EditorResources
    )

    # Icono del motor: BrandIcon dibuja BrandLogo en un .ico al compilar y el .rc lo incrusta en el ejecutable
    add_executable(BrandIcon Tools/BrandIcon/BrandIcon.cpp Source/Engine/UI/BrandLogo.cpp)
    target_include_directories(BrandIcon PRIVATE Source/Engine/UI)
    target_link_libraries(BrandIcon PRIVATE imgui::imgui)
    set_target_properties(BrandIcon PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/Tools)
    set(ENGINE_ICON ${CMAKE_BINARY_DIR}/generated/MarujaEngine.ico)
    add_custom_command(OUTPUT ${ENGINE_ICON}
        COMMAND BrandIcon ${ENGINE_ICON}
        DEPENDS BrandIcon
        COMMENT "Generando el icono del motor desde BrandLogo"
    )
    configure_file(Tools/BrandIcon/EngineIcon.rc.in ${CMAKE_BINARY_DIR}/generated/EngineIcon.rc @ONLY)
    target_sources(MotorVideojuego PRIVATE ${ENGINE_ICON} ${CMAKE_BINARY_DIR}/generated/EngineIcon.rc)

    # Asegura la ruta para la depuración en Visual Studio
    set_target_properties(MotorVideojuego PROPERTIES
        VS_DEBUGGER_ENVIRONMENT "PATH=$<TARGET_FILE_DIR:MotorVideojuego>;%PATH%"
    )
endif()