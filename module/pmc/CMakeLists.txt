add_library(aldex_pmc src/PMStateMachine.cpp)
target_include_directories(aldex_pmc PUBLIC include)
target_link_libraries(aldex_pmc PUBLIC aldex_common PRIVATE aldex_warnings)

add_executable(pmc_tests tests/pm_state_machine_test.cpp tests/pm_transition_test.cpp
  tests/acceptance_test.cpp)
target_link_libraries(pmc_tests PRIVATE aldex_pmc aldex_warnings GTest::gtest_main)
gtest_discover_tests(pmc_tests)
