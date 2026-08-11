#include <gtest/gtest.h>
#include "src/core/Task.h"

using namespace ahs;

TEST(TaskTest, ConstructionAndInitialState) {
    Task t(1, 10, 5, 100, 50, 20);
    EXPECT_EQ(t.getId(), 1);
    EXPECT_EQ(t.getArrivalTime(), 10);
    EXPECT_EQ(t.getPriority(), 5);
    EXPECT_EQ(t.getDeadline(), 100);
    EXPECT_EQ(t.getPeriod(), 50);
    EXPECT_EQ(t.getWcet(), 20);
    EXPECT_EQ(t.getState(), TaskState::NEW);
    EXPECT_FALSE(t.hasMorePhases());
}

TEST(TaskTest, InvalidConstruction) {
    EXPECT_THROW(Task(-1, 0), std::invalid_argument);
    EXPECT_THROW(Task(1, -5), std::invalid_argument);
}

TEST(TaskTest, AddPhasesAndReadCurrent) {
    Task t(1, 0);
    t.addPhase(PhaseType::CPU, 10);
    t.addPhase(PhaseType::IO, 5);

    EXPECT_TRUE(t.hasMorePhases());
    EXPECT_EQ(t.getCurrentPhase().type, PhaseType::CPU);
    EXPECT_EQ(t.getCurrentPhase().duration, 10);
    EXPECT_EQ(t.getCurrentPhaseRemainingTime(), 10);
    EXPECT_EQ(t.getTotalRemainingTime(), 15);
}

TEST(TaskTest, InvalidPhaseDuration) {
    Task t(1, 0);
    EXPECT_THROW(t.addPhase(PhaseType::CPU, 0), std::invalid_argument);
    EXPECT_THROW(t.addPhase(PhaseType::IO, -5), std::invalid_argument);
}

TEST(TaskTest, PreventPhaseModificationAfterExecution) {
    Task t(1, 0);
    t.addPhase(PhaseType::CPU, 10);
    t.setState(TaskState::READY);
    t.setState(TaskState::RUNNING);
    t.execute(2);
    
    // Execution started, cannot add more phases
    EXPECT_THROW(t.addPhase(PhaseType::IO, 5), std::logic_error);
}

TEST(TaskTest, PreventPhaseModificationAfterStateChange) {
    Task t(1, 0);
    t.setState(TaskState::READY);
    // Task is no longer NEW
    EXPECT_THROW(t.addPhase(PhaseType::CPU, 10), std::logic_error);
}

TEST(TaskTest, ComplexPhaseProgression) {
    // CPU -> IO -> CPU -> IO -> CPU
    Task t(1, 0);
    t.addPhase(PhaseType::CPU, 10);
    t.addPhase(PhaseType::IO, 5);
    t.addPhase(PhaseType::CPU, 8);
    t.addPhase(PhaseType::IO, 2);
    t.addPhase(PhaseType::CPU, 4);

    t.setState(TaskState::READY);
    t.setState(TaskState::RUNNING);

    // 1. CPU
    EXPECT_EQ(t.getCurrentPhase().type, PhaseType::CPU);
    t.execute(10);
    t.advancePhase();
    t.setState(TaskState::WAITING_IO);

    // 2. IO
    EXPECT_EQ(t.getCurrentPhase().type, PhaseType::IO);
    t.execute(5);
    t.advancePhase();
    t.setState(TaskState::READY);
    t.setState(TaskState::RUNNING);

    // 3. CPU
    EXPECT_EQ(t.getCurrentPhase().type, PhaseType::CPU);
    t.execute(8);
    t.advancePhase();
    t.setState(TaskState::WAITING_IO);

    // 4. IO
    EXPECT_EQ(t.getCurrentPhase().type, PhaseType::IO);
    t.execute(2);
    t.advancePhase();
    t.setState(TaskState::READY);
    t.setState(TaskState::RUNNING);

    // 5. CPU
    EXPECT_EQ(t.getCurrentPhase().type, PhaseType::CPU);
    t.execute(4);
    t.advancePhase();
    
    // Should be completed
    EXPECT_FALSE(t.hasMorePhases());
    EXPECT_EQ(t.getState(), TaskState::COMPLETED);
}

