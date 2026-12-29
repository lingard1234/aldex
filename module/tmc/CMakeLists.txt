# Tests planned from the spec. The library target is added in W5.
add_executable(tmc_tests tests/tmc_plan_test.cpp)
target_link_libraries(tmc_tests PRIVATE aldex_testing aldex_warnings GTest::gtest_main)
gtest_discover_tests(tmc_tests)
