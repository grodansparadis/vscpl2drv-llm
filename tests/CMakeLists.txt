# Tests for vscpl2drv-llm (-DVSCPL2DRV_LLM_BUILD_TESTS=ON, then ctest)

# The driver loaded like the daemons do, by a program that links nothing
add_executable(load_driver load_driver.c)
if(UNIX)
  target_link_libraries(load_driver PRIVATE ${CMAKE_DL_LIBS})
endif()
add_dependencies(load_driver vscpl2drv-llm)
add_test(NAME load COMMAND load_driver $<TARGET_FILE:vscpl2drv-llm>)

# The parts without a model: configuration, state, actions, rules, reports
add_executable(test_core test_core.cpp)
target_link_libraries(test_core PRIVATE llm_core)
add_test(NAME core COMMAND test_core ${CMAKE_SOURCE_DIR}/examples/home/vscpl2drv-llm.json
         ${CMAKE_SOURCE_DIR}/examples/greenhouse/vscpl2drv-llm.json
         ${CMAKE_SOURCE_DIR}/examples/llama-server/vscpl2drv-llm.json
         ${CMAKE_SOURCE_DIR}/resources/vscpl2drv-llm.json)

# The driver through its HTTP API, with a mock model server (POSIX sockets)
if(NOT WIN32)
  add_executable(test_driver test_driver.cpp)
  target_link_libraries(test_driver PRIVATE llm_core)
  add_test(NAME driver COMMAND test_driver ${CMAKE_SOURCE_DIR}/examples/home/vscpl2drv-llm.json)
endif()
