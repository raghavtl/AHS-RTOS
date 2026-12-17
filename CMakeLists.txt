cmake_minimum_required(VERSION 3.14)
project(AHS_RTOS VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)
set(AHS_NETWORK_LIBRARIES Threads::Threads)
if(WIN32)
    list(APPEND AHS_NETWORK_LIBRARIES ws2_32)
endif()

# Phase 24: capture git commit and build type for reproducibility manifest (honest, not fabricated)
if(EXISTS "${CMAKE_SOURCE_DIR}/.git")
  execute_process(COMMAND git rev-parse --short HEAD WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE AHS_GIT_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
if(NOT AHS_GIT_COMMIT)
  set(AHS_GIT_COMMIT "unknown")
endif()
if(NOT CMAKE_BUILD_TYPE)
  set(AHS_BUILD_TYPE_STR "unknown")
else()
  set(AHS_BUILD_TYPE_STR "${CMAKE_BUILD_TYPE}")
endif()
add_compile_definitions(AHS_GIT_COMMIT="${AHS_GIT_COMMIT}")
add_compile_definitions(AHS_BUILD_TYPE="${AHS_BUILD_TYPE_STR}")

file(GLOB_RECURSE AHS_BUILD_INPUTS RELATIVE "${CMAKE_SOURCE_DIR}" CONFIGURE_DEPENDS
  "src/*.cpp" "src/*.h" "tools/ahsctl/*.cpp" "tools/ahsctl/*.h"
  "dashboard/*.js" "dashboard/*.html" "dashboard/*.css" "python/ahsexp/*.py" "python/ahs_capture/*.py")
list(APPEND AHS_BUILD_INPUTS CMakeLists.txt main.cpp)
list(SORT AHS_BUILD_INPUTS)
set(AHS_SOURCE_DIGEST_INPUT "")
foreach(input IN LISTS AHS_BUILD_INPUTS)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/${input}")
  file(SHA256 "${CMAKE_SOURCE_DIR}/${input}" digest)
  string(APPEND AHS_SOURCE_DIGEST_INPUT "${input}=${digest}\n")
endforeach()
string(SHA256 AHS_SOURCE_FINGERPRINT "${AHS_SOURCE_DIGEST_INPUT}")
string(TIMESTAMP AHS_BUILD_TIMESTAMP "%Y-%m-%dT%H:%M:%SZ" UTC)
set_property(SOURCE src/reproducibility/SoftwareIdentity.cpp APPEND PROPERTY COMPILE_DEFINITIONS
  AHS_BUILD_TIMESTAMP="${AHS_BUILD_TIMESTAMP}"
  AHS_SOURCE_FINGERPRINT="${AHS_SOURCE_FINGERPRINT}")

add_executable(AHS-RTOS
    main.cpp
    src/core/System.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/workload/WorkloadParser.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/realtime/GlobalSchedulabilityAnalyzer.cpp
    src/classification/WorkloadClassifier.cpp
    src/adaptive/AdaptiveScheduler.cpp
    src/experiment/JsonResultWriter.cpp
    src/dashboard/DashboardDataProvider.cpp
    src/dashboard/DashboardController.cpp
)
target_include_directories(AHS-RTOS PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(AHS-RTOS PRIVATE
    AHS_RTOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

include(CTest)
if(BUILD_TESTING)
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/refs/tags/release-1.12.1.zip
)
# For Windows: Prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "Exclude test libraries from the application install" FORCE)
FetchContent_MakeAvailable(googletest)

file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/tests/golden")
configure_file(
    "${CMAKE_SOURCE_DIR}/tests/golden/golden_workload.txt"
    "${CMAKE_BINARY_DIR}/tests/golden/golden_workload.txt"
    COPYONLY
)

add_executable(SystemTest tests/core/SystemTest.cpp src/core/System.cpp)
target_include_directories(SystemTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(SystemTest PRIVATE gtest_main)

add_executable(TaskTest tests/core/TaskTest.cpp src/core/Task.cpp)
add_executable(WorkloadTest tests/workload/WorkloadParserTest.cpp src/core/Task.cpp src/workload/Workload.cpp src/workload/WorkloadParser.cpp)
target_include_directories(TaskTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(TaskTest PRIVATE gtest_main)

target_include_directories(WorkloadTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(WorkloadTest PRIVATE gtest_main)

add_executable(ExecutionEngineTest
    tests/execution/ExecutionEngineTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
)
target_include_directories(ExecutionEngineTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ExecutionEngineTest PRIVATE gtest_main)

add_executable(SchedulerTest
    tests/scheduler/SchedulerTest.cpp
    src/core/Task.cpp
    src/scheduler/Scheduler.cpp
)
target_include_directories(SchedulerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(SchedulerTest PRIVATE gtest_main)

add_executable(FCFSSchedulerTest
    tests/scheduler/FCFSSchedulerTest.cpp
    src/core/Task.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
)
target_include_directories(FCFSSchedulerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(FCFSSchedulerTest PRIVATE gtest_main)

add_executable(SJFSchedulerTest
    tests/scheduler/SJFSchedulerTest.cpp
    src/core/Task.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/SJFScheduler.cpp
)
target_include_directories(SJFSchedulerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(SJFSchedulerTest PRIVATE gtest_main)

add_executable(PrioritySchedulerTest
    tests/scheduler/PrioritySchedulerTest.cpp
    src/core/Task.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/PriorityScheduler.cpp
)
target_include_directories(PrioritySchedulerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(PrioritySchedulerTest PRIVATE gtest_main)

add_executable(RoundRobinSchedulerTest
    tests/scheduler/RoundRobinSchedulerTest.cpp
    src/core/Task.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
)
target_include_directories(RoundRobinSchedulerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(RoundRobinSchedulerTest PRIVATE gtest_main)

add_executable(EDFSchedulerTest
    tests/scheduler/EDFSchedulerTest.cpp
    src/core/Task.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/EDFScheduler.cpp
)
target_include_directories(EDFSchedulerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(EDFSchedulerTest PRIVATE gtest_main)

add_executable(RMSchedulerTest
    tests/scheduler/RMSchedulerTest.cpp
    src/core/Task.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/RMScheduler.cpp
)
target_include_directories(RMSchedulerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(RMSchedulerTest PRIVATE gtest_main)

add_executable(GoldenWorkloadTest
    tests/golden/GoldenWorkloadTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/workload/WorkloadParser.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
)
target_include_directories(GoldenWorkloadTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(GoldenWorkloadTest PRIVATE
    AHS_RTOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    AHS_RTOS_BINARY_DIR="${CMAKE_BINARY_DIR}"
)
target_link_libraries(GoldenWorkloadTest PRIVATE gtest_main)

add_executable(RealtimeTest
    tests/realtime/RealtimeTypesTest.cpp
    tests/realtime/UtilizationAnalyzerTest.cpp
    tests/realtime/RMAnalyzerTest.cpp
    tests/realtime/EDFAnalyzerTest.cpp
    tests/realtime/SchedulabilityAnalyzerTest.cpp
    tests/realtime/GlobalSchedulabilityAnalyzerTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/GlobalSchedulabilityAnalyzer.cpp
)
target_include_directories(RealtimeTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(RealtimeTest PRIVATE gtest_main)

add_executable(RealtimeIntegrationTest
    tests/realtime/DeadlineAnalyzerTest.cpp
    tests/realtime/RealtimeIntegrationTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
)
target_include_directories(RealtimeIntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(RealtimeIntegrationTest PRIVATE gtest_main)

add_executable(CliHelpTest tests/cli/CliHelpTest.cpp)
target_include_directories(CliHelpTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(CliHelpTest PRIVATE gtest_main)
target_compile_definitions(CliHelpTest PRIVATE AHS_RTOS_BINARY="$<TARGET_FILE:AHS-RTOS>")
add_dependencies(CliHelpTest AHS-RTOS)

add_executable(ResponseTimeAnalyzerTest
    tests/realtime/ResponseTimeAnalyzerTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/realtime/RMAnalyzer.cpp
)
target_include_directories(ResponseTimeAnalyzerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ResponseTimeAnalyzerTest PRIVATE gtest_main)

add_executable(ResponseTimeIntegrationTest
    tests/realtime/ResponseTimeIntegrationTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
)
target_include_directories(ResponseTimeIntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ResponseTimeIntegrationTest PRIVATE gtest_main)

add_executable(DashboardControllerTest
    tests/dashboard/DashboardControllerTest.cpp
    src/dashboard/DashboardDataProvider.cpp
    src/dashboard/DashboardController.cpp
)
target_include_directories(DashboardControllerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(DashboardControllerTest PRIVATE gtest_main)

include(GoogleTest)
gtest_discover_tests(SystemTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(TaskTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(WorkloadTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(ExecutionEngineTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(SchedulerTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(FCFSSchedulerTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(SJFSchedulerTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(PrioritySchedulerTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(RoundRobinSchedulerTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(EDFSchedulerTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(RMSchedulerTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(GoldenWorkloadTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(RealtimeTest PROPERTIES TIMEOUT 120)
gtest_discover_tests(RealtimeIntegrationTest PROPERTIES TIMEOUT 120)
gtest_discover_tests(ResponseTimeAnalyzerTest PROPERTIES TIMEOUT 120)
gtest_discover_tests(ResponseTimeIntegrationTest PROPERTIES TIMEOUT 120)
gtest_discover_tests(CliHelpTest WORKING_DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTIES TIMEOUT 120)
gtest_discover_tests(DashboardControllerTest PROPERTIES TIMEOUT 60)

add_executable(WorkloadClassifierTest
    tests/classification/WorkloadClassifierTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/classification/WorkloadClassifier.cpp
)
target_include_directories(WorkloadClassifierTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(WorkloadClassifierTest PRIVATE gtest_main)

add_executable(AdaptiveSchedulerTest
    tests/adaptive/AdaptiveSchedulerTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/classification/WorkloadClassifier.cpp
    src/adaptive/AdaptiveScheduler.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
)
target_include_directories(AdaptiveSchedulerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(AdaptiveSchedulerTest PRIVATE gtest_main)

add_executable(AdaptiveIntegrationTest
    tests/adaptive/AdaptiveIntegrationTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/classification/WorkloadClassifier.cpp
    src/adaptive/AdaptiveScheduler.cpp
)
target_include_directories(AdaptiveIntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(AdaptiveIntegrationTest PRIVATE gtest_main)

gtest_discover_tests(WorkloadClassifierTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(AdaptiveSchedulerTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(AdaptiveIntegrationTest PROPERTIES TIMEOUT 60)

add_executable(CoreTest
    tests/execution/CoreTest.cpp
    src/execution/Core.cpp
)
target_include_directories(CoreTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(CoreTest PRIVATE gtest_main)

add_executable(MultiCoreExecutionTest
    tests/execution/MultiCoreExecutionTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/Core.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/realtime/DeadlineAnalyzer.cpp
)
target_include_directories(MultiCoreExecutionTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(MultiCoreExecutionTest PRIVATE gtest_main)

add_executable(MultiCoreExecutionResultTest
    tests/execution/MultiCoreExecutionResultTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/Core.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/scheduler/Scheduler.cpp
)
target_include_directories(MultiCoreExecutionResultTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(MultiCoreExecutionResultTest PRIVATE gtest_main)

gtest_discover_tests(CoreTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(MultiCoreExecutionTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(MultiCoreExecutionResultTest PROPERTIES TIMEOUT 60)

add_executable(Phase11SchedulerTest
    tests/scheduler/Phase11EDFTest.cpp
    tests/scheduler/Phase11RMSchedulerTest.cpp
    src/core/Task.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
)
target_include_directories(Phase11SchedulerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(Phase11SchedulerTest PRIVATE gtest_main)

add_executable(Phase11IntegrationTest
    tests/realtime/Phase11IntegrationTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
)
target_include_directories(Phase11IntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(Phase11IntegrationTest PRIVATE gtest_main)

gtest_discover_tests(Phase11SchedulerTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(Phase11IntegrationTest PROPERTIES TIMEOUT 120)

add_executable(Phase12HybridTest
    tests/scheduler/HybridSchedulerTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/ExecutionResult.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/classification/WorkloadClassifier.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/adaptive/AdaptiveScheduler.cpp
)
target_include_directories(Phase12HybridTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_link_libraries(Phase12HybridTest PRIVATE gtest_main)

add_executable(Phase12IntegrationTest
    tests/integration/HybridIntegrationTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/classification/WorkloadClassifier.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
)
target_include_directories(Phase12IntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_link_libraries(Phase12IntegrationTest PRIVATE gtest_main)

gtest_discover_tests(Phase12HybridTest PROPERTIES TIMEOUT 120)
gtest_discover_tests(Phase12IntegrationTest PROPERTIES TIMEOUT 120)

add_executable(Phase13HybridTest
    tests/scheduler/MultiCoreSchedulerTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/ExecutionResult.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/classification/WorkloadClassifier.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/adaptive/AdaptiveScheduler.cpp
)
target_include_directories(Phase13HybridTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_link_libraries(Phase13HybridTest PRIVATE gtest_main)

add_executable(Phase13IntegrationTest
    tests/integration/MultiCoreIntegrationTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/classification/WorkloadClassifier.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/adaptive/AdaptiveScheduler.cpp
)
target_include_directories(Phase13IntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_link_libraries(Phase13IntegrationTest PRIVATE gtest_main)

gtest_discover_tests(Phase13HybridTest PROPERTIES TIMEOUT 120)
gtest_discover_tests(Phase13IntegrationTest PROPERTIES TIMEOUT 120)

add_executable(Phase14IntegrationTest
    tests/integration/Phase14IntegrationTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/classification/WorkloadClassifier.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/adaptive/AdaptiveScheduler.cpp
)
target_include_directories(Phase14IntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_link_libraries(Phase14IntegrationTest PRIVATE gtest_main)

gtest_discover_tests(Phase14IntegrationTest PROPERTIES TIMEOUT 120)

add_executable(LoadBalancerTest
    tests/scheduler/LoadBalancerTest.cpp
    src/core/Task.cpp
    src/scheduler/LoadBalancer.cpp
)
target_include_directories(LoadBalancerTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_link_libraries(LoadBalancerTest PRIVATE gtest_main)

add_executable(Phase15IntegrationTest
    tests/integration/Phase15IntegrationTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/scheduler/LoadBalancer.cpp
    src/classification/WorkloadClassifier.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/adaptive/AdaptiveScheduler.cpp
)
target_include_directories(Phase15IntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_link_libraries(Phase15IntegrationTest PRIVATE gtest_main)

gtest_discover_tests(LoadBalancerTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(Phase15IntegrationTest PROPERTIES TIMEOUT 120)

add_executable(GlobalReadyQueueTest
    tests/scheduler/GlobalReadyQueueTest.cpp
    src/core/Task.cpp
)
target_include_directories(GlobalReadyQueueTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_link_libraries(GlobalReadyQueueTest PRIVATE gtest_main)

add_executable(Phase16IntegrationTest
    tests/integration/Phase16IntegrationTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/classification/WorkloadClassifier.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/adaptive/AdaptiveScheduler.cpp
)
target_include_directories(Phase16IntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_link_libraries(Phase16IntegrationTest PRIVATE gtest_main)

gtest_discover_tests(GlobalReadyQueueTest PROPERTIES TIMEOUT 60)
gtest_discover_tests(Phase16IntegrationTest PROPERTIES TIMEOUT 120)

add_executable(Phase17IntegrationTest
    tests/integration/Phase17IntegrationTest.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/classification/WorkloadClassifier.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/realtime/GlobalSchedulabilityAnalyzer.cpp
    src/adaptive/AdaptiveScheduler.cpp
)
target_include_directories(Phase17IntegrationTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_link_libraries(Phase17IntegrationTest PRIVATE gtest_main)

gtest_discover_tests(Phase17IntegrationTest PROPERTIES TIMEOUT 120)

# ----------------------------------------------------------------------------
# Phase 19: application / experiment orchestration boundary
# ----------------------------------------------------------------------------
add_executable(Phase19ExperimentTest
    tests/application/ExperimentServiceTest.cpp
    src/application/ExperimentValidator.cpp
    src/application/ExperimentService.cpp
    src/application/adapters/WorkloadAdapter.cpp
    src/application/adapters/SchedulerAdapter.cpp
    src/application/adapters/AnalysisAdapter.cpp
    src/application/adapters/ResultAdapter.cpp
    src/core/System.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/workload/WorkloadParser.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/classification/WorkloadClassifier.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/realtime/GlobalSchedulabilityAnalyzer.cpp
    src/adaptive/AdaptiveScheduler.cpp
    src/experiment/JsonResultWriter.cpp
)
target_include_directories(Phase19ExperimentTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_compile_definitions(Phase19ExperimentTest PRIVATE
    AHS_RTOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(Phase19ExperimentTest PRIVATE gtest_main)

gtest_discover_tests(Phase19ExperimentTest PROPERTIES TIMEOUT 120)
endif()

# ----------------------------------------------------------------------------
# Phase 20: production REST / HTTP API boundary
# ----------------------------------------------------------------------------
# Engine + Phase 19 application sources shared by the API server executable
# and the Phase 20 test binary (the exact source set the Phase 19 test uses).
set(AHS_ENGINE_SOURCES
    src/core/System.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/workload/WorkloadParser.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/realtime/GlobalSchedulabilityAnalyzer.cpp
    src/classification/WorkloadClassifier.cpp
    src/adaptive/AdaptiveScheduler.cpp
    src/experiment/JsonResultWriter.cpp
)
set(AHS_APP_SOURCES
    src/application/ExperimentValidator.cpp
    src/application/ExperimentService.cpp
    src/application/adapters/WorkloadAdapter.cpp
    src/application/adapters/SchedulerAdapter.cpp
    src/application/adapters/AnalysisAdapter.cpp
    src/application/adapters/ResultAdapter.cpp
)
set(AHS_API_SOURCES
    src/api/ApiJson.cpp
    src/api/HttpServer.cpp
    src/api/RequestMapper.cpp
    src/api/ResponseMapper.cpp
    src/api/ApiController.cpp
    src/api/StaticAssets.cpp
    src/api/BenchmarkRequestMapper.cpp
    src/api/BenchmarkResponseMapper.cpp
)
set(AHS_BENCHMARK_SOURCES
    src/benchmark/BenchmarkProfile.cpp
    src/benchmark/WorkloadGenerator.cpp
    src/benchmark/BenchmarkConfig.cpp
    src/benchmark/BenchmarkMetrics.cpp
    src/benchmark/BenchmarkValidator.cpp
    src/benchmark/BenchmarkComparison.cpp
    src/benchmark/BenchmarkExporter.cpp
    src/benchmark/BenchmarkRunner.cpp
    src/benchmark/BenchmarkReproducibility.cpp
    src/benchmark/BenchmarkStore.cpp
)
set(AHS_REPRO_SOURCES
    src/reproducibility/SoftwareIdentity.cpp
    src/reproducibility/ExperimentCanonical.cpp
    src/reproducibility/ExperimentIdentity.cpp
    src/reproducibility/ExperimentManifest.cpp
    src/reproducibility/ExperimentStore.cpp
    src/reproducibility/ReplayService.cpp
)
set(AHS_VALIDATION_SOURCES
    src/validation/ExperimentValidator.cpp
)

set(AHS_RUNTIME_SOURCES
    ${AHS_ENGINE_SOURCES}
    ${AHS_APP_SOURCES}
    ${AHS_API_SOURCES}
    ${AHS_BENCHMARK_SOURCES}
    ${AHS_REPRO_SOURCES}
    ${AHS_VALIDATION_SOURCES}
)

add_executable(AHS-RTOS-API
    src/api/ServerMain.cpp
    ${AHS_RUNTIME_SOURCES}
)
target_include_directories(AHS-RTOS-API PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_compile_definitions(AHS-RTOS-API PRIVATE
    AHS_RTOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(AHS-RTOS-API PRIVATE ${AHS_NETWORK_LIBRARIES})

# ----------------------------------------------------------------------------
# Phase 22: terminal control (ahsctl) + its integration tests
# ----------------------------------------------------------------------------
add_executable(AHS-CTL
    tools/ahsctl/main.cpp
    tools/ahsctl/terminal.cpp
    tools/ahsctl/report.cpp
    tools/ahsctl/benchmark.cpp
    src/api/ApiJson.cpp
    ${AHS_BENCHMARK_SOURCES}
    ${AHS_REPRO_SOURCES}
    ${AHS_VALIDATION_SOURCES}
    src/core/System.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/workload/WorkloadParser.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/realtime/GlobalSchedulabilityAnalyzer.cpp
    src/classification/WorkloadClassifier.cpp
    src/adaptive/AdaptiveScheduler.cpp
    src/experiment/JsonResultWriter.cpp
    src/application/ExperimentValidator.cpp
    src/application/ExperimentService.cpp
    src/application/adapters/WorkloadAdapter.cpp
    src/application/adapters/SchedulerAdapter.cpp
    src/application/adapters/AnalysisAdapter.cpp
    src/application/adapters/ResultAdapter.cpp
)
target_include_directories(AHS-CTL PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_compile_definitions(AHS-CTL PRIVATE
    AHS_RTOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(AHS-CTL PRIVATE ${AHS_NETWORK_LIBRARIES})

if(MINGW)
    # Install binaries that also start on machines without the MinGW runtime.
    foreach(target AHS-RTOS AHS-RTOS-API AHS-CTL)
        target_link_options(${target} PRIVATE -static)
    endforeach()
endif()
install(TARGETS AHS-RTOS AHS-RTOS-API AHS-CTL RUNTIME DESTINATION .)
install(DIRECTORY dashboard/ DESTINATION dashboard
        FILES_MATCHING PATTERN "*.html" PATTERN "*.css" PATTERN "*.js")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    install(DIRECTORY python/ahs_capture DESTINATION python FILES_MATCHING PATTERN "*.py"
            PATTERN "__pycache__" EXCLUDE)
endif()
install(DIRECTORY examples/workloads DESTINATION examples
        FILES_MATCHING PATTERN "*.txt")

if(BUILD_TESTING)
add_executable(AhsCtlTest
    tests/cli/AhsCtlTest.cpp
)
target_include_directories(AhsCtlTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_compile_definitions(AhsCtlTest PRIVATE
    AHS_RTOS_API_BINARY="$<TARGET_FILE:AHS-RTOS-API>"
    AHS_CTL_BINARY="$<TARGET_FILE:AHS-CTL>")
target_link_libraries(AhsCtlTest PRIVATE gtest_main ${AHS_NETWORK_LIBRARIES})

gtest_discover_tests(AhsCtlTest PROPERTIES TIMEOUT 120)

add_executable(Phase20ApiTest
    tests/api/ApiJsonTest.cpp
    tests/api/RequestMapperTest.cpp
    tests/api/ApiHttpTest.cpp
    ${AHS_RUNTIME_SOURCES}
)
target_include_directories(Phase20ApiTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
                          ${CMAKE_SOURCE_DIR})
target_compile_definitions(Phase20ApiTest PRIVATE
    AHS_RTOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(Phase20ApiTest PRIVATE gtest_main ${AHS_NETWORK_LIBRARIES})

gtest_discover_tests(Phase20ApiTest PROPERTIES TIMEOUT 120)

# ----------------------------------------------------------------------------
# Phase 21: dashboard / visualization layer
# ----------------------------------------------------------------------------
add_executable(Phase21DashboardTest
    tests/dashboard/DashboardSourceTest.cpp
    tests/dashboard/DashboardHttpTest.cpp
    ${AHS_RUNTIME_SOURCES}
)
target_include_directories(Phase21DashboardTest PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR})
target_compile_definitions(Phase21DashboardTest PRIVATE
    AHS_RTOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(Phase21DashboardTest PRIVATE gtest_main ${AHS_NETWORK_LIBRARIES})

gtest_discover_tests(Phase21DashboardTest PROPERTIES TIMEOUT 120)

# Node unit tests for the dashboard JS modules (model.js / client.js).
# Plain-assert tests, no framework; skipped when node is unavailable.
set(AHS_DASHBOARD_JS_TESTS
    "${CMAKE_SOURCE_DIR}/tests/dashboard/js/unit_tests.js")
find_program(NODE_EXECUTABLE node)
if(NODE_EXECUTABLE)
    add_test(NAME Phase21DashboardNodeUnitTests
             COMMAND ${NODE_EXECUTABLE} ${AHS_DASHBOARD_JS_TESTS})
    set_tests_properties(Phase21DashboardNodeUnitTests PROPERTIES
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        TIMEOUT 60)
endif()

# ----------------------------------------------------------------------------
# Phase 22: benchmark & reproducible experiment framework
# ----------------------------------------------------------------------------
add_executable(Phase22BenchmarkTest
    tests/benchmark/BenchmarkGeneratorTest.cpp
    tests/benchmark/BenchmarkRunnerTest.cpp
    tests/benchmark/BenchmarkValidatorTest.cpp
    tests/benchmark/BenchmarkExporterTest.cpp
    tests/benchmark/BenchmarkComparisonTest.cpp
    tests/benchmark/BenchmarkReproducibilityTest.cpp
    tests/benchmark/BenchmarkCliTest.cpp
    src/api/ApiJson.cpp
    ${AHS_BENCHMARK_SOURCES}
    src/core/System.cpp
    src/core/Task.cpp
    src/workload/Workload.cpp
    src/workload/WorkloadParser.cpp
    src/execution/SimulationClock.cpp
    src/execution/ExecutionResult.cpp
    src/execution/ExecutionEngine.cpp
    src/scheduler/LoadBalancer.cpp
    src/execution/Core.cpp
    src/scheduler/Scheduler.cpp
    src/scheduler/FCFSScheduler.cpp
    src/scheduler/SJFScheduler.cpp
    src/scheduler/PriorityScheduler.cpp
    src/scheduler/RoundRobinScheduler.cpp
    src/scheduler/EDFScheduler.cpp
    src/scheduler/RMScheduler.cpp
    src/scheduler/HybridScheduler.cpp
    src/scheduler/HybridSchedulerTypes.cpp
    src/scheduler/MultiCoreScheduler.cpp
    src/scheduler/MultiCoreMetrics.cpp
    src/realtime/UtilizationAnalyzer.cpp
    src/realtime/RMAnalyzer.cpp
    src/realtime/EDFAnalyzer.cpp
    src/realtime/SchedulabilityAnalyzer.cpp
    src/realtime/DeadlineAnalyzer.cpp
    src/realtime/GlobalSchedulabilityAnalyzer.cpp
    src/classification/WorkloadClassifier.cpp
    src/adaptive/AdaptiveScheduler.cpp
    src/experiment/JsonResultWriter.cpp
    src/application/ExperimentValidator.cpp
    src/application/ExperimentService.cpp
    src/application/adapters/WorkloadAdapter.cpp
    src/application/adapters/SchedulerAdapter.cpp
    src/application/adapters/AnalysisAdapter.cpp
    src/application/adapters/ResultAdapter.cpp
)
target_sources(Phase22BenchmarkTest PRIVATE src/reproducibility/ExperimentCanonical.cpp)
target_include_directories(Phase22BenchmarkTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR})
target_compile_definitions(Phase22BenchmarkTest PRIVATE AHS_RTOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}" AHS_CTL_BINARY="$<TARGET_FILE:AHS-CTL>")
target_link_libraries(Phase22BenchmarkTest PRIVATE gtest_main ${AHS_NETWORK_LIBRARIES})
gtest_discover_tests(Phase22BenchmarkTest WORKING_DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTIES TIMEOUT 120)

# ----------------------------------------------------------------------------
# Phase 23: benchmark service & dashboard benchmark center
# ----------------------------------------------------------------------------
add_executable(Phase23BenchmarkTest
    tests/benchmark/BenchmarkServiceTest.cpp
    tests/benchmark/BenchmarkApiTest.cpp
    tests/benchmark/BenchmarkStoreTest.cpp
    ${AHS_RUNTIME_SOURCES}
)
target_include_directories(Phase23BenchmarkTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR})
target_compile_definitions(Phase23BenchmarkTest PRIVATE AHS_RTOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}" AHS_CTL_BINARY="$<TARGET_FILE:AHS-CTL>")
target_link_libraries(Phase23BenchmarkTest PRIVATE gtest_main ${AHS_NETWORK_LIBRARIES})
gtest_discover_tests(Phase23BenchmarkTest WORKING_DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTIES TIMEOUT 120)

# ----------------------------------------------------------------------------
# Phase 24: reproducibility, validation & experiment integrity
# ----------------------------------------------------------------------------
add_executable(Phase24Test
    tests/reproducibility/SoftwareIdentityTest.cpp
    tests/reproducibility/ExperimentCanonicalTest.cpp
    tests/reproducibility/ExperimentIdentityTest.cpp
    tests/reproducibility/ExperimentManifestTest.cpp
    tests/validation/ExperimentValidatorTest.cpp
    tests/reproducibility/ExperimentStoreTest.cpp
    tests/reproducibility/ReplayServiceTest.cpp
    tests/reproducibility/ReproducibilityIntegrationTest.cpp
    ${AHS_RUNTIME_SOURCES}
)
target_include_directories(Phase24Test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR})
target_compile_definitions(Phase24Test PRIVATE AHS_RTOS_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries(Phase24Test PRIVATE gtest_main ${AHS_NETWORK_LIBRARIES})
gtest_discover_tests(Phase24Test WORKING_DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTIES TIMEOUT 120)
endif()
