#pragma once

#include <refract/instruction.hpp>

namespace refract::detail {

// The backend only borrows the bounded input for the duration of this call.
using DecodeStep = StepResult (*)(ByteView, X86Mode, std::uint64_t);
StepResult decode_one_with(ByteView bytes, X86Mode mode, std::uint64_t address, DecodeStep decode);

} // namespace refract::detail
