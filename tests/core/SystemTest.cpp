#include <gtest/gtest.h>
#include "src/core/System.h"

TEST(SystemTest, CreationAndState) {
    ahs::System sys;
    EXPECT_FALSE(sys.isRunning());
    EXPECT_EQ(sys.name(), "AHS-RTOS");
}

TEST(SystemTest, StartChangesState) {
    ahs::System sys;
    sys.start();
    EXPECT_TRUE(sys.isRunning());
}
