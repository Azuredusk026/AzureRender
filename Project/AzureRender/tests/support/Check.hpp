#pragma once

#include <stdexcept>
#include <string>

// Contract checks run in every build, including Release. Evaluate once and
// unwind local resources before the test runner reports the failing line.
#define AZURE_TEST_CHECK(condition)                                                           \
    do {                                                                                      \
        if (!(condition))                                                                     \
            throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + \
                                     ": " #condition);                                        \
    } while (false)
