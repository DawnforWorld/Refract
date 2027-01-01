#include "test.hpp"
#include <refract/workspace.hpp>

#include <fstream>

using namespace refract;

namespace {
Bytes read(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    CHECK(file.good());
    return Bytes{std::istreambuf_iterator<char>{file}, {}};
}

Address named(const Module& module, const std::string& name)
{
    for (const auto& [address, symbol] : module.functions())
        if (symbol.name == name)
            return address;
    throw std::runtime_error("Missing function " + name);
}

void signatures()
{
    Module catalog(read("sample_catalog.dll"));
    const auto source = named(catalog, "weighted_total");
    LibrarySymbol symbol{"weighted_total", "unsigned weighted_total(unsigned, unsigned)", "SampleMath", "1"};
    catalog.addSignature(source, symbol, "msvc-x64");
    CHECK(catalog.signatureCount() == 1 && !catalog.usesSignature(source));
    CHECK(catalog.signatureLength(source) >= 12);
    const auto exported = catalog.exportSignatures();
    auto bytes = read("module_fixture.dll");
    auto project = Workspace::open(bytes, "module_fixture.dll");
    auto& module = *project.module();
    module.importSignatures(exported);
    module.importSignatures(exported);
    CHECK(module.signatureCount() == 1 && module.exportSignatures() == exported);
    CHECK(!module.scan(10000).pending);
    const auto from = named(module, "shipping_cost");
    Address to = 0;
    for (const auto& ref : module.outgoing(from))
        if (ref.kind == ReferenceKind::call)
            to = ref.to;
    CHECK(to && module.functions().at(to).name.starts_with("sub_"));
    CHECK(module.usesSignature(to) && module.name(to) == symbol.name);
    CHECK(module.candidates(to).front() == symbol);
    project.navigate(to);
    auto restored = Workspace::load(project.save());
    CHECK(restored.module()->usesSignature(to));
    CHECK(restored.module()->signatureBuild() == "msvc-x64");
    CHECK(restored.module()->candidates(to).front() == symbol);

    const auto offset = module.image().offset(to).value();
    bytes[offset] = 0xc3;
    Module modified(std::move(bytes));
    modified.open(to);
    modified.importSignatures(exported);
    CHECK(modified.candidates(to).empty());
    modified.addSignature(to, {"short_fn", "", "Tiny", "1"}, "msvc-x64");
    CHECK(modified.candidates(to).size() == 1 && !modified.usesSignature(to));

    module.rename(to, "人工名");
    CHECK(!module.usesSignature(to) && module.name(to) == "人工名");
    module.rename(to, "");
    CHECK(module.usesSignature(to));
    LibrarySymbol other{"same_code", "", "Other", "2"};
    catalog.addSignature(source, other, "msvc-x64");
    CHECK(catalog.name(source) == "weighted_total");
    auto broken = catalog.exportSignatures();
    broken[broken.rfind("\"code\":\"") + 8] = '!';
    rejects([&] { module.importSignatures(broken); });
    CHECK(module.exportSignatures() == exported);
    rejects([&] { module.importSignatures("not json"); });
    rejects([&] { module.addSignature(to, other, "different"); });
    rejects([&] { module.addSignature(to, {"", "", "Lib", "1"}, "msvc-x64"); });
    Module x86(examplePe(Architecture::x86));
    rejects([&] { x86.importSignatures(exported); });
    CHECK(x86.signatureCount() == 0);
    module.importSignatures(catalog.exportSignatures());
    CHECK(module.candidates(to).size() == 2 && !module.usesSignature(to));
    CHECK(module.name(to).starts_with("sub_"));
    module.rename(to, "locked");
    module.clearSignatures();
    CHECK(module.candidates(to).empty() && module.name(to) == "locked");
    module.importSignatures(exported);
    CHECK(module.name(to) == "locked");
}
} // namespace

int main()
{
    return runTests(signatures);
}
