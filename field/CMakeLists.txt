# Tests planned from the spec. Library targets are added in W2 (plant) and W3 (plc).
add_executable(field_tests plant/tests/plant_plan_test.cpp plc/tests/plc_plan_test.cpp)
target_link_libraries(field_tests PRIVATE aldex_testing aldex_warnings GTest::gtest_main)
gtest_discover_tests(field_tests)
