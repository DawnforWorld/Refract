#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <capstone/capstone.h>

#include <array>
#include <cstdint>
#include <format>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

extern "C" std::uint32_t LabStart(std::uint32_t* cell);
extern "C" std::uint32_t LabCell;
extern "C" const std::uint8_t LabEntry, LabEnd;

namespace {
using Address = std::uintptr_t;
struct Values {
    std::uint32_t eax{}, cell{};
    bool operator==(const Values&) const = default;
};

struct Step {
    Address rva;
    std::string assembly;
    Values after;
};

Address relative(const void* ptr)
{
    return reinterpret_cast<Address>(ptr) - reinterpret_cast<Address>(GetModuleHandleW(nullptr));
}

void require(bool ok, const std::string& message)
{
    if (!ok)
        throw std::runtime_error(message);
}

void winCheck(BOOL result, const char* operation)
{
    if (!result)
        throw std::runtime_error(std::format("{} failed (Win32 {})", operation, GetLastError()));
}

class Simulation {
    csh handle_{};
    cs_insn* code_{};
    std::size_t count_{};
    std::size_t next_{};
    Values values_;

public:
    Simulation()
    {
        const auto start = relative(&LabEntry);
        const auto size = relative(&LabEnd) - start;
        require(size > 0 && size < 128, "Unexpected fixture bounds");
        require(cs_open(CS_ARCH_X86, CS_MODE_64, &handle_) == CS_ERR_OK, "Capstone unavailable");
        cs_option(handle_, CS_OPT_DETAIL, CS_OPT_ON);
        count_ = cs_disasm(handle_, &LabEntry, size, start, 0, &code_);
        if (!count_ || !code_[0].detail || code_[count_ - 1].address + code_[count_ - 1].size != start + size) {
            cs_free(code_, count_);
            cs_close(&handle_);
            throw std::runtime_error("Incomplete fixture disassembly");
        }
    }
    Simulation(const Simulation&) = delete;
    ~Simulation()
    {
        cs_free(code_, count_);
        cs_close(&handle_);
    }

    bool done() const { return next_ == count_; }

    Step step()
    {
        require(!done(), "End of simulation");
        const auto& insn = code_[next_++];
        const auto& x = insn.detail->x86;
        require(x.op_count == 2, "Unsupported fixture operand count");
        const auto cell = [](const cs_x86_op& op) {
            return op.type == X86_OP_MEM && op.size == 4 && op.mem.base == X86_REG_RCX
                && op.mem.index == X86_REG_INVALID && !op.mem.disp;
        };
        const auto& dest = x.operands[0];
        const auto& src = x.operands[1];
        if (cell(dest) && insn.id == X86_INS_MOV && src.type == X86_OP_REG && src.reg == X86_REG_EAX) {
            values_.cell = values_.eax;
        } else {
            require(dest.type == X86_OP_REG && dest.reg == X86_REG_EAX, "Unsupported destination");
            require(src.type == X86_OP_IMM || cell(src), "Unsupported source");
            const auto value = cell(src) ? values_.cell : static_cast<std::uint32_t>(src.imm);
            switch (insn.id) {
            case X86_INS_MOV: values_.eax = value; break;
            case X86_INS_ADD: values_.eax += value; break;
            case X86_INS_SUB: values_.eax -= value; break;
            case X86_INS_XOR: values_.eax ^= value; break;
            default: throw std::runtime_error("Unsupported fixture operation");
            }
        }
        return {insn.address, std::string(insn.mnemonic) + " " + insn.op_str, values_};
    }
};

// No external target, PID, address, code or command line is accepted. The
// child is another instance of this executable running only the fixture.
class Observation {
    PROCESS_INFORMATION child_{};
    DEBUG_EVENT event_{};
    Address base_{};
    CONTEXT cpu_{};
    bool pending_{}, exited_{};

    void resume(DWORD status = DBG_CONTINUE)
    {
        winCheck(ContinueDebugEvent(event_.dwProcessId, event_.dwThreadId, status), "ContinueDebugEvent");
        pending_ = false;
    }

