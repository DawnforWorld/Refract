#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <refract/workspace.hpp>

namespace py = pybind11;
using namespace refract;
using namespace pybind11::literals;

void bindWorkspace(py::module_& m)
{
    py::class_<Location>(m, "Location")
        .def_readonly("function", &Location::function)
        .def_readonly("instruction", &Location::instruction);
    py::class_<StackPiece>(m, "StackPiece")
        .def_readonly("first", &StackPiece::first)
        .def_readonly("size", &StackPiece::size)
        .def_readonly("writer_offset", &StackPiece::writerOffset)
        .def_readonly("writer", &StackPiece::writer)
        .def_readonly("role", &StackPiece::role);
    py::class_<StackObservation>(m, "StackObservation")
        .def_readonly("id", &StackObservation::id)
        .def_readonly("address", &StackObservation::address)
        .def_readonly("value", &StackObservation::value)
        .def_readonly("bytes_match", &StackObservation::bytesMatch)
        .def_readonly("gap", &StackObservation::gap);
    py::class_<StackAccess>(m, "StackAccess")
        .def_readonly("site", &StackAccess::site)
        .def_readonly("kind", &StackAccess::kind)
        .def_readonly("role", &StackAccess::role)
        .def_readonly("value", &StackAccess::value)
        .def_readonly("entry_offset", &StackAccess::entryOffset)
        .def_readonly("sp_offset", &StackAccess::spOffset)
        .def_readonly("root_offset", &StackAccess::rootOffset)
        .def_readonly("bytes", &StackAccess::bytes)
        .def_readonly("producer", &StackAccess::producer)
        .def_readonly("sources", &StackAccess::sources)
        .def_readonly("readers", &StackAccess::readers)
        .def_readonly("observations", &StackAccess::observations)
        .def_readonly("overwrites", &StackAccess::overwrites);
    py::class_<StackReport>(m, "StackReport")
        .def("attach_trace", &StackReport::attachTrace)
        .def_readonly("callers", &StackReport::callers)
        .def_readonly("events", &StackReport::events)
        .def_readonly("windows_abi", &StackReport::windowsAbi)
        .def_readonly("diagnostics", &StackReport::diagnostics);
    py::class_<Section>(m, "Section")
        .def_readonly("name", &Section::name).def_readonly("rva", &Section::rva)
        .def_readonly("offset", &Section::fileOffset).def_readonly("size", &Section::size)
        .def_readonly("raw_size", &Section::rawSize).def_readonly("virtual_size", &Section::virtualSize)
        .def_readonly("flags", &Section::flags);
    py::class_<Image>(m, "Image")
        .def_readonly("base", &Image::base).def_readonly("entry", &Image::entry)
        .def_readonly("arch", &Image::arch).def_readonly("sections", &Image::sections)
        .def_readonly("image_size", &Image::imageSize).def_readonly("header_size", &Image::headerSize)
        .def("offset", &Image::offset, "va"_a, "length"_a=1)
        .def("address", &Image::address).def("is_code", &Image::isCode);
    py::class_<Symbol>(m, "Symbol")
        .def_readonly("address", &Symbol::address).def_readonly("name", &Symbol::name)
        .def_readonly("source", &Symbol::source).def_readonly("end", &Symbol::end);
    py::class_<Import>(m, "Import")
        .def_readonly("slot", &Import::slot).def_readonly("name", &Import::name)
        .def_readonly("library", &Import::library);
    py::class_<Reference>(m, "Reference")
        .def_readonly("function", &Reference::function).def_readonly("source", &Reference::from)
        .def_readonly("target", &Reference::to)
        .def_property_readonly("kind", [](const Reference& r) { return describe(r.kind); });
    py::class_<ScanProgress>(m, "ScanProgress")
        .def_readonly("scanned", &ScanProgress::scanned).def_readonly("pending", &ScanProgress::pending)
        .def_readonly("instructions", &ScanProgress::instructions).def_readonly("failed", &ScanProgress::failed)
        .def_readonly("truncated", &ScanProgress::truncated)
        .def_readonly("limited", &ScanProgress::limited);
    py::class_<Field>(m, "Field")
        .def_readonly("offset", &Field::offset).def_readonly("type", &Field::type)
        .def_readonly("name", &Field::name).def_readonly("value", &Field::value);
    py::class_<LibrarySymbol>(m, "LibrarySymbol")
        .def(py::init<std::string, std::string, std::string, std::string>(),
             "name"_a, "prototype"_a, "library"_a, "version"_a)
        .def_readonly("name", &LibrarySymbol::name).def_readonly("prototype", &LibrarySymbol::prototype)
        .def_readonly("library", &LibrarySymbol::library).def_readonly("version", &LibrarySymbol::version);
    py::class_<FieldAccess>(m, "FieldAccess")
        .def_readonly("instruction", &FieldAccess::instruction)
        .def_readonly("access", &FieldAccess::access).def_readonly("object", &FieldAccess::object)
        .def_readonly("structure", &FieldAccess::structure).def_readonly("field", &FieldAccess::field)
        .def_readonly("type", &FieldAccess::type).def_readonly("source", &FieldAccess::source)
        .def_readonly("offset", &FieldAccess::offset).def_readonly("bits", &FieldAccess::bits)
        .def_readonly("consumers", &FieldAccess::consumers);
    py::class_<Module>(m, "Module")
        .def_property_readonly("layout", &Module::layout)
        .def("layout_template", &Module::layoutTemplate)
        .def("set_layout", &Module::setLayout)
        .def("clear_layout", &Module::clearLayout)
        .def("field_accesses", &Module::fieldAccesses)
        .def("add_signature", &Module::addSignature, "entry"_a, "symbol"_a, "build"_a)
        .def("import_signatures", &Module::importSignatures)
        .def("export_signatures", &Module::exportSignatures)
        .def("clear_signatures", &Module::clearSignatures)
        .def_property_readonly("signature_count", &Module::signatureCount)
        .def_property_readonly("signature_build", &Module::signatureBuild)
        .def("signature_length", &Module::signatureLength)
        .def("candidates", &Module::candidates)
        .def("uses_signature", &Module::usesSignature)
        .def_property_readonly("image", &Module::image)
        .def_property_readonly("fields", &Module::fields)
        .def_property_readonly("functions", &Module::functions)
        .def_property_readonly("imports", &Module::imports)
        .def_property_readonly("references", &Module::references)
        .def_property_readonly("comments", &Module::comments)
        .def_property_readonly("bookmarks", &Module::bookmarks)
        .def_property_readonly("names", &Module::names)
        .def_property_readonly("diagnostics", &Module::diagnostics)
        .def_property_readonly("progress", &Module::progress)
        .def("scan", &Module::scan, "batch"_a=64)
        .def("name", &Module::name).def("preview", &Module::preview)
        .def("rename", &Module::rename).def("comment", &Module::comment)
        .def("bookmark", &Module::bookmark).def("containing", &Module::containing)
        .def("incoming", &Module::incoming).def("outgoing", &Module::outgoing)
        .def("open", &Module::open);
    py::class_<Workspace>(m, "Workspace")
        .def_static("open", [](py::bytes bytes, std::string name, std::optional<std::uint32_t> rva,
                               Registry registry) {
            auto view = bytes.cast<std::string_view>();
            return Workspace::open(Bytes(view.begin(), view.end()), std::move(name), rva, std::move(registry));
        }, "image"_a, "name"_a="", "rva"_a=py::none(), "registry"_a=Registry::builtins())
        .def_static("load", [](py::bytes data, Registry registry) {
            return Workspace::load(data.cast<std::string_view>(), std::move(registry));
        }, "data"_a, "registry"_a=Registry::builtins())
        .def("save", [](const Workspace& ws) { return py::bytes(ws.save()); })
        .def_property_readonly("module", [](Workspace& ws) { return ws.module(); },
                               py::return_value_policy::reference_internal)
        .def_property_readonly("session", [](Workspace& ws) -> Session& { return ws.page().session; },
                               py::return_value_policy::reference_internal)
        .def_property_readonly("location", [](const Workspace& ws) {
            return py::make_tuple(ws.location().function, ws.location().instruction);
        })
        .def("focus", &Workspace::focus)
        .def("stack", &Workspace::stack, "with_callers"_a=true, "windows_abi"_a=false)
        .def("simulate", &Workspace::simulate, "registers"_a=py::dict(), "memory"_a=py::dict(),
             "limit"_a=1024, "follow_calls"_a=false)
        .def("navigate", &Workspace::navigate, "function"_a, "instruction"_a=py::none())
        .def("back", &Workspace::back).def("forward", &Workspace::forward)
        .def_property_readonly("visited", &Workspace::visited);
}
