# The Module process. Until the PLC is a separate process (W9), it also hosts the Soft PLC and the
# plant, so this is the only place that links module/ and field/ together.
add_library(aldex_module_app src/ModuleApp.cpp src/Config.cpp src/Options.cpp
  src/BlackBoxNotes.cpp src/CauseReporter.cpp)
target_include_directories(aldex_module_app PUBLIC include)
target_link_libraries(aldex_module_app PUBLIC aldex_pmc aldex_tmc aldex_plc aldex_ipc PRIVATE yaml-cpp::yaml-cpp aldex_warnings)

add_executable(aldex_module src/main.cpp)
target_link_libraries(aldex_module PRIVATE aldex_module_app aldex_warnings)

add_executable(module_app_tests tests/module_app_test.cpp tests/config_test.cpp tests/options_test.cpp
  tests/fault_response_plan_test.cpp tests/timing_profile_test.cpp tests/recipe_run_test.cpp
  tests/fdc_run_test.cpp tests/wafer_transfer_test.cpp tests/cause_report_test.cpp)
target_link_libraries(module_app_tests PRIVATE aldex_module_app aldex_testing
  aldex_warnings yaml-cpp::yaml-cpp GTest::gtest_main)
target_compile_definitions(module_app_tests PRIVATE
  ALDEX_IO_MAP_CSV="${PROJECT_SOURCE_DIR}/common/io_map.csv"
  ALDEX_INTERLOCKS_YAML="${PROJECT_SOURCE_DIR}/field/plc/interlocks.yaml"
  ALDEX_ROBOT_PARAMS_YAML="${PROJECT_SOURCE_DIR}/field/plant/robot_v1.yaml"
  ALDEX_FAULT_SCENARIO_YAML="${PROJECT_SOURCE_DIR}/config/fault-scenario.example.yaml"
  ALDEX_PM_YAML="${PROJECT_SOURCE_DIR}/field/plant/pm_v1.yaml"
  ALDEX_CONFIG_YML="${PROJECT_SOURCE_DIR}/config/aldex.yml"
  ALDEX_TIMING_PROFILE_YAML="${PROJECT_SOURCE_DIR}/config/timing-profile.yaml")
gtest_discover_tests(module_app_tests)

# E18. Run with `make exp E=E18`.
add_executable(aldex_cause_bench bench/cause_bench.cpp)
target_link_libraries(aldex_cause_bench PRIVATE aldex_module_app aldex_warnings)
