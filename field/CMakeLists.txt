add_library(aldex_plant plant/src/HeaterModel.cpp)
target_include_directories(aldex_plant PUBLIC plant/include)
target_link_libraries(aldex_plant PRIVATE yaml-cpp::yaml-cpp aldex_warnings)

add_library(aldex_plc plc/src/SoftPlc.cpp)
target_include_directories(aldex_plc PUBLIC plc/include)
target_link_libraries(aldex_plc PUBLIC aldex_common aldex_plant PRIVATE aldex_warnings)

# Tests planned from the spec.
add_executable(field_tests plant/tests/plant_plan_test.cpp plc/tests/plc_plan_test.cpp)
target_link_libraries(field_tests PRIVATE aldex_plant aldex_testing aldex_warnings GTest::gtest_main)
target_compile_definitions(field_tests PRIVATE
  ALDEX_PM_PARAMS_YAML="${CMAKE_CURRENT_SOURCE_DIR}/plant/pm_v1.yaml")
gtest_discover_tests(field_tests)
