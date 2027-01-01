# PE 模块与多函数项目

直接打开 x86 / x64 EXE 或 DLL，或把一个或多个文件路径传给 Refract。程序以只读方式装入文件。选择入口后即可操作，左侧索引会分批扩展。索引只描述原始文件。IR 中的手工跳转假设留在对应函数的实验历史里。

## 工作区与菜单

- Ctrl+O 或拖放可一次打开多个文件。Ctrl+Shift+O 打开单个 PE 并指定十六进制入口 RVA。Ctrl+T 新建标签，Ctrl+Tab 和 Ctrl+Shift+Tab 切换，Ctrl+W 关闭当前标签。“窗口”菜单可直接选择文档。已打开的同一路径会切回原来的标签。
- 启动页和“文件 → 最近打开”列出至多九条本地路径。可用 Ctrl+1 到 Ctrl+9 打开。清空记录只删除路径记录。每个标签独立维护当前函数、标注、版本与导航位置。标签上的圆点表示有改动。Ctrl+S 保存项目，Ctrl+Shift+S 另存。关闭标签或退出时可取消、放弃或保存。
- “视图”可切换侧栏、底部检查器、代码表示和各分析页。“转到”可直接切到书签、注释或导入列表。选择有注释的指令会在底部显示汇编和注释，悬停可读完整内容。F1 查看操作速查。
- 模块只在活动标签里自动索引。“分析 → 暂停模块索引”保留已有结果，仍可手工导航。取消勾选后从已有进度继续。索引未完成时，未列出的引用不能视作不存在。

## 导航

| 操作 | 效果 |
| --- | --- |
| 左侧切换函数、导入、书签、注释、命名或库候选，输入名称、VA 或 RVA | 过滤列表，回车激活首项，双击激活选中项。悬停查看原名和来源 |
| 列表上方的表示与字节选项 | 选择并排、仅汇编或仅 IR。勾选字节显示原始编码，悬停汇编也能查看 |
| 图上方的模式选项 | 切换汇编、IR 和块概览。块内偏移为十六进制，点击某行定位指令，点击标题回到块首 |
| 空格 / Ctrl+滚轮 | 焦点在列表或图时按空格收起或展开图。图中可拖动平移、按 Ctrl 滚轮缩放或点“适应窗口”查看全图 |
| 双击汇编，或在指令表按 Enter | 跟随原始直接调用或分支。引用导入槽时查看该槽的引用 |
| 双击 IR | 跟随当前假设中的第一条已解析边 |
| X | 查看指令的来向和本函数的出向引用。双击来源列回到调用点，双击目标列跟随代码目标 |
| Ctrl+G | 支持十六进制 VA、rva:1000、file:400。entry:1000 可显式从指定 RVA 建立另一函数 |
| Alt+← / Alt+→ | 按导航顺序返回或前进，保留每个函数的当前快照 |
| 指令表 Ctrl+F / Ctrl+C | 循环查找地址、字节、汇编、IR 或标注，复制当前地址和汇编 |
| F2 / 分号 / Ctrl+B | 修改显示名、编辑注释、切换书签。名称留空恢复原名。符号列表也支持右键命名 |

书签、注释和人工名称属于模块。显示名不会改变寄存器身份、控制流或分析结论。切换函数会保留历史、对比基准、未执行的流程草稿与导入的 Trace。

**保存的 .refract 工作区包含完整原始 PE 和已导入的 Trace。** 文件可能含敏感数据，分享前请核对内容。无需原始文件即可打开未访问过的函数。重新载入时核对已存指令字节、验证编辑，按原始映像重建索引。原有单函数 JSON 项目可以继续打开，不含模块时只能查看其中保存的函数。导航前进、后退栈仅在本次打开期间有效。PE 上限 128 MiB，工作区上限 256 MiB。

## 证据和边界

- PE 结构页展示 PE 头的字段类型、文件偏移和节表。VA 与文件偏移只在实际有字节的范围内双向换算。虚拟零填充与节尾对齐填充不会被当作代码。
- 入口、非转发的可执行导出、x64 异常目录的函数范围、直接调用目标与部分跨范围分支构成候选列表。运行时函数记录可能是编译器拆出的片段。缺少符号或元数据的函数不保证都能发现。手工指定的入口仍可分析。
- 导入名称来自普通导入表，包含按序号导入。间接调用只关联可定位的槽，不假定其运行时内容。内存引用支持可静态求值的绝对地址和 IP 相对地址，带索引或运行时寄存器基址的目标保持未知。数据预览尝试显示带终止符的可打印 ASCII 或 UTF-16LE 英文字符串。
- 每个目录独立解析，异常会保留已确认部分和诊断。左侧状态栏悬停可读诊断。自动索引最多处理 20 万个候选入口、约 150 万个指令地址或引用。未完成时，引用列表可能不完整。手工访问和实验操作独立于自动索引。

## C++ 与 Python

核心 API 见 [Module](../include/refract/module.hpp) 和 [Workspace](../include/refract/workspace.hpp)。Python 模块按 [SDK 说明](sdk.md) 构建。多函数工作区使用二进制读写，原来的单函数 Session 仍使用 JSON 文本。

```python
from pathlib import Path
import refract as rf

path = Path("build/Release/module_fixture.dll")
ws = rf.Workspace.open(path.read_bytes(), path.name)
m = ws.module
while m.progress.pending and not m.progress.limited:
    m.scan(128)
helper = next(va for va, sym in m.functions.items() if sym.name == "local_helper")
call = next(r for r in m.incoming(helper) if r.kind == "call")
ws.navigate(call.function, call.source)
m.bookmark(call.source, True)
m.rename(helper, "辅助函数")
ws.navigate(helper)
ws.session.begin(0, rf.examples()[0])
ws.session.finish()
ws.back()
Path("out/module.refract").write_bytes(ws.save())
```

`ws.session` 始终指向当前活动函数。跨函数保留查询结果时，请保存独立快照。用 `rf.Workspace.load(path.read_bytes())` 重开工作区。
