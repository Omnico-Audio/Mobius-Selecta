# Runs the shared engines on the real product engines. Reads the product repos; never writes to them.
set(F ${SELECTA_FAMILY_DIR})
add_library(family_engines STATIC
    ${F}/pullup-selecta/Source/engine/Presets.cpp ${F}/pullup-selecta/Source/engine/PatternTools.cpp
    ${F}/nodal-selecta/Source/engine/NodalEngine.cpp ${F}/mobius-selecta/Source/engine/MobiusEngine.cpp)
target_include_directories(family_engines PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/inc ${F}/pullup-selecta/Source/engine ${F}/nodal-selecta/Source/engine ${F}/mobius-selecta/Source/engine)
add_executable(selecta_family_tests FamilyTests.cpp)
target_link_libraries(selecta_family_tests PRIVATE selecta_core family_engines)
target_compile_definitions(selecta_family_tests PRIVATE FAMILY_DIR="${F}")
add_test(NAME family COMMAND selecta_family_tests)
