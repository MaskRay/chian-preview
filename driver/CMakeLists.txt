set(LAMVIL_CLANG "clang" CACHE STRING "clang, which is the front end and the linker driver")
# lamvil uses the headers that clang does.
function(lamvil_include_dirs language variable)
  execute_process(COMMAND ${LAMVIL_CLANG} -E -v -x ${language} /dev/null OUTPUT_QUIET ERROR_VARIABLE log)
  string(REGEX MATCH "<\\.\\.\\.> search starts here:.*End of search" log "${log}")
  string(REGEX MATCHALL "\n /[^\n]*" dirs "${log}")
  string(REPLACE ";" "" dirs "${dirs}")
  string(REPLACE "\n " ":" dirs "${dirs}")
  string(SUBSTRING "${dirs}" 1 -1 dirs)
  set(${variable} "${dirs}" PARENT_SCOPE)
endfunction()
lamvil_include_dirs(c LAMVIL_C_INCLUDE_DIRS)
lamvil_include_dirs(c++ LAMVIL_CXX_INCLUDE_DIRS)
add_executable(lamvil Driver.cpp Backend.cpp Frontend.cpp)
target_compile_definitions(lamvil PRIVATE LAMVIL_CLANG="${LAMVIL_CLANG}"
  LAMVIL_C_INCLUDE_DIRS="${LAMVIL_C_INCLUDE_DIRS}" LAMVIL_CXX_INCLUDE_DIRS="${LAMVIL_CXX_INCLUDE_DIRS}")
target_link_libraries(lamvil PRIVATE lamvil-lower lamvil-passes lamvil-machine lamvil-object)
add_custom_command(TARGET lamvil POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E create_symlink lamvil ${CMAKE_BINARY_DIR}/bin/lamvil++)
