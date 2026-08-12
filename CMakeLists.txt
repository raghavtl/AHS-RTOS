cmake_minimum_required(VERSION 3.14)
project(AHS_RTOS VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(AHS-RTOS main.cpp src/core/System.cpp src/core/Task.cpp src/workload/Workload.cpp src/workload/WorkloadParser.cpp src/execution/SimulationClock.cpp src/execution/ExecutionResult.cpp src/execution/ExecutionEngine.cpp src/scheduler/Scheduler.cpp)
target_include_directories(AHS-RTOS PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/release-1.12.1.zip
)
# For Windows: Prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()

add_executable(SystemTest tests/core/SystemTest.cpp src/core/System.cpp)
target_include_directories(SystemTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(SystemTest PRIVATE gtest_main)

add_executable(TaskTest tests/core/TaskTest.cpp src/core/Task.cpp)
add_executable(WorkloadTest tests/workload/WorkloadParserTest.cpp src/core/Task.cpp src/workload/Workload.cpp src/workload/WorkloadParser.cpp)
target_include_directories(TaskTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(TaskTest PRIVATE gtest_main)

target_include_directories(WorkloadTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(WorkloadTest PRIVATE gtest_main)

add_executable(ExecutionEngineTest tests/execution/ExecutionEngineTest.cpp src/core/Task.cpp src/workload/Workload.cpp src/execution/SimulationClock.cpp src/execution/ExecutionResult.cpp src/execution/ExecutionEngine.cpp src/scheduler/Scheduler.cpp)
target_include_directories(ExecutionEngineTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ExecutionEngineTest PRIVATE gtest_main)

add_executable(SchedulerTest tests/scheduler/SchedulerTest.cpp src/core/Task.cpp src/scheduler/Scheduler.cpp)
target_include_directories(SchedulerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(SchedulerTest PRIVATE gtest_main)

include(GoogleTest)
gtest_discover_tests(SystemTest)
gtest_discover_tests(TaskTest)
gtest_discover_tests(WorkloadTest)
gtest_discover_tests(ExecutionEngineTest)
gtest_discover_tests(SchedulerTest)
