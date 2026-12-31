#pragma once

#include <refract/decoder.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace refract {

inline constexpr std::size_t max_x86_instruction_size = 15;

struct RegisterOperand {
    std::string name;
};

struct ImmediateOperand {
    // For a direct near branch this is the resolved destination, not the encoded displacement.
    std::int64_t value;
};

struct MemoryOperand {
    std::optional<std::string> segment;
    std::optional<std::string> base;
    std::optional<std::string> index;
    int scale{1};
    std::int64_t displacement{};
};

struct Operand {
    // Logical operand width, not the number of bits occupied in the encoding.
    std::optional<std::uint16_t> width_bits;
    std::variant<RegisterOperand, ImmediateOperand, MemoryOperand> value;
};

enum class FlowKind { Sequential, ConditionalBranch, UnconditionalBranch, Call, Return, Unknown };

struct DecodedInstruction {
    std::uint64_t address{};
    std::vector<std::uint8_t> bytes;
    std::string mnemonic;
    std::string operand_text;
    std::vector<Operand> operands;
    FlowKind flow{FlowKind::Unknown};
    std::optional<std::uint64_t> direct_target; // Empty for register, memory and far targets.

    [[nodiscard]] std::size_t size() const noexcept { return bytes.size(); }

    // A call may return. The caller still checks address overflow and mapping boundaries.
    [[nodiscard]] bool can_fall_through() const noexcept
    {
        return flow == FlowKind::Sequential || flow == FlowKind::ConditionalBranch ||
               flow == FlowKind::Call;
    }
};

enum class DecodeErrorCode { Undecodable, InvalidInput, BackendFailure };

struct DecodeError {
    DecodeErrorCode code;
    std::uint64_t address;
    std::string reason;
};

class [[nodiscard]] StepResult {
public:
    StepResult(DecodedInstruction instruction) : data_(std::move(instruction)) {}
    StepResult(DecodeError error) : data_(std::move(error)) {}

    [[nodiscard]] bool ok() const noexcept { return std::holds_alternative<DecodedInstruction>(data_); }
    [[nodiscard]] const DecodedInstruction& value() const & { return std::get<DecodedInstruction>(data_); }
    [[nodiscard]] DecodedInstruction value() && { return std::get<DecodedInstruction>(std::move(data_)); }
    [[nodiscard]] const DecodeError& error() const & { return std::get<DecodeError>(data_); }
    [[nodiscard]] DecodeError error() && { return std::get<DecodeError>(std::move(data_)); }

private:
    std::variant<DecodedInstruction, DecodeError> data_;
};

// Decode exactly the first instruction. The result retains no references to the input or backend.
StepResult decode_one(ByteView bytes, X86Mode mode, std::uint64_t address);

} // namespace refract
