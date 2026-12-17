#pragma once

namespace ahs {

class SimulationClock {
public:
    SimulationClock() = default;

    [[nodiscard]] int now() const noexcept;
    void advance(int delta);
    void advanceTo(int time);

private:
    int time_ = 0;
};

} // namespace ahs