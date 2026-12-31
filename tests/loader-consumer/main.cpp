#include <refract/loader.hpp>

#include <cstdint>
#include <iostream>
#include <utility>
#include <vector>

int main()
{
    using namespace refract;
    std::vector<std::uint8_t> bytes(0x300);
    bytes[0x120] = 0x85;
    auto opts = loader::Options::raw_x64();
    opts.file_offset = image::FileOffset{0x100};
    opts.length = 0x200;
    opts.base = image::Address{0x400000};
    opts.start = image::Address{0x400020};
    const auto result = loader::load_bytes(bytes, opts);
    if (!result.ok()) {
        return 1;
    }
    const auto view = result.value().view;
    const auto hit = view.locate(*opts.start);
    if (hit.file_offset != image::FileOffset{0x120} || hit.contiguous != 0x1E0) {
        return 2;
    }
    const auto reverse = view.addresses(*hit.file_offset);
    if (!reverse.ok() || reverse.value().size() != 1 || reverse.value()[0].address != *opts.start) {
        return 3;
    }
    std::cout << "T03: 0x" << std::hex << opts.start->value() << " -> 0x" << hit.file_offset->value()
              << " -> 0x" << reverse.value()[0].address.value() << '\n';

    opts.start = image::Address{0x400200};
    const auto rejected = loader::load_bytes(std::move(bytes), opts);
    if (rejected.ok() || rejected.error().code != loader::ErrorCode::InvalidStart ||
        rejected.error().address != opts.start) {
        return 4;
    }
    const auto previous = view.read(image::Address{0x400020}, 1);
    if (!previous.ok() || previous.value().data()[0] != 0x85) {
        return 5;
    }
    std::cout << "T04: 0x" << opts.start->value() << " -> InvalidStart, previous view retained\n";
}
