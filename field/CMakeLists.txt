add_library(aldex_plant plant/src/HeaterModel.cpp plant/src/ChamberModel.cpp
  plant/src/TimeMode.cpp plant/src/FaultInjector.cpp plant/src/FaultScenario.cpp
  plant/src/TransferModel.cpp plant/src/VirtualPlant.cpp)
target_include_directories(aldex_plant PUBLIC plant/include)
target_link_libraries(aldex_plant PRIVATE yaml-cpp::yaml-cpp aldex_warnings)

add_library(aldex_plc plc/src/SoftPlc.cpp plc/src/ScanStats.cpp plc/src/FunctionBlocks.cpp
  plc/src/Interlocks.cpp plc/src/PulseSequencer.cpp plc/src/VirtualField.cpp plc/src/RealtimeLoop.cpp
  plc/src/TransferIo.cpp plc/src/Pid.cpp plc/src/BlackBoxRecorder.cpp plc/src/CauseGrade.cpp)
find_package(Threads REQUIRED)
target_include_directories(aldex_plc PUBLIC plc/include)
target_link_libraries(aldex_plc PUBLIC aldex_common aldex_plant
  PRIVATE yaml-cpp::yaml-cpp Threads::Threads aldex_warnings)

# Tests planned from the spec.
add_executable(field_tests plant/tests/plant_plan_test.cpp
  plant/tests/fault_injector_test.cpp plant/tests/fault_scenario_test.cpp plant/tests/transfer_model_test.cpp
  plc/tests/transfer_io_test.cpp plc/tests/plc_plan_test.cpp
  plc/tests/time_mode_test.cpp plc/tests/realtime_test.cpp plc/tests/pid_test.cpp
  plc/tests/black_box_test.cpp)
target_link_libraries(field_tests PRIVATE aldex_plant aldex_testing aldex_warnings GTest::gtest_main)
target_compile_definitions(field_tests PRIVATE
  ALDEX_PM_PARAMS_YAML="${CMAKE_CURRENT_SOURCE_DIR}/plant/pm_v1.yaml"
  ALDEX_ROBOT_PARAMS_YAML="${CMAKE_CURRENT_SOURCE_DIR}/plant/robot_v1.yaml"
  ALDEX_TIMING_PROFILE_YAML="${PROJECT_SOURCE_DIR}/config/timing-profile.yaml"
  ALDEX_FAULT_SCENARIO_YAML="${PROJECT_SOURCE_DIR}/config/fault-scenario.example.yaml"
  ALDEX_IO_MAP_CSV="${PROJECT_SOURCE_DIR}/common/io_map.csv"
  ALDEX_INTERLOCKS_YAML="${CMAKE_CURRENT_SOURCE_DIR}/plc/interlocks.yaml")
gtest_discover_tests(field_tests)

target_link_libraries(field_tests PRIVATE aldex_plc)

# E16. Run with `make exp E=E16`: CI machines are shared, so their timing says nothing.
add_executable(aldex_scan_bench plc/bench/scan_bench.cpp)
target_link_libraries(aldex_scan_bench PRIVATE aldex_plc aldex_warnings)

# E8. Run with `make exp E=E8`.
add_executable(aldex_heater_bench plc/bench/heater_bench.cpp)
target_link_libraries(aldex_heater_bench PRIVATE aldex_plc aldex_warnings)
