#include <refract/decoder.hpp>

#include "capstone_decoder.hpp"

namespace refract {

DecodeResult decode_x86(ByteView bytes, X86Mode mode, std::uint64_t address)
{
    if (bytes.size == 0) {
        return {};
    }
    if (!bytes.data) {
        throw std::invalid_argument("Non-empty decoder input requires a valid byte buffer");
    }
    detail::CapstoneDecoder decoder(mode, false);
    const auto initial_size = bytes.size;
    DecodeResult result;
    while (bytes.size != 0) {
        const auto* instruction = decoder.next(bytes, address);
        if (!instruction) {
            break;
        }
        result.instructions.push_back({instruction->address, instruction->size,
                                       instruction->mnemonic, instruction->op_str});
    }
    result.bytes_consumed = initial_size - bytes.size;
    return result;
}

} // namespace refract
