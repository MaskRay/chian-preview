cmake_minimum_required(VERSION 3.20)
project(lamvil LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
# Without relocations at startup.
add_compile_options(-Wall -Wextra -Wmissing-prototypes -fno-exceptions -fno-rtti -fno-pie)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options(-Werror=date-time -Wimplicit-fallthrough -Wsuggest-override -Wnon-virtual-dtor
    -Wstring-conversion -Wcast-qual -Wc++98-compat-extra-semi -Wcovered-switch-default)
endif()
# Fused multiply-adds, as on arm64, would change block frequencies, and with them the output.
add_compile_options(-ffp-contract=off)
add_link_options(-no-pie)
# For --gc-sections in driver/CMakeLists.txt.
add_compile_options(-ffunction-sections -fdata-sections)
# libstdc++ checks indices by itself only at -O0.
add_compile_definitions($<$<CONFIG:Debug>:_GLIBCXX_ASSERTIONS>)
include_directories(lib)

add_subdirectory(lib)
add_subdirectory(driver)
add_subdirectory(test)
# Only the bridge depends on LLVM.
find_package(LLVM CONFIG)
if(LLVM_FOUND)
  message(STATUS "LLVM ${LLVM_PACKAGE_VERSION} in ${LLVM_DIR}")
  add_subdirectory(bridge)
  # They exchange files whose format is that of the structs in lib/IR.
  add_dependencies(lamvil lamvil-bridge)
endif()
