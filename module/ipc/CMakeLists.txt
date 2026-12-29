add_library(aldex_ipc src/Protocol.cpp src/FrameServer.cpp)
target_include_directories(aldex_ipc PUBLIC include)
target_link_libraries(aldex_ipc PRIVATE aldex_warnings)

add_executable(ipc_tests tests/protocol_test.cpp tests/frame_server_test.cpp)
target_link_libraries(ipc_tests PRIVATE aldex_ipc aldex_warnings GTest::gtest_main)
gtest_discover_tests(ipc_tests)
