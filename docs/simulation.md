# IR 模拟

在 PE 工程中按 Ctrl+Alt+M 打开“分析 → IR 模拟”。输入初始值后按 Enter 或点击“模拟”，用上一步、下一步或直接选行检查执行顺序。每行对应一次指令执行，显示读取、写入、运算标志和后继地址。顶部显示整段模拟的停止位置及最终寄存器。更换版本或输入后需重新模拟。

## 输入与示例

寄存器用完整名称，整数可用十进制或 0x 十六进制。内存用地址递增顺序的十六进制字节串。多个字段用空格分隔。

- PE32 菱形示例输入 `ecx=0`，预期 EAX 为 32。输入 `ecx=1`，预期为 30。
- 打开测试生成的 `module_fixture.dll`，在 `shipping_cost` 的直接调用处按回车进入内部函数，输入 `rcx=7 rdx=4 rsp=0x100000 rdi=0`。对应的[源代码](../tests/sample_math.cpp)计算 7 × 13 + 4 × 7 + 100，预期 RAX 为 219，即 0xDB。
- 同一 DLL 的 `item_count` 可输入 `rcx=0x2000 [0x2004]=78563412 rsp=0x100000 rdi=0`。内存按小端序读取，预期 RAX 为 0x12345678。

## 核对一次内部调用

在同一 DLL 的 `shipping_cost` 输入 `rcx=7 rdx=4 rsp=0x100000 rdi=0`。默认停在调用指令前。勾选“跟随直接调用”再模拟，检查调用写入的返回地址、内层函数的计算、返回时读回的地址，以及外层加 7 后的 RAX。最终应为 226，即 0xE2，RSP 恢复为 0x100000。内层步骤的地址用紫色显示，双击可切换到对应函数。切换页面后原来的模拟列表会清空。

跟随模式使用同一模块内近调用的直接目标。已打开的函数使用当前快照，其他目标按原 PE 临时解码，最多额外解码 32 个函数。调用深度上限为 32。返回时先核对栈顶位置与返回地址，再恢复调用方的执行位置，支持近返回立即数清栈。遇到不匹配的返回、间接调用、模块外目标或未建模的状态会停止。模拟不会替换工程中的静态指令、书签、快照或 Trace。

## 模型边界

从当前版本的函数入口开始。模拟使用独立的寄存器表和字节表，只能读取输入和已写入的内存。不会映射宿主内存，不执行文件中的机器码。界面上限为 1024 步。遇到未提供的输入、未知指令、无法确定的条件或未解析出口会停止并指出原因。停止行不计入已完成步数。

支持基础整数、内存寻址、数据扩展、部分寄存器、压栈出栈、LEAVE 和显式分支。ADD、SUB、CMP、TEST 及按位逻辑计算 CF、ZF、SF、OF 和 PF。移位计数为零保留标志，非零移位、乘法和被化简后缺少运算语义的标志写入保守地标为未知。尚未处理完整标志保存与恢复、段基址、隐式循环计数、异常与系统调用。顶层近返回处结束，最终状态是退出函数前的状态。

## SDK

C++ 使用 [simulate](../include/refract/simulate.hpp)。Python 从当前快照取出函数。

```python
import refract as rf

f = rf.decode(rf.example_pe(rf.Architecture.x86))
run = rf.simulate(f, {"ecx": 1}, memory={}, limit=100)
assert run.stop == "return" and run.registers["eax"] == 30
for step in run.steps:
    print(hex(step.instruction), step.flags, step.next)
```

SDK 的内存输入是地址到单字节值的映射。步数限制在 1 到 65536，初始内存最多 1 MiB。每个步骤的 `reads` 和 `writes` 均记录位宽和值。内存有 `address`，寄存器有 `name`。

模块内跟随调用使用 Python 的 `ws.simulate(registers, follow_calls=True)` 或 C++ 的 `ws.simulate(registers, {}, 1024, true)`。每步的 `function` 和 `depth` 给出函数入口与调用深度。可用 `run.listing[step.function, step.instruction]` 查看当次模拟的 IR。