TEST(TaskTest, ValidStateTransitions) {
    Task t(1, 0);
    EXPECT_EQ(t.getState(), TaskState::NEW);
    
    t.setState(TaskState::READY);
    EXPECT_EQ(t.getState(), TaskState::READY);
    
    t.setState(TaskState::RUNNING);
    EXPECT_EQ(t.getState(), TaskState::RUNNING);
    
    t.setState(TaskState::WAITING_IO);
    EXPECT_EQ(t.getState(), TaskState::WAITING_IO);

    t.setState(TaskState::READY);
    t.setState(TaskState::RUNNING);
}

TEST(TaskTest, InvalidStateTransitions) {
    Task t(1, 0);
    
    // NEW -> RUNNING is invalid
    EXPECT_THROW(t.setState(TaskState::RUNNING), std::logic_error);
    
    // NEW -> WAITING_IO is invalid
    EXPECT_THROW(t.setState(TaskState::WAITING_IO), std::logic_error);
    
    t.setState(TaskState::READY);
    
    // READY -> WAITING_IO is invalid
    EXPECT_THROW(t.setState(TaskState::WAITING_IO), std::logic_error);
}

TEST(TaskTest, DirectCompletedTransitionsRejected) {
    // NEW -> COMPLETED
    Task t1(1,0);
    EXPECT_THROW(t1.setState(TaskState::COMPLETED), std::logic_error);

    // READY -> COMPLETED
    Task t2(2,0);
    t2.setState(TaskState::READY);
    EXPECT_THROW(t2.setState(TaskState::COMPLETED), std::logic_error);

    // RUNNING -> COMPLETED
    Task t3(3,0);
    t3.setState(TaskState::READY);
    t3.setState(TaskState::RUNNING);
    EXPECT_THROW(t3.setState(TaskState::COMPLETED), std::logic_error);

    // WAITING_IO -> COMPLETED
    Task t4(4,0);
    t4.setState(TaskState::READY);
    t4.setState(TaskState::RUNNING);
    t4.setState(TaskState::WAITING_IO);
    EXPECT_THROW(t4.setState(TaskState::COMPLETED), std::logic_error);
}

TEST(TaskTest, CompletedTaskProtection) {
    Task t(1, 0);
    t.addPhase(PhaseType::CPU, 5);
    t.setState(TaskState::READY);
    t.setState(TaskState::RUNNING);
    t.execute(5);
    t.advancePhase();
    
    EXPECT_EQ(t.getState(), TaskState::COMPLETED);
    
    // Cannot change state
    EXPECT_THROW(t.setState(TaskState::READY), std::logic_error);
    
    // Cannot change priority
    EXPECT_THROW(t.setPriority(10), std::logic_error);
    
    // Cannot execute
    EXPECT_THROW(t.execute(1), std::logic_error);
    
    // Cannot advance phase
    EXPECT_THROW(t.advancePhase(), std::logic_error);
}

TEST(TaskTest, ExecutionErrors) {
    Task t(1, 0);
    t.setState(TaskState::READY);
    t.setState(TaskState::RUNNING);
    EXPECT_THROW(t.execute(5), std::logic_error); // No phases
    
    Task t2(2, 0);
    t2.addPhase(PhaseType::CPU, 5);
    t2.setState(TaskState::READY);
    t2.setState(TaskState::RUNNING);
    EXPECT_THROW(t2.execute(-2), std::invalid_argument); // Negative time
    
    t2.execute(2);
    EXPECT_THROW(t2.advancePhase(), std::logic_error); // Phase not finished
}

TEST(TaskTest, PriorityUpdate) {
    Task t(1, 0);
    t.setPriority(10);
    EXPECT_EQ(t.getPriority(), 10);
    EXPECT_THROW(t.setPriority(-1), std::invalid_argument);
}
