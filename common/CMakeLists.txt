add_library(aldex_common INTERFACE)
target_include_directories(aldex_common INTERFACE include)

add_executable(common_tests tests/blackbox_test.cpp)
target_link_libraries(common_tests PRIVATE aldex_common aldex_warnings GTest::gtest_main)
gtest_discover_tests(common_tests)
