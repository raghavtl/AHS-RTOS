#include <gtest/gtest.h>

#include <stdexcept>

#include "src/execution/Core.h"

using namespace ahs;

TEST(CoreTest, ConstructionAndId) {
    const Core core(3);
    EXPECT_EQ(core.id(), 3);
    EXPECT_FALSE(core.isBusy());
    EXPECT_FALSE(core.runningTask().has_value());
    EXPECT_FALSE(core.cpuCompletionTime().has_value());
    EXPECT_FALSE(core.preemptionTime().has_value());
    EXPECT_FALSE(core.nextEventTime().has_value());
    EXPECT_EQ(core.busyTime(), 0);
    EXPECT_EQ(core.idleTime(), 0);
}

TEST(CoreTest, RejectsNegativeId) {
    EXPECT_THROW(Core(-1), std::invalid_argument);
}

TEST(CoreTest, AssignMarksCoreBusy) {
    Core core(0);
    core.assign(7, 10, std::nullopt);

    EXPECT_TRUE(core.isBusy());
    ASSERT_TRUE(core.runningTask().has_value());
    EXPECT_EQ(*core.runningTask(), 7);
    ASSERT_TRUE(core.cpuCompletionTime().has_value());
    EXPECT_EQ(*core.cpuCompletionTime(), 10);
    EXPECT_FALSE(core.preemptionTime().has_value());
}

TEST(CoreTest, AssignWithPreemption) {
    Core core(1);
    core.assign(2, 10, std::optional<int>(5));

    ASSERT_TRUE(core.preemptionTime().has_value());
    EXPECT_EQ(*core.preemptionTime(), 5);
    EXPECT_EQ(core.nextEventTime(), 5);
}

TEST(CoreTest, NextEventTimeIsMinOfCompletionAndPreemption) {
    Core core(0);
    core.assign(1, 10, std::optional<int>(4));
    EXPECT_EQ(core.nextEventTime(), 4);

    Core other(1);
    other.assign(1, 10, std::nullopt);
    EXPECT_EQ(other.nextEventTime(), 10);
}

TEST(CoreTest, ReleaseClearsAssignment) {
    Core core(0);
    core.assign(1, 5, std::nullopt);
    core.release();

    EXPECT_FALSE(core.isBusy());
    EXPECT_FALSE(core.runningTask().has_value());
    EXPECT_FALSE(core.nextEventTime().has_value());

    // Releasing an idle core is a safe no-op.
    core.release();
    EXPECT_FALSE(core.isBusy());
}

TEST(CoreTest, AssignWhileBusyThrows) {
    Core core(0);
    core.assign(1, 5, std::nullopt);
    EXPECT_THROW(core.assign(2, 6, std::nullopt), std::logic_error);
}

TEST(CoreTest, AssignRejectsInvalidArguments) {
    Core core(0);
    EXPECT_THROW(core.assign(-1, 5, std::nullopt), std::invalid_argument);
    EXPECT_THROW(core.assign(1, -5, std::nullopt), std::invalid_argument);
    EXPECT_THROW(core.assign(1, 5, std::optional<int>(-1)),
                 std::invalid_argument);
}

TEST(CoreTest, BusyAndIdleAccountingAccumulate) {
    Core core(2);
    core.recordBusy(3);
    core.recordBusy(2);
    core.recordIdle(4);
    core.recordIdle(1);

    EXPECT_EQ(core.busyTime(), 5);
    EXPECT_EQ(core.idleTime(), 5);
}

TEST(CoreTest, RejectsNegativeAccounting) {
    Core core(0);
    EXPECT_THROW(core.recordBusy(-1), std::invalid_argument);
    EXPECT_THROW(core.recordIdle(-1), std::invalid_argument);
}

TEST(CoreTest, ReassignAfterReleaseWorks) {
    Core core(0);
    core.assign(1, 5, std::nullopt);
    core.release();
    core.assign(2, 9, std::nullopt);
    ASSERT_TRUE(core.runningTask().has_value());
    EXPECT_EQ(*core.runningTask(), 2);
    EXPECT_EQ(*core.cpuCompletionTime(), 9);
}