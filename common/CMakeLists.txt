add_library(aldex_common src/IoMap.cpp src/PlcMemory.cpp src/SimDriver.cpp src/StepTable.cpp
  src/StepTableWords.cpp src/BlackBoxDump.cpp src/CauseReport.cpp)
target_include_directories(aldex_common PUBLIC include)
target_link_libraries(aldex_common PRIVATE aldex_warnings)

# Test helpers shared by every module. Not part of the product.
add_library(aldex_testing INTERFACE)
target_include_directories(aldex_testing INTERFACE testing/include)
target_link_libraries(aldex_testing INTERFACE GTest::gtest)

add_executable(common_tests tests/blackbox_test.cpp tests/plc_memory_test.cpp)
target_link_libraries(common_tests PRIVATE aldex_common aldex_warnings GTest::gtest_main)
gtest_discover_tests(common_tests)
