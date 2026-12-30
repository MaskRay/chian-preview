add_executable(encoder-test Target/X86/encoder-test.cpp)
target_link_libraries(encoder-test PRIVATE lamvil-codegen)
add_executable(instructions-test Target/X86/instructions-test.cpp)
target_link_libraries(instructions-test PRIVATE lamvil-machine)
