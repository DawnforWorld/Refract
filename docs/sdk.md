# C++ 与 Python 接口

桌面程序和脚本共用 [Session](../include/refract/session.hpp)。一个会话持有一个函数的历史，单线程使用。选择版本不会删除其他分支。编辑命令要提供当前版本 ID 和预期原值。函数、指令、定义和图查询见 [model.hpp](../include/refract/model.hpp)。

## C++20

在 CMake 中链接 `refract_core`。注册表在创建会话时复制。例子中的分析器可被 A、B 两个方案复用。

```cpp
#include <refract/session.hpp>
using namespace refract;

void review()
{
    auto registry = Registry::builtins();
    registry.installed["local"] = "1";
    registry.passes.emplace("local.count", Pass{"local", true, [](Function& f) {
        return std::to_string(f.blocks.size());
    }});
    Session s(integerExample(), "demo", registry);
    for (auto plan : examples()) {
        plan.dependencies["local"] = "1";
        plan.steps.push_back({"count", "local.count"});
        s.begin(0, plan);
        s.finish();
    }
    s.select(0);
    s.edit(0, ConstantEdit{0, 0, 10, 11});
}
```

只读步骤修改工作副本会被拒绝。变换可以修改 IR 操作数和边，必须保留原始地址、字节、汇编以及块和指令的身份。异常不会发布当前步骤。插件按输入和声明版本确定性执行，改变行为时请同步更新能力版本，依赖外部状态时传入 `false` 关闭缓存。插件属于受信任的本地程序，不能用于隔离不可信代码。

## 可选 Python 模块

用已安装开发头文件及导入库的 x64 CPython 3.10+ 和 pybind11 3。先按 README 完成普通 CMake 配置，再执行以下命令。本机验证版本为 CPython 3.14.6 与 pybind11 3.1.0。

```powershell
python -m venv out/sdk
$python = (Resolve-Path ./out/sdk/Scripts/python.exe).Path
& $python -m pip install 'pybind11>=3.0.1,<4'
$pybind = & $python -m pybind11 --cmakedir
cmake -S . -B build -DREFRACT_PYTHON=ON "-DPython_EXECUTABLE=$python" "-Dpybind11_DIR=$pybind"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
$env:PYTHONPATH = (Resolve-Path build/Release).Path
& $python
```

```python
from pathlib import Path
import refract as rf

s = rf.Session(rf.integer_example(), "demo")
edited = s.edit_constant(0, 0, 0, 10, 11)
s.begin(edited, rf.examples()[0])
s.finish()
f = s.current.function
print(f.blocks[f.entry][-1].render(f.arch))  # return 31
Path("out/demo.refract").write_text(s.save(), encoding="utf-8")
```

`rf.decode(bytes, rva=None)` 读取 PE。用 `s.edit_target(s.cursor, block, rf.EdgeKind.taken, old, new)` 改真分支，旧、新目标均为 VA。用 `s.replay(s.cursor, source)` 将其他分支的单次编辑重放到当前版本，source 是原编辑结果的快照 ID。用 `s.current.analysis.definitions` 读取各定义、使用及 φ 输入。操作数下标从 0 开始。Python 数据结构为副本，修改方案时请整体赋回 `steps` 和 `dependencies`。

`register_pass` 的回调接收独立的函数副本。分析器返回字符串，变换返回一对值 `(function, message)`，可在临时会话里提交修改后取出函数。完整例子见 [Python 测试](../tests/sdk.py)。脚本生成的项目可由桌面程序打开。依赖脚本回调的步骤只能在装有同版本回调的会话里重跑，桌面程序不执行项目附带的脚本。

## 统计指令覆盖

在已设置 PYTHONPATH 的环境中运行 `python tools/ir_stats.py build/Release/module_fixture.dll build/Release/Refract.exe`。脚本只读取文件，按模块内已解码的指令起始 VA 去重，使用 `Instruction.op` 和 `rf.Operation` 统计各类指令，另列未知助记符、扫描失败及截断数量。未发现的代码不在分母中，已分类的调用、返回、算术等仍可能只有部分语义。扩展指令的输入位宽见 `source_width`，内存比较的左右顺序见 `memory_rhs`。

## SSA 的范围

SSA 是低层 IR 的只读派生结果。只分析已解析图中的可达块，最多跟踪 64 个不同的标量。定义由变量、来源种类、地址共同标识。输入、写入、未知指令和 φ 的定义分别显示为 `eax@input`、`eax@0x…`、`?eax@0x…` 和 `φ(eax)@0x…`。x64 上 EAX 和 RAX 共用 RAX 定义。地址基址与索引、栈指针及条件分支使用的标志也参与跟踪。未知指令和调用保守地使已跟踪变量失效。未建模内存 SSA 和完整 CPU 状态。

只在变量活跃的汇合点插入 φ，保留每条已解析前驱边的种类，包括同一块发出的平行边。入口被回跳时保留初始输入。编辑或变换后从新 IR 重建。桌面底部 SSA 页双击定义可定位指令。回归测试覆盖[菱形、循环和未知定义](../tests/ssa.cpp)。
