#pragma once

#include <refract/model.hpp>

namespace refract {
Ssa buildSsa(const Function& function, const Analysis& cfg);
} // namespace refract
