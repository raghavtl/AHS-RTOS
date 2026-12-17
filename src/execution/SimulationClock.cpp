#include "SimulationClock.h"
#include <stdexcept>

namespace ahs {

int SimulationClock::now() const noexcept {
    return time_;
}

void SimulationClock::advance(int delta) {
    if (delta < 0) {
        throw std::invalid_argument("simulation time cannot move backwards");
    }
    time_ += delta;
}

void SimulationClock::advanceTo(int time) {
    if (time < time_) {
        throw std::invalid_argument("simulation time cannot move backwards");
    }
    time_ = time;
}

} // namespace ahs