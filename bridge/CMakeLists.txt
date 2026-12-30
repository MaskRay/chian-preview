set(options_td ${CMAKE_CURRENT_SOURCE_DIR}/BridgeOptions.td)
set(options_inc ${CMAKE_CURRENT_BINARY_DIR}/BridgeOptions.inc)
add_custom_command(OUTPUT ${options_inc}
  COMMAND ${LLVM_TOOLS_BINARY_DIR}/llvm-tblgen -gen-opt-parser-defs -I${LLVM_BUILD_MAIN_SRC_DIR}/include ${options_td}
    -o ${options_inc}
  DEPENDS ${options_td} ${LLVM_TOOLS_BINARY_DIR}/llvm-tblgen VERBATIM)
add_executable(lamvil-bridge lamvil-bridge.cpp Bridge.cpp Definitions.cpp EncodedFunctions.cpp
  MachineExport.cpp ${options_inc})
# The headers of the X86 target are not public.
target_include_directories(lamvil-bridge PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_include_directories(lamvil-bridge SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${LLVM_BUILD_MAIN_SRC_DIR}/lib/Target/X86
  ${LLVM_LIBRARY_DIR}/Target/X86)
separate_arguments(LLVM_DEFS NATIVE_COMMAND "${LLVM_DEFINITIONS}")
target_compile_definitions(lamvil-bridge PRIVATE ${LLVM_DEFS})
llvm_map_components_to_libnames(LLVM_LIBS Analysis AsmPrinter BitWriter CodeGen Core IPO IRReader MC Option Support Target
  X86AsmParser X86CodeGen X86Desc X86Info)
target_link_libraries(lamvil-bridge PRIVATE lamvil-passes lamvil-machine ${LLVM_LIBS})
