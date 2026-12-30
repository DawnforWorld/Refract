#include <capstone/capstone.h>
#include <spdlog/spdlog.h>

#include <QApplication>
#include <QPlainTextEdit>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <span>

namespace {
bool checkMode(cs_mode mode, std::span<const unsigned int> expected, QPlainTextEdit& output)
{
    // 0x48 is DEC EAX in 32-bit mode and a REX.W prefix in 64-bit mode.
    constexpr std::array<std::uint8_t, 3> bytes{0x48, 0x89, 0xd8};
    csh handle{};
    if (const auto error = cs_open(CS_ARCH_X86, mode, &handle); error != CS_ERR_OK) {
        spdlog::error("cs_open failed: {}", cs_strerror(error));
        return false;
    }

    cs_insn* instructions = nullptr;
    const auto count = cs_disasm(handle, bytes.data(), bytes.size(), 0, 0, &instructions);
    bool matches = count == expected.size();
    const int bits = mode == CS_MODE_64 ? 64 : 32;
    for (std::size_t i = 0; i < count; ++i) {
        const auto& instruction = instructions[i];
        matches = matches && instruction.id == expected[i];
        const auto line = QStringLiteral("%1-bit  %2 %3")
                              .arg(bits)
                              .arg(QString::fromLatin1(instruction.mnemonic),
                                   QString::fromLatin1(instruction.op_str));
        output.appendPlainText(line);
        spdlog::info("{}", line.toStdString());
    }
    if (!matches) {
        spdlog::error("Unexpected {}-bit decode ({} instructions)", bits, count);
    }
    cs_free(instructions, count);
    cs_close(&handle);
    return matches;
}
} // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QPlainTextEdit output;
    constexpr std::array<unsigned int, 2> x86{X86_INS_DEC, X86_INS_MOV};
    constexpr std::array<unsigned int, 1> x64{X86_INS_MOV};
    const bool ok32 = checkMode(CS_MODE_32, x86, output);
    const bool ok64 = checkMode(CS_MODE_64, x64, output);
    return ok32 && ok64 && output.blockCount() == 3 ? EXIT_SUCCESS : EXIT_FAILURE;
}
