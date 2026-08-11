#include "System.h"
#include <iostream>

namespace ahs {

System::System() : running(false) {}

void System::start() {
    running = true;
    std::cout << "AHS-RTOS system started." << std::endl;
}

std::string System::name() const {
    return "AHS-RTOS";
}

bool System::isRunning() const {
    return running;
}

} // namespace ahs
