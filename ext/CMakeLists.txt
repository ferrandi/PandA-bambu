# Stage-1 dependency setup for CMake port.

add_library(panda_ext_headers INTERFACE)
target_include_directories(panda_ext_headers INTERFACE
   "${CMAKE_CURRENT_SOURCE_DIR}"
   "${CMAKE_CURRENT_SOURCE_DIR}/or-tools"
)
target_include_directories(panda_ext_headers SYSTEM INTERFACE
   "${CMAKE_CURRENT_SOURCE_DIR}/abseil/abseil-cpp"
   "${CMAKE_CURRENT_SOURCE_DIR}/or-tools"
)

# abseil
set(ABSL_PROPAGATE_CXX_STD ON CACHE INTERNAL "" FORCE)
add_subdirectory(abseil/abseil-cpp EXCLUDE_FROM_ALL)
add_library(panda_ext_absl INTERFACE)
target_link_libraries(panda_ext_absl INTERFACE absl::hash absl::raw_hash_set absl::flat_hash_map)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/abseil/abseil-cpp/LICENSE"
              "${CMAKE_CURRENT_SOURCE_DIR}/abseil/abseil-cpp/AUTHORS"
        DESTINATION "${PANDA_LICENSING_INSTALLDIR_REL}/abseil")

# pugixml
set(PUGIXML_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(PUGIXML_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(PUGIXML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory(pugixml EXCLUDE_FROM_ALL)
add_library(panda_ext_pugixml INTERFACE)
target_link_libraries(panda_ext_pugixml INTERFACE pugixml)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/pugixml/LICENSE.md"
        DESTINATION "${PANDA_LICENSING_INSTALLDIR_REL}/pugixml"
        RENAME LICENSE)
target_compile_definitions(panda_ext_pugixml INTERFACE
   PUGIXML_NO_EXCEPTIONS
   PUGIXML_NO_XPATH
)

# mockturtle (header-only use)
add_library(panda_ext_mockturtle INTERFACE)
target_include_directories(panda_ext_mockturtle SYSTEM INTERFACE
   "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/include"
   "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/lib/abcesop"
   "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/lib/abcsat"
   "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/lib/bill"
   "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/lib/fmt"
   "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/lib/kitty"
   "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/lib/lorina"
   "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/lib/parallel_hashmap"
   "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/lib/percy"
   "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/lib/rang"
)

# glaze (header-only)
add_library(panda_ext_glaze INTERFACE)
target_include_directories(panda_ext_glaze SYSTEM INTERFACE
   "${CMAKE_CURRENT_SOURCE_DIR}/glaze/include"
)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/glaze/LICENSE"
        DESTINATION "${PANDA_LICENSING_INSTALLDIR_REL}/glaze"
        RENAME LICENSE)

# BuDDy packaged build
add_library(panda_ext_buddy INTERFACE)
add_subdirectory(buddy EXCLUDE_FROM_ALL)
target_link_libraries(panda_ext_buddy INTERFACE buddy)
set(buddy_license "${CMAKE_CURRENT_BINARY_DIR}/buddy/LICENSE")
add_custom_command(OUTPUT "${buddy_license}"
   COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/buddy"
   COMMAND bash -lc "set -euo pipefail; head -n32 \"${CMAKE_CURRENT_SOURCE_DIR}/buddy/README\" > \"${buddy_license}\""
   DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/buddy/README"
   VERBATIM
   COMMENT "Preparing BuDDy license snippet")
add_custom_target(panda_buddy_license ALL DEPENDS "${buddy_license}")
install(FILES "${buddy_license}"
        DESTINATION "${PANDA_LICENSING_INSTALLDIR_REL}/libbdd"
        RENAME LICENSE)

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/mockturtle/mockturtle/LICENSE"
        DESTINATION "${PANDA_LICENSING_INSTALLDIR_REL}/mockturtle"
        RENAME LICENSE)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/or-tools/LICENSE"
        DESTINATION "${PANDA_LICENSING_INSTALLDIR_REL}/or-tools"
        RENAME LICENSE)

install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/gzstream/COPYING.LIB"
        DESTINATION "${PANDA_LICENSING_INSTALLDIR_REL}/gzstream/"
        RENAME LICENSE)

