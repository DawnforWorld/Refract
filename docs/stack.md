# 栈变量与参数

在 PE 工程中，选中一条直接调用并按 Enter。继续跟随下一层调用，按 Ctrl+Alt+S 打开“分析 → 栈变量与参数”。选中汇编行会同步选中该指令的全部栈访问。展开行可查看分段来源、读者和覆盖点，双击子行跳到对应指令，Alt+← 返回。

- “入口 SP”以该指令所属函数的入口为原点。“当前 SP”以指令执行前为原点。“链首 SP”以最外层入口为原点，适合跨函数比较。偏移按字节计。x86 使用 ESP，x64 使用 RSP。
- 例如在 x64 中先压入一个寄存器，再经过两次直接调用。若期间没有其他栈调整，内层的 `[rsp+0x10]` 读取链首 `SP−8`，其来源是保存的寄存器。正偏移本身无法证明这是参数。
- `push [rsp+n]` 先用旧栈顶取值再压栈。一次内存读改写会显示读、写两行。子行的字节范围左闭右开，以本次访问起点为零。一个 DWORD 的第二字节被改写后，再读取 DWORD 时可分别检查原写入的第 0 字节、新写入的 1 字节和原写入的最后 2 字节。
- 值栏的寄存器名表示复制时的符号来源。SP0 是当前可定位栈段的起始栈顶。问号表示值未知，横线表示缺少偏移或该列不适用。帧内槽位可能是局部变量、临时空间或保存区。

## 分析假设

默认按每个函数页最近选择的调用路径计算，最多保留 8 个调用点，切断递归。每次对照各页当前快照，失效的调用边会截断先前上下文。取消“沿调用链”只查看本函数。路径随工程保存，旧工程可重新跟随调用建立路径。需要新解码规则时重新打开原 PE，已有工程会保留原始 IR。

静态分析沿已解析的 CFG 求不动点，汇合时只保留所有到达路径一致的寄存器和字节来源。循环记录静态写入位置，不区分迭代次数。未知地址写入使已跟踪的栈内容失效，未建模指令可能使整个栈状态失效。栈顶未知时仍能显示直接寻址的当前 SP 偏移。最多跟踪每个状态 1024 字节，遇到存储或计算限制会提示结果受限。

默认在调用返回后放弃栈与寄存器假设。显式勾选 Windows ABI 后，x64 假设返回时 RSP 不变，保留非易失寄存器，显示本函数设置的 RCX、RDX、R8、R9 和从调用前 RSP+0x20 开始的栈参数候选。x86 仅列出从调用前 ESP 开始的栈参数候选，返回时清栈方式未知。最多检查 12 个栈位置，跳过返回地址、标志位和直接寄存器压栈。候选可能包含临时值，不推断参数类型、完整原型或是否真的发生返回。

## 核对运行记录

给 [Trace v1](trace.md) 事件提供执行前的 `sp` 及完整的读写列表。导入后切到栈面板，展开带有 Trace 计数的行。双击观测可回到对应的线程和序号。只关联当前函数能映射的指令，要求方向、字节数和运行地址全部吻合。运行地址按事件的栈顶加当前 SP 偏移计算。只有地址映射、缺失指令字节或事件前有缺口时，保留相应标记。

每条观测单独显示。一次运行记录的值不会替换静态推断，记录本身也不能证实此前选定的整个调用路径。Python 中使用 `report.attach_trace(trace)` 再读取各行的 `observations`，C++ 中使用 `report.attachTrace(trace)`。再次关联同一函数会替换之前的观测。

## SDK

C++ 使用 `Workspace::stack(withCallers, windowsAbi)`。Python 示例在测试构建的 DLL 中定位一个真实的参数准备点。

```python
from pathlib import Path
import refract as rf

ws = rf.Workspace.open(Path("build/Release/module_fixture.dll").read_bytes())
ws.navigate(next(va for va, s in ws.module.functions.items() if s.name == "shipping_cost"))
report = ws.stack(windows_abi=True)
for e in report.events:
    print(hex(e.site.instruction), e.kind, e.role, e.value, e.entry_offset, e.sp_offset)
    for part in e.sources:
        if part.writer:
            print(part.first, part.size, hex(part.writer.instruction), part.writer_offset)
```

在调用指令处用 `ws.focus(call_va)` 再 `ws.navigate(callee_va)` 建立上下文。写入事件的 `readers` 和 `overwrites` 是读者和覆盖位置，`sources` 是旧字节。测试见 [stack.cpp](../tests/stack.cpp)、[sdk.py](../tests/sdk.py) 和 [desktop.cpp](../tests/desktop.cpp)。
