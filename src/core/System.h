#pragma once

#include <string>

namespace ahs {

class System {
public:
    System();
    void start();
    std::string name() const;
    bool isRunning() const;

private:
    bool running;
};

} // namespace ahs
