add_test([=[SystemTest.CreationAndState]=]  C:/MAJOR/build/SystemTest.exe [==[--gtest_filter=SystemTest.CreationAndState]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[SystemTest.CreationAndState]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\core\SystemTest.cpp:4]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
add_test([=[SystemTest.StartChangesState]=]  C:/MAJOR/build/SystemTest.exe [==[--gtest_filter=SystemTest.StartChangesState]==] --gtest_also_run_disabled_tests)
set_tests_properties([=[SystemTest.StartChangesState]=]
  PROPERTIES
    
    DEF_SOURCE_LINE [==[C:\MAJOR\tests\core\SystemTest.cpp:10]==]
    WORKING_DIRECTORY [==[C:/MAJOR/build]==]
    SKIP_REGULAR_EXPRESSION [==[\[  SKIPPED \]]==]
    
)
set(SystemTest_TESTS [==[SystemTest.CreationAndState]==] [==[SystemTest.StartChangesState]==])
