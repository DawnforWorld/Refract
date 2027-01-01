#pragma once

#include <refract/model.hpp>

namespace refract {
struct SimAccess {
    std::string name; // Empty for memory
    std::optional<Address> address;
    unsigned bits{};
    Address value{};
};
struct SimStep {
    Address instruction;
    std::vector<SimAccess> reads, writes;
    std::optional<Address> next;
    std::string flags;
    Address function{};
    unsigned depth{};
};
struct Simulation {
    std::vector<SimStep> steps;
    std::map<std::string, Address> registers;
    std::map<Address, std::uint8_t> memory;
    std::string stop;
    Address pc{};
    Address function{};
    std::map<std::pair<Address, Address>, std::string> listing;
};

// The model is closed over one IR snapshot and explicitly provided input bytes.
Simulation simulate(const Function& function, std::map<std::string, Address> registers = {},
                    std::map<Address, std::uint8_t> memory = {}, unsigned limit = 1024);
} // namespace refract
