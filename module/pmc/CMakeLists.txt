add_library(aldex_pmc src/PMStateMachine.cpp src/PMCController.cpp src/TagService.cpp
  src/Recipe.cpp src/RecipeExecutor.cpp src/FdcMonitor.cpp src/AlarmManager.cpp)
target_include_directories(aldex_pmc PUBLIC include)
target_link_libraries(aldex_pmc PUBLIC aldex_common PRIVATE yaml-cpp::yaml-cpp aldex_warnings)

add_executable(pmc_tests tests/pm_state_machine_test.cpp tests/pm_transition_test.cpp
  tests/pm_random_test.cpp tests/acceptance_test.cpp tests/recipe_test.cpp
  tests/plc_interface_plan_test.cpp tests/fdc_alarm_plan_test.cpp tests/pmc_alarm_test.cpp tests/tag_service_test.cpp)
target_link_libraries(pmc_tests PRIVATE aldex_pmc aldex_testing aldex_warnings GTest::gtest_main)
# PIF-T5: a broken IO map fails the tests, and so the CI build.
target_compile_definitions(pmc_tests PRIVATE
  ALDEX_IO_MAP_CSV="${PROJECT_SOURCE_DIR}/common/io_map.csv"
  ALDEX_TIMING_PROFILE_YAML="${PROJECT_SOURCE_DIR}/config/timing-profile.yaml")
gtest_discover_tests(pmc_tests)
