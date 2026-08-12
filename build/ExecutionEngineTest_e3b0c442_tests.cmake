add_test([=[ExecutionEngineTest.EmptyWorkload]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.EmptyWorkload]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.EmptyWorkload]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:36]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.SingleCpuOnlyTask]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.SingleCpuOnlyTask]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.SingleCpuOnlyTask]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:49]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.TaskDoesNotExecuteBeforeArrival]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.TaskDoesNotExecuteBeforeArrival]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.TaskDoesNotExecuteBeforeArrival]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:73]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.CpuIoTransition]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.CpuIoTransition]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.CpuIoTransition]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:91]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.MultipleCpuIoPhases]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.MultipleCpuIoPhases]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.MultipleCpuIoPhases]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:116]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.ConsecutiveCpuPhasesDoNotReleaseCpu]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.ConsecutiveCpuPhasesDoNotReleaseCpu]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.ConsecutiveCpuPhasesDoNotReleaseCpu]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:129]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.SameArrivalTime]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.SameArrivalTime]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.SameArrivalTime]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:151]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.DifferentArrivalTimes]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.DifferentArrivalTimes]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.DifferentArrivalTimes]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:166]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.IoDoesNotConsumeCpuTime]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.IoDoesNotConsumeCpuTime]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.IoDoesNotConsumeCpuTime]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:194]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.CpuIdlePeriod]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.CpuIdlePeriod]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.CpuIdlePeriod]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:204]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.LeadingIoPhaseDoesNotUseCpu]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.LeadingIoPhaseDoesNotUseCpu]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.LeadingIoPhaseDoesNotUseCpu]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:218]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.SimultaneousCpuCompletionAndIoCompletion]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.SimultaneousCpuCompletionAndIoCompletion]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.SimultaneousCpuCompletionAndIoCompletion]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:241]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.MultipleTasksFillIoGap]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.MultipleTasksFillIoGap]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.MultipleTasksFillIoGap]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:269]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.SimultaneousEventsAtSameTime]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.SimultaneousEventsAtSameTime]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.SimultaneousEventsAtSameTime]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:284]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.DeterministicRepeatedExecution]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.DeterministicRepeatedExecution]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.DeterministicRepeatedExecution]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:299]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.TraceStateForTaskEvents]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.TraceStateForTaskEvents]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.TraceStateForTaskEvents]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:330]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.InvalidWorkloadTaskWithoutPhases]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.InvalidWorkloadTaskWithoutPhases]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.InvalidWorkloadTaskWithoutPhases]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:347]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.InvalidWorkloadDuplicateTaskIds]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.InvalidWorkloadDuplicateTaskIds]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.InvalidWorkloadDuplicateTaskIds]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:353]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.SimulationClockPreventsBackwardsMovement]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.SimulationClockPreventsBackwardsMovement]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.SimulationClockPreventsBackwardsMovement]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:365]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[ExecutionEngineTest.IoCompletionMovesTaskToReady]=]  C:/MAJOR/build/ExecutionEngineTest.exe [==[--gtest_filter=ExecutionEngineTest.IoCompletionMovesTaskToReady]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[ExecutionEngineTest.IoCompletionMovesTaskToReady]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\execution\ExecutionEngineTest.cpp:380]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
set(ExecutionEngineTest_TESTS [==[ExecutionEngineTest.EmptyWorkload]==] [==[ExecutionEngineTest.SingleCpuOnlyTask]==] [==[ExecutionEngineTest.TaskDoesNotExecuteBeforeArrival]==] [==[ExecutionEngineTest.CpuIoTransition]==] [==[ExecutionEngineTest.MultipleCpuIoPhases]==] [==[ExecutionEngineTest.ConsecutiveCpuPhasesDoNotReleaseCpu]==] [==[ExecutionEngineTest.SameArrivalTime]==] [==[ExecutionEngineTest.DifferentArrivalTimes]==] [==[ExecutionEngineTest.IoDoesNotConsumeCpuTime]==] [==[ExecutionEngineTest.CpuIdlePeriod]==] [==[ExecutionEngineTest.LeadingIoPhaseDoesNotUseCpu]==] [==[ExecutionEngineTest.SimultaneousCpuCompletionAndIoCompletion]==] [==[ExecutionEngineTest.MultipleTasksFillIoGap]==] [==[ExecutionEngineTest.SimultaneousEventsAtSameTime]==] [==[ExecutionEngineTest.DeterministicRepeatedExecution]==] [==[ExecutionEngineTest.TraceStateForTaskEvents]==] [==[ExecutionEngineTest.InvalidWorkloadTaskWithoutPhases]==] [==[ExecutionEngineTest.InvalidWorkloadDuplicateTaskIds]==] [==[ExecutionEngineTest.SimulationClockPreventsBackwardsMovement]==] [==[ExecutionEngineTest.IoCompletionMovesTaskToReady]==])
