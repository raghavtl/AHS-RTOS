add_test([=[WorkloadParserTest.FileNotFound]=]  C:/MAJOR/build/WorkloadTest.exe [==[--gtest_filter=WorkloadParserTest.FileNotFound]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[WorkloadParserTest.FileNotFound]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\workload\WorkloadParserTest.cpp:16]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[WorkloadParserTest.EmptyWorkload]=]  C:/MAJOR/build/WorkloadTest.exe [==[--gtest_filter=WorkloadParserTest.EmptyWorkload]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[WorkloadParserTest.EmptyWorkload]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\workload\WorkloadParserTest.cpp:23]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[WorkloadParserTest.ValidWorkload]=]  C:/MAJOR/build/WorkloadTest.exe [==[--gtest_filter=WorkloadParserTest.ValidWorkload]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[WorkloadParserTest.ValidWorkload]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\workload\WorkloadParserTest.cpp:31]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[WorkloadParserTest.DuplicateTaskId]=]  C:/MAJOR/build/WorkloadTest.exe [==[--gtest_filter=WorkloadParserTest.DuplicateTaskId]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[WorkloadParserTest.DuplicateTaskId]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\workload\WorkloadParserTest.cpp:66]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[WorkloadParserTest.InvalidPhaseType]=]  C:/MAJOR/build/WorkloadTest.exe [==[--gtest_filter=WorkloadParserTest.InvalidPhaseType]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[WorkloadParserTest.InvalidPhaseType]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\workload\WorkloadParserTest.cpp:90]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[WorkloadParserTest.InvalidPhaseDuration]=]  C:/MAJOR/build/WorkloadTest.exe [==[--gtest_filter=WorkloadParserTest.InvalidPhaseDuration]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[WorkloadParserTest.InvalidPhaseDuration]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\workload\WorkloadParserTest.cpp:106]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[WorkloadParserTest.MissingField]=]  C:/MAJOR/build/WorkloadTest.exe [==[--gtest_filter=WorkloadParserTest.MissingField]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[WorkloadParserTest.MissingField]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\workload\WorkloadParserTest.cpp:121]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[WorkloadParserTest.MalformedInput]=]  C:/MAJOR/build/WorkloadTest.exe [==[--gtest_filter=WorkloadParserTest.MalformedInput]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[WorkloadParserTest.MalformedInput]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\workload\WorkloadParserTest.cpp:135]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
set(WorkloadTest_TESTS [==[WorkloadParserTest.FileNotFound]==] [==[WorkloadParserTest.EmptyWorkload]==] [==[WorkloadParserTest.ValidWorkload]==] [==[WorkloadParserTest.DuplicateTaskId]==] [==[WorkloadParserTest.InvalidPhaseType]==] [==[WorkloadParserTest.InvalidPhaseDuration]==] [==[WorkloadParserTest.MissingField]==] [==[WorkloadParserTest.MalformedInput]==])
