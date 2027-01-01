#pragma once

#include <refract/module.hpp>

namespace refract {
Function decodeFunction(std::span<const std::uint8_t> file, const Image& image, Address entry,
                        std::optional<Address> end, std::vector<Reference>* references);
} // namespace refract