# Ramulator 2: built as a separate CMake project (C++20, its own FetchContent
# dependencies and flags) and shipped as a standard installation prefix, which
# the installed libmdpi Makefile.mk finds without RAMULATOR2_DIR.
if(PANDA_BUILD_RAMULATOR)
   set(_ramulator_src "${CMAKE_CURRENT_SOURCE_DIR}/ramulator2-no-spdlog")
   if(NOT EXISTS "${_ramulator_src}/CMakeLists.txt")
      message(WARNING "PANDA_BUILD_RAMULATOR is ON but ${_ramulator_src} is not checked out; Ramulator is not built.")
   elseif(NOT "cxx_std_20" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
      message(WARNING "PANDA_BUILD_RAMULATOR is ON but ${CMAKE_CXX_COMPILER} lacks C++20; Ramulator is not built.")
   else()
      include(ExternalProject)
      set(_ramulator_stage "${CMAKE_CURRENT_BINARY_DIR}/ramulator2-install")
      set(_ramulator_cache_args
         "-DCMAKE_BUILD_TYPE:STRING=Release"
         "-DCMAKE_CXX_COMPILER:FILEPATH=${CMAKE_CXX_COMPILER}"
         "-DCMAKE_INSTALL_PREFIX:PATH=${_ramulator_stage}"
         # Fixed layout: Makefile.mk and the regression drivers look in lib/.
         "-DCMAKE_INSTALL_BINDIR:PATH=bin"
         "-DCMAKE_INSTALL_LIBDIR:PATH=lib"
         "-DCMAKE_INSTALL_INCLUDEDIR:PATH=include"
         "-DCMAKE_INSTALL_DATADIR:PATH=share"
         "-DCMAKE_INSTALL_MESSAGE:STRING=NEVER"
         # The fetched yaml-cpp 0.7.0 declares cmake_minimum_required < 3.5,
         # which CMake >= 4 rejects unless this floor is given.
         "-DCMAKE_POLICY_VERSION_MINIMUM:STRING=3.5"
         # Library only: no Python bindings or dependency tests (Ramulator >= 2.1).
         "-DRAMULATOR_PYTHON_BINDINGS:BOOL=OFF"
         "-DYAML_CPP_BUILD_TESTS:BOOL=OFF"
         "-DFMT_TEST:BOOL=OFF")
      if(CMAKE_CXX_COMPILER_LAUNCHER)
         list(APPEND _ramulator_cache_args "-DCMAKE_CXX_COMPILER_LAUNCHER:STRING=${CMAKE_CXX_COMPILER_LAUNCHER}")
      endif()
      ExternalProject_Add(panda_ramulator
         SOURCE_DIR "${_ramulator_src}"
         BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/ramulator2-build"
         INSTALL_DIR "${_ramulator_stage}"
         CMAKE_CACHE_ARGS ${_ramulator_cache_args}
         # Rebuild incrementally when the pinned submodule moves.
         BUILD_ALWAYS ON
         BUILD_BYPRODUCTS "${_ramulator_stage}/lib/libramulator.so"
      )
      install(DIRECTORY "${_ramulator_stage}/"
              DESTINATION "${PANDA_LIB_INSTALLDIR_REL}/ramulator"
              USE_SOURCE_PERMISSIONS)
      install(FILES "${_ramulator_src}/LICENSE"
              DESTINATION "${PANDA_LICENSING_INSTALLDIR_REL}/ramulator")
      message(STATUS "Ramulator 2 will be installed under ${PANDA_LIB_INSTALLDIR_REL}/ramulator")
   endif()
endif()

# Aggregate target used by scan-build (works with Ninja/Make)
add_custom_target(ext)
add_dependencies(ext
   panda_ext_headers
   panda_ext_absl
   panda_ext_pugixml
   panda_ext_mockturtle
   panda_ext_glaze
   panda_ext_buddy
)

# Native Ramulator templates are YAML; Bambu-specific records remain XML.
include(FetchContent)
set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
FetchContent_Declare(panda_yaml_cpp
   GIT_REPOSITORY https://github.com/jbeder/yaml-cpp.git
   GIT_TAG 56e3bb550c91fd7005566f19c079cb7a503223cf)
FetchContent_MakeAvailable(panda_yaml_cpp)
set_property(TARGET yaml-cpp APPEND PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES
   "$<BUILD_INTERFACE:${panda_yaml_cpp_SOURCE_DIR}/include>")
install(FILES "${panda_yaml_cpp_SOURCE_DIR}/LICENSE"
        DESTINATION "${PANDA_LICENSING_INSTALLDIR_REL}/yaml-cpp")
