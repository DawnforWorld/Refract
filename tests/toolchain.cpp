#include <refract/decoder.hpp>
#include <spdlog/spdlog.h>

#include <QApplication>
#include <QPlainTextEdit>

#include <array>
#include <cstdlib>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QPlainTextEdit output;
    // 0x48 is DEC EAX in 32-bit mode and a REX.W prefix in 64-bit mode.
    constexpr std::array<std::uint8_t, 3> bytes{0x48, 0x89, 0xd8};
    for (auto mode : {refract::X86Mode::x86, refract::X86Mode::x64}) {
        const auto decoded = refract::decode_x86(bytes, mode);
        if (decoded.bytes_consumed != bytes.size()) {
            spdlog::error("Unexpected decode length: {}", decoded.bytes_consumed);
            return EXIT_FAILURE;
        }
        for (const auto& instruction : decoded.instructions) {
            const auto text = instruction.mnemonic + " " + instruction.operands;
            output.appendPlainText(QString::fromStdString(text));
            spdlog::info("{}-bit  {}", mode == refract::X86Mode::x64 ? 64 : 32, text);
        }
    }
    return output.toPlainText() == QStringLiteral("dec eax\nmov eax, ebx\nmov rax, rbx")
        ? EXIT_SUCCESS : EXIT_FAILURE;
}
