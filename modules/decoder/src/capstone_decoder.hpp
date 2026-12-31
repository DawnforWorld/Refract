#pragma once

#include <refract/decoder.hpp>
#include <capstone/capstone.h>

#include <memory>
#include <stdexcept>

namespace refract::detail {

class CapstoneDecoder {
public:
    explicit CapstoneDecoder(X86Mode mode, bool detailed)
    {
        const auto bits = mode == X86Mode::x64 ? CS_MODE_64 : CS_MODE_32;
        if (const auto error = cs_open(CS_ARCH_X86, bits, &handle_.value); error != CS_ERR_OK) {
            throw std::runtime_error(cs_strerror(error));
        }
        if (detailed) {
            const auto error = cs_option(handle_.value, CS_OPT_DETAIL, CS_OPT_ON);
            if (error != CS_ERR_OK) {
                throw std::runtime_error(cs_strerror(error));
            }
        }
        instruction_.reset(cs_malloc(handle_.value));
        if (!instruction_) {
            throw std::runtime_error("Cannot allocate decoder instruction");
        }
    }

    // Returns a borrowed record valid only until the next call on this decoder.
    const cs_insn* next(ByteView& bytes, std::uint64_t& address)
    {
        if (cs_disasm_iter(handle_.value, &bytes.data, &bytes.size, &address, instruction_.get())) {
            return instruction_.get();
        }
        if (const auto error = cs_errno(handle_.value); error != CS_ERR_OK) {
            throw std::runtime_error(cs_strerror(error));
        }
        return nullptr;
    }

    [[nodiscard]] csh handle() const noexcept { return handle_.value; }

private:
    struct Handle {
        csh value{};
        Handle() = default;
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;
        ~Handle()
        {
            if (value) {
                cs_close(&value);
            }
        }
    };
    struct Release {
        void operator()(cs_insn* record) const { cs_free(record, 1); }
    };
    Handle handle_;
    std::unique_ptr<cs_insn, Release> instruction_;
};

} // namespace refract::detail
