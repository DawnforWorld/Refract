#pragma once

#include <refract/model.hpp>

#include <bit>
#include <stdexcept>

namespace refract::detail {
struct Flags {
    bool carry, zero, sign, overflow, parity;

    bool evaluate(Condition condition) const
    {
        switch (condition) {
        case Condition::jo: return overflow;
        case Condition::jno: return !overflow;
        case Condition::jb: return carry;
        case Condition::jae: return !carry;
        case Condition::je: return zero;
        case Condition::jne: return !zero;
        case Condition::jbe: return carry || zero;
        case Condition::ja: return !carry && !zero;
        case Condition::js: return sign;
        case Condition::jns: return !sign;
        case Condition::jp: return parity;
        case Condition::jnp: return !parity;
        case Condition::jl: return sign != overflow;
        case Condition::jge: return sign == overflow;
        case Condition::jle: return zero || sign != overflow;
        case Condition::jg: return !zero && sign == overflow;
        default: throw std::logic_error("Unknown condition");
        }
    }
};

inline std::optional<Flags> arithmeticFlags(Operation op, unsigned bits, Address a, Address b)
{
    const bool sub = op == Operation::sub || op == Operation::compare;
    const bool add = op == Operation::add;
    const auto result = evaluateScalar(sub ? Operation::sub : op == Operation::test ? Operation::bitAnd : op,
                                       bits, a, b);
    if (!result || (!sub && !add && op != Operation::bitAnd && op != Operation::bitOr
                    && op != Operation::bitXor && op != Operation::test))
        return {};
    const auto sign = Address{1} << (bits - 1);
    const bool overflow = (sub || add) && ((sub ? a ^ b : ~(a ^ b)) & (a ^ *result) & sign) != 0;
    return Flags{sub ? a < b : add && *result < a, *result == 0, (*result & sign) != 0,
                 overflow, std::popcount(*result & 255) % 2 == 0};
}
} // namespace refract::detail