    void waitFor(DWORD expected)
    {
        for (;;) {
            winCheck(WaitForDebugEvent(&event_, 5000), "WaitForDebugEvent");
            pending_ = true;
            DWORD status = DBG_CONTINUE;
            switch (event_.dwDebugEventCode) {
            case CREATE_PROCESS_DEBUG_EVENT:
                base_ = reinterpret_cast<Address>(event_.u.CreateProcessInfo.lpBaseOfImage);
                if (event_.u.CreateProcessInfo.hFile)
                    CloseHandle(event_.u.CreateProcessInfo.hFile);
                break;
            case LOAD_DLL_DEBUG_EVENT:
                if (event_.u.LoadDll.hFile)
                    CloseHandle(event_.u.LoadDll.hFile);
                break;
            case EXIT_PROCESS_DEBUG_EVENT:
                exited_ = true;
                resume();
                require(!expected && event_.u.ExitProcess.dwExitCode == 0, "Unexpected fixture exit");
                return;
            case EXCEPTION_DEBUG_EVENT: {
                const auto code = event_.u.Exception.ExceptionRecord.ExceptionCode;
                const auto address = reinterpret_cast<Address>(event_.u.Exception.ExceptionRecord.ExceptionAddress);
                if (expected && code == expected && event_.dwThreadId == child_.dwThreadId
                    && (code != EXCEPTION_BREAKPOINT || address + 1 == base_ + relative(&LabEntry))) {
                    cpu_.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
                    winCheck(GetThreadContext(child_.hThread, &cpu_), "GetThreadContext");
                    require(cpu_.Rcx == base_ + relative(&LabCell), "Fixture cell mismatch");
                    return;
                }
                // The loader emits its own breakpoint before the program starts.
                if (code != EXCEPTION_BREAKPOINT)
                    status = DBG_EXCEPTION_NOT_HANDLED;
                break;
            }
            }
            resume(status);
        }
    }

public:
    Observation()
    {
        std::wstring path(32768, L'\0');
        const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        require(length && length < path.size(), "Cannot resolve fixture image");
        path.resize(length);
        std::wstring command = L"\"" + path + L"\" --fixture";
        STARTUPINFOW info{};
        info.cb = sizeof(info);
        winCheck(CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE,
                 DEBUG_ONLY_THIS_PROCESS | CREATE_NO_WINDOW, nullptr, nullptr, &info, &child_), "CreateProcess");
    }
    Observation(const Observation&) = delete;
    ~Observation()
    {
        if (!exited_)
            TerminateProcess(child_.hProcess, 1);
        if (pending_)
            ContinueDebugEvent(event_.dwProcessId, event_.dwThreadId, DBG_CONTINUE);
        CloseHandle(child_.hThread);
        CloseHandle(child_.hProcess);
    }

    void start()
    {
        waitFor(EXCEPTION_BREAKPOINT);
        require(cpu_.Rip == base_ + relative(&LabEntry) && cpu_.Rax == 0, "Unexpected fixture entry");
    }

    Values step(Address rva)
    {
        require(cpu_.Rip == base_ + rva && rva >= relative(&LabEntry) && rva < relative(&LabEnd),
                "Instruction positions diverged");
        cpu_.EFlags |= 0x100;
        winCheck(SetThreadContext(child_.hThread, &cpu_), "SetThreadContext");
        resume();
        waitFor(EXCEPTION_SINGLE_STEP);
        Values actual{static_cast<std::uint32_t>(cpu_.Rax), 0};
        SIZE_T copied{};
        winCheck(ReadProcessMemory(child_.hProcess, reinterpret_cast<void*>(base_ + relative(&LabCell)),
                                   &actual.cell, sizeof(actual.cell), &copied), "Read fixture cell");
        require(copied == sizeof(actual.cell), "Partial observation");
        return actual;
    }

    void finish()
    {
        require(cpu_.Rip == base_ + relative(&LabEnd), "Unexpected final instruction");
        cpu_.EFlags &= ~DWORD{0x100};
        winCheck(SetThreadContext(child_.hThread, &cpu_), "Clear single step");
        resume();
        waitFor(0);
    }
};

void run(bool interactive)
{
    constexpr std::array<Values, 6> expected{{{10, 0}, {30, 0}, {30, 30}, {23, 30}, {30, 30}, {31, 30}}};
    Simulation simulation;
    Observation observation;
    observation.start();
    std::cout << "RVA         Instruction                Sim EAX / cell     Observed EAX / cell\n";
    std::size_t i = 0;
    while (!simulation.done()) {
        if (interactive) {
            std::cout << "[Enter] step, [q] quit " << std::flush;
            std::string line;
            if (!std::getline(std::cin, line) || line == "q")
                return;
        }
        const auto step = simulation.step();
        const auto actual = observation.step(step.rva);
        std::cout << std::format("0x{:08X}  {:25}  {:5} / {:5}        {:5} / {:5}\n",
                                 step.rva, step.assembly, step.after.eax, step.after.cell,
                                 actual.eax, actual.cell);
        require(step.after == actual && actual == expected.at(i++), "State mismatch");
    }
    require(i == expected.size(), "Unexpected step count");
    observation.finish();
    std::cout << "PASS: all six independent observations match.\n";
}
} // namespace

int main(int argc, char** argv)
{
    try {
        static_assert(sizeof(void*) == 8);
        if (argc == 2 && std::string_view(argv[1]) == "--fixture") {
            if (!IsDebuggerPresent())
                return 2;
            return LabStart(&LabCell) == 31 && LabCell == 30 ? 0 : 3;
        }
        require(argc == 1 || (argc == 2 && std::string_view(argv[1]) == "--test"),
                "Usage: RefractLab [--test]");
        run(argc == 1);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
