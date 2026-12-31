#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace refract {
// Exhaustive checks over a single unsigned byte, not a general equivalence proof.
struct Experiment {
    std::string sample;
    std::string expression;
    std::string simplified;
    std::size_t explained{};
    std::size_t total{};
    std::string unknown;
    unsigned compared{};
    unsigned differences{};
    std::string firstDifference;
};

std::vector<Experiment> teachingExperiments();
} // namespace refract
