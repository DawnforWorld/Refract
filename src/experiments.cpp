#include <refract/experiments.hpp>

#include <array>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <stdexcept>

namespace refract {
namespace {
using Byte = std::uint8_t;
enum class Op { input, literal, add, bitXor, bitAnd, output, unknown };
struct Expression;
using Expr = std::shared_ptr<const Expression>;
struct Expression {
    Op op;
    Byte value;
    Expr left, right;
};

Expr input() { return std::make_shared<Expression>(Op::input, Byte{}); }
Expr constant(Byte k) { return std::make_shared<Expression>(Op::literal, k); }
Expr binary(Op op, Expr a, Expr b)
{
    return std::make_shared<Expression>(op, Byte{}, std::move(a), std::move(b));
}

Byte evaluate(const Expr& e, Byte x)
{
    switch (e->op) {
    case Op::input: return x;
    case Op::literal: return e->value;
    case Op::add: return static_cast<Byte>(evaluate(e->left, x) + evaluate(e->right, x));
    case Op::bitXor: return evaluate(e->left, x) ^ evaluate(e->right, x);
    case Op::bitAnd: return evaluate(e->left, x) & evaluate(e->right, x);
    default: throw std::logic_error("Invalid expression");
    }
}

std::string show(const Expr& e)
{
    if (e->op == Op::input)
        return "x";
    if (e->op == Op::literal)
        return std::to_string(e->value);
    const auto symbol = e->op == Op::add ? " + " : e->op == Op::bitXor ? " ^ " : " & ";
    return "(" + show(e->left) + symbol + show(e->right) + ")";
}

Expr reduce(const Expr& e)
{
    if (!e->left)
        return e;
    const auto lhs = reduce(e->left), rhs = reduce(e->right);
    if (rhs->op == Op::literal) {
        if (lhs->op == Op::literal)
            return constant(evaluate(binary(e->op, lhs, rhs), 0));
        if ((e->op == Op::add || e->op == Op::bitXor) && !rhs->value)
            return lhs;
        if (e->op == Op::bitAnd && rhs->value == 255)
            return lhs;
        if (e->op == Op::bitXor && lhs->op == Op::bitXor && lhs->right->op == Op::literal
            && lhs->right->value == rhs->value)
            return lhs->left;
    }
    return binary(e->op, lhs, rhs);
}

struct Lift {
    Expr value;
    std::size_t consumed;
    std::string issue;
};

// Each toy VM has its own operand model. Both lower to the same pure u8 tree.
struct StackOp { Op op; Byte literal{}; };
Lift liftStack(const std::vector<StackOp>& program)
{
    std::vector<Expr> stack;
    for (std::size_t i = 0; i < program.size(); ++i) {
        auto [op, k] = program[i];
        if (op == Op::input)
            stack.push_back(input());
        else if (op == Op::literal)
            stack.push_back(constant(k));
        else if (op == Op::output && stack.size() == 1 && i + 1 == program.size())
            return {stack.back(), i + 1, {}};
        else if ((op == Op::add || op == Op::bitXor || op == Op::bitAnd) && stack.size() >= 2) {
            const auto rhs = stack.back();
            stack.pop_back();
            stack.back() = binary(op, stack.back(), rhs);
        } else {
            return {stack.empty() ? nullptr : stack.back(), i,
                    std::format("stack[{}]: unknown instruction or invalid stack", i)};
        }
    }
    return {nullptr, program.size(), "missing output"};
}

struct RegOp { Op op; Byte dst; Byte a{}; Byte b{}; };
Lift liftRegisters(const std::vector<RegOp>& program)
{
    std::array<Expr, 4> regs;
    for (std::size_t i = 0; i < program.size(); ++i) {
        auto [op, dst, a, b] = program[i];
        if (dst >= regs.size())
            return {nullptr, i, "invalid register"};
        if (op == Op::input)
            regs[dst] = input();
        else if (op == Op::literal)
            regs[dst] = constant(a);
        else if (op == Op::output && regs[dst] && i + 1 == program.size())
            return {regs[dst], i + 1, {}};
        else if ((op == Op::add || op == Op::bitXor || op == Op::bitAnd)
                 && a < regs.size() && b < regs.size() && regs[a] && regs[b])
            regs[dst] = binary(op, regs[a], regs[b]);
        else
            return {nullptr, i, std::format("register[{}]: unknown operation or input", i)};
    }
    return {nullptr, program.size(), "missing output"};
}

Experiment check(std::string name, const Lift& lift, std::size_t count, Expr alternative = {})
{
    Experiment result;
    result.sample = std::move(name);
    result.total = count;
    result.explained = lift.consumed;
    result.unknown = lift.issue;
    result.expression = lift.value ? show(lift.value) : "?";
    if (!lift.issue.empty())
        return result;

    const auto simplified = alternative ? alternative : reduce(lift.value);
    result.simplified = show(simplified);
    for (unsigned i = 0; i < 256; ++i) {
        const auto x = static_cast<Byte>(i);
        // Independent specification shared by all three teaching samples.
        const auto reference = static_cast<Byte>(i + 7);
        const auto original = evaluate(lift.value, x);
        const auto actual = evaluate(simplified, x);
        ++result.compared;
        if (reference != original || actual != original) {
            if (!result.differences)
                result.firstDifference = std::format("x={} expected={} lifted={} result={}",
                                                     i, reference, original, actual);
            ++result.differences;
        }
    }
    return result;
}
} // namespace

std::vector<Experiment> teachingExperiments()
{
    const auto expression = binary(Op::add, binary(Op::bitAnd, input(), constant(255)),
                                   binary(Op::add, constant(250), constant(13)));
    const std::vector<StackOp> stack{
        {Op::input}, {Op::literal, 7}, {Op::add}, {Op::literal, 85}, {Op::bitXor},
        {Op::literal, 85}, {Op::bitXor}, {Op::output}};
    const std::vector<RegOp> registers{
        {Op::input, 0}, {Op::literal, 1, 0}, {Op::add, 2, 0, 1}, {Op::literal, 1, 7},
        {Op::add, 2, 2, 1}, {Op::literal, 3, 255}, {Op::bitAnd, 0, 2, 3}, {Op::output, 0}};
    auto partial = stack;
    partial[3] = {Op::unknown};
    const auto lifted = liftStack(stack);
    return {
        check("u8 表达式", {expression, 1, {}}, 1),
        check("栈式 VM", lifted, stack.size()),
        check("寄存器 VM", liftRegisters(registers), registers.size()),
        check("未知指令", liftStack(partial), partial.size()),
        check("错误变换", lifted, stack.size(), binary(Op::add, input(), constant(8)))
    };
}
} // namespace refract
