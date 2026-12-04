cmake_minimum_required(VERSION 3.25)

project(scan135_python LANGUAGES CXX)

if(NOT SKBUILD)
    message(WARNING "This project is meant to be built through its Python build backend:\n"
                    "    pip install .\n"
                    "A plain CMake build works for development, but installs nothing usable.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# The C++ library is linked statically into the extension module, a shared object.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(SCAN135_PY_SYSTEM_LIBRARY "Use an installed scan135 (find_package) instead of fetching it" OFF)
option(SCAN135_PY_STUBS "Generate the type stub _core.pyi (imports the module at build time)" ON)
# The release commit of 0.1.0-beta.1 (the tag v0.1.0-beta.1 is not on the remote).
set(SCAN135_PY_GIT_TAG "ca2041e6c4b95d3ca9c56b64579be4f843275016"
    CACHE STRING "Commit or tag of https://github.com/Freeviv/scan135 to build against")

# ---------------------------------------------------------------------------
# Python and nanobind
# ---------------------------------------------------------------------------
find_package(Python 3.10 REQUIRED COMPONENTS Interpreter Development.Module ${SKBUILD_SABI_COMPONENT})
find_package(nanobind CONFIG REQUIRED)

# ---------------------------------------------------------------------------
# The scan135 C++ library (public targets scan135::usb, scan135::tiff)
# ---------------------------------------------------------------------------
if(SCAN135_PY_SYSTEM_LIBRARY)
    find_package(scan135 0.1 CONFIG REQUIRED)
else()
    # A local checkout can be used instead: -DFETCHCONTENT_SOURCE_DIR_SCAN135=/path/to/scan135
    include(FetchContent)
    FetchContent_Declare(scan135
        GIT_REPOSITORY https://github.com/Freeviv/scan135.git
        GIT_TAG        ${SCAN135_PY_GIT_TAG})
    FetchContent_MakeAvailable(scan135)
endif()

# ---------------------------------------------------------------------------
# Extension module scan135._core
# ---------------------------------------------------------------------------
nanobind_add_module(_core
    STABLE_ABI
    NB_STATIC
    NB_SUPPRESS_WARNINGS
    src/_core/module.cpp
    src/_core/common.cpp
    src/_core/errors.cpp
    src/_core/io.cpp
    src/_core/types.cpp
    src/_core/scanner.cpp
    src/_core/tiff.cpp
    src/_core/image.cpp)
target_link_libraries(_core PRIVATE scan135::usb scan135::tiff)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion)
endif()

install(TARGETS _core LIBRARY DESTINATION scan135 COMPONENT python)

if(SCAN135_PY_STUBS)
    nanobind_add_stub(_core_stub
        MODULE _core
        OUTPUT _core.pyi
        PYTHON_PATH $<TARGET_FILE_DIR:_core>
        DEPENDS _core)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/_core.pyi DESTINATION scan135 COMPONENT python)
endif()
