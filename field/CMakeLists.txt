add_library(aldex_plant INTERFACE)
target_include_directories(aldex_plant INTERFACE plant/include)

add_library(aldex_plc plc/src/SoftPlc.cpp plc/src/ScanStats.cpp)
target_include_directories(aldex_plc PUBLIC plc/include)
target_link_libraries(aldex_plc PUBLIC aldex_common aldex_plant PRIVATE aldex_warnings)

# Tests planned from the spec.
add_executable(field_tests plant/tests/plant_plan_test.cpp plc/tests/plc_plan_test.cpp)
target_link_libraries(field_tests PRIVATE aldex_testing aldex_warnings GTest::gtest_main)
gtest_discover_tests(field_tests)

# The scan statistics test (PLC-01) needs the PLC library.
target_link_libraries(field_tests PRIVATE aldex_plc)

# E16. Run with `make exp E=E16`: CI machines are shared, so their timing says nothing.
add_executable(aldex_scan_bench plc/bench/scan_bench.cpp)
target_link_libraries(aldex_scan_bench PRIVATE aldex_plc aldex_warnings)
