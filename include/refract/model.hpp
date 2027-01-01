#pragma once

#include <compare>
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace refract {
using Address = std::uint64_t;
using Bytes = std::vector<std::uint8_t>;

enum class Architecture { x86, x64 };
enum class EdgeKind { taken, fallthrough, jump, next };
enum class Condition { none, jo, jno, jb, jae, je, jne, jbe, ja, js, jns, jp, jnp, jl, jge, jle, jg };
enum class Operation {
    unknown, assign, add, sub, bitAnd, bitOr, bitXor, branch, ret, nop, loop,
    load, store, lea, push, pop, call, compare, test, zeroExtend, signExtend,
    pushFlags, popFlags, leave, bitNot, shl, shr, sar, multiply
};

// An empty name denotes a literal. A register read always refers to the pre-state.
struct Operand {
    std::string name;
    std::uint64_t value{};
    bool operator==(const Operand&) const = default;
};

struct Memory {
    std::string segment, base, index;
    std::int64_t displacement{};
    unsigned scale{1}, addressBits{64};
    bool operator==(const Memory&) const = default;
};

struct Edge {
    EdgeKind kind{};
    std::optional<Address> target;
    std::string unresolved;
    bool operator==(const Edge&) const = default;
};

struct Instruction {
    Address address{};
    Bytes bytes;
    std::string assembly;
    Operation op{};
    std::string destination;
    std::vector<Operand> args;
    std::vector<Edge> exits;
    bool writesFlags{};
    unsigned width{32};
    std::optional<Memory> memory;
    bool readsFlags{};
    unsigned sourceWidth{};
    bool memoryRhs{};
    Condition condition{};
    bool operator==(const Instruction&) const = default;
};

struct Function {
    Architecture arch{};
    Address entry{};
    std::map<Address, std::vector<Instruction>> blocks;
    bool operator==(const Function&) const = default;
};

enum class Origin { input, write, opaque, phi };
struct Definition {
    std::string variable;
    Origin origin;
    Address address;
    auto operator<=>(const Definition&) const = default;
};

struct PhiInput {
    // No predecessor means the initial function input, even for an entry loop.
    std::optional<Address> predecessor;
    EdgeKind edge;
    Definition value;
    bool operator==(const PhiInput&) const = default;
};

struct Use {
    Address address;
    std::size_t operand;
    bool phi;
    bool operator==(const Use&) const = default;
};

struct Ssa {
    std::map<Definition, std::vector<PhiInput>> phis;
    std::map<Definition, std::vector<Use>> uses;
    bool operator==(const Ssa&) const = default;
};

struct Analysis {
    std::set<Address> reachable;
    std::map<Address, Address> idom;
    Ssa ssa;
    bool operator==(const Analysis&) const = default;
};

std::string hex(Address address);
std::string edgeName(EdgeKind kind);
std::string describe(const Edge& edge);
std::string describe(const Definition& definition);
std::string describe(const Memory& memory);
std::string registerKey(const std::string& name, Architecture arch);
std::uint64_t truncateTo(std::uint64_t value, unsigned width);
std::optional<std::uint64_t> evaluateScalar(Operation op, unsigned bits, std::uint64_t a,
                                            std::uint64_t b = 0, unsigned sourceBits = 0);
bool memoryUpdate(const Instruction& inst);
unsigned registerShift(const std::string& name);
std::string render(const Instruction& inst, Architecture arch);
void validate(const Function& function);
Analysis analyze(const Function& function);

struct Section {
    std::uint32_t rva, size, fileOffset;
    std::string name;
    std::uint32_t rawSize{}, virtualSize{}, flags{};
};
struct Directory {
    std::uint32_t rva{}, size{};
};
struct Image {
    Architecture arch;
    Address base;
    Address entry;
    std::vector<Section> executable;
    std::vector<Section> sections;
    std::uint32_t headerSize{}, imageSize{}, peOffset{};
    std::array<Directory, 16> directories{};

    std::optional<std::size_t> offset(Address va, std::size_t length = 1) const;
    std::optional<Address> address(std::size_t offset) const;
    bool isCode(Address va) const;
};

// All mappings refer to file-backed executable bytes. No native code is run.
Image parsePe(std::span<const std::uint8_t> file);
Function decode(std::span<const std::uint8_t> file, std::optional<std::uint32_t> rva = {});
Function integerExample();
Bytes examplePe(Architecture arch);
} // namespace refract
