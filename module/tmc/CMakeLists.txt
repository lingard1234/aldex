add_library(aldex_tmc src/WaferRobot.cpp src/LoadLock.cpp src/TmcController.cpp)
target_include_directories(aldex_tmc PUBLIC include)
target_link_libraries(aldex_tmc PUBLIC aldex_pmc PRIVATE aldex_warnings)

add_executable(tmc_tests tests/tmc_test.cpp)
target_link_libraries(tmc_tests PRIVATE aldex_tmc aldex_warnings GTest::gtest_main)
gtest_discover_tests(tmc_tests)
