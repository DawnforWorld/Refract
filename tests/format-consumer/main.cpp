#include <refract/loader.hpp>

#include "../support/formats.hpp"

#include <iostream>

namespace {
using namespace refract;

// An optional path lets a caller inspect a file with the same public API.
bool show(loader::Result<loader::LoadedImage> result)
{
    if (!result.ok()) {
        const auto& error = result.error();
        std::cerr << error.field << ": " << error.reason;
        if (error.file_offset) {
            std::cerr << " at file offset 0x" << std::hex << error.file_offset->value();
        }
        std::cerr << '\n';
        return false;
    }
    const auto& file = result.value();
    std::cout << (file.format == loader::Format::Pe ? "PE" : "ELF")
              << (file.view.mode() == image::Mode::x64 ? " x64" : " x86") << std::hex;
    if (file.image_base) {
        std::cout << " base=0x" << file.image_base->value();
    }
    std::cout << " raw_entry=0x" << *file.raw_entry;
    if (file.start) {
        const auto offset = file.locate(*file.start).file_offset;
        std::cout << " start=0x" << file.start->value() << " offset=0x" << offset->value();
    } else {
        std::cout << " start=none";
    }
    std::cout << '\n';
    for (std::size_t i = 0; i < file.records.size(); ++i) {
        const auto& region = file.view.regions()[i];
        std::cout << "  ";
        for (const auto ch : file.records[i].name) {
            std::cout << (ch >= ' ' && ch <= 0x7e ? ch : '?');
        }
        std::cout << " address=0x" << region.address.value()
                  << " offset=0x" << region.file_offset.value()
                  << " backed=0x" << region.file_length << " memory=0x" << region.memory_length
                  << '\n';
    }
    return true;
}

bool check(bool pe)
{
    const auto result = loader::load_bytes(pe ? fixtures::pe(false) : fixtures::elf(false));
    if (!show(result)) {
        return false;
    }
    const auto& file = result.value();
    const image::FileOffset expected{pe ? 0x220u : 0x1020u};
    return file.start == image::Address{0x401020} &&
           file.locate(*file.start).file_offset == expected &&
           file.addresses(expected).value().at(0).address == *file.start;
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc == 1) {
        return check(true) && check(false) ? 0 : 1;
    }
    if (argc == 2) {
        return show(refract::loader::load_file(argv[1])) ? 0 : 1;
    }
    std::cerr << "Usage: inspect_image [path]\n";
    return 2;
}
