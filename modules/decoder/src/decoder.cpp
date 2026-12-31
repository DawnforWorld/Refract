#include <refract/decoder.hpp>

#include <capstone/capstone.h>

#include <memory>
#include <stdexcept>

namespace refract {
namespace {

struct Handle {
    csh value{};
    explicit Handle(X86Mode mode)
    {
        const auto bits = mode == X86Mode::x64 ? CS_MODE_64 : CS_MODE_32;
        if (auto error = cs_open(CS_ARCH_X86, bits, &value); error != CS_ERR_OK) {
            throw std::runtime_error(cs_strerror(error));
        }
    }
    ~Handle() { cs_close(&value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};

} // namespace

DecodeResult decode_x86(ByteView bytes, X86Mode mode, std::uint64_t address)
{
    if (bytes.size == 0) {
        return {};
    }
    if (!bytes.data) {
        throw std::invalid_argument("Non-empty decoder input requires a valid byte buffer");
    }
    Handle handle(mode);
    const auto release = [](cs_insn* instruction) { cs_free(instruction, 1); };
    std::unique_ptr<cs_insn, decltype(release)> insn(cs_malloc(handle.value), release);
    if (!insn) {
        throw std::runtime_error("Cannot allocate decoder instruction");
    }
    const auto* cursor = bytes.data;
    auto remaining = bytes.size;
    DecodeResult result;
    while (remaining && cs_disasm_iter(handle.value, &cursor, &remaining, &address, insn.get())) {
        result.instructions.push_back({insn->address, insn->size, insn->mnemonic, insn->op_str});
    }
    if (const auto error = cs_errno(handle.value); error != CS_ERR_OK) {
        throw std::runtime_error(cs_strerror(error));
    }
    result.bytes_consumed = bytes.size - remaining;
    return result;
}

} // namespace refract
