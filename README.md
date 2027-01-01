# Refract

Refract 是面向 Windows 的交互式二进制分析项目，重点研究反混淆与虚拟化代码的语义恢复。目标是让分析者能在同一函数上调整 Pass 顺序、修改中间表示或控制流，逐步查看结果，回到任意一次实验的起点。

在 Windows 上打开 PE32 / PE32+，搜索函数和导入，跟随交叉引用，查看控制流图、IR、支配关系和标量 SSA。各函数拥有独立实验历史，可修改常量和边，单步运行 Pass，比较版本，模拟指令并回放 Trace。桌面端只读分析输入，不执行样本。Windows 调试实验和 VM 教学程序范围见下文。

从启动页、文件菜单或资源管理器拖放打开文件。多个 PE 和项目可在独立标签页中查看，Ctrl+Tab 切换。双击调用跳转，Alt+← 返回，Ctrl+P 搜索函数，Ctrl+G 按地址定位，X 查看引用，F2 重命名。保存多函数项目时会嵌入原始 PE 和导入的 Trace。详见[工作区导航与项目格式](docs/modules.md)。

## 三分钟试用

打开自己的 EXE 或 DLL，或用构建测试生成的 `build/Release/module_fixture.dll`。在函数列表中输入 `check_result` 并按回车，双击对 `local_helper` 的调用。按 F10 逐步运行默认 PE 方案，查看指令统计、整数恒等式、跨块常量、条件分支和折叠结果。按 F5 完成余下步骤。Alt+← 可回到调用点，再前进时仍保留被调函数的历史。

也可以在内置样例上核对每步的具体变化。

1. 从启动页选择“整数表达式”，按 F10 逐步执行方案 A，观察 `return t + 20`、`return 10 + 20`、`return 30`。切到 B 后按 F5，检查先折叠时的“无改动”节点。用“+ 步骤”再加一次折叠，另存为 C 并运行。
2. 从“文件 → 内置示例”打开 PE32+ 分支与汇合，选择地址 `0x140001002` 的分支，把目标 T 改为 `0x140001004` 并提交。对比区会列出边变化、不可达块和汇合点的新直接支配者。点击历史树中的原始输入可回退。
3. 选中任意快照，用“从此处分支”运行当前流程，回到同一快照再“无缓存重跑”。在下方选对比基准。保存为 `.refract` 后可独立重开，不依赖原 PE。方案单独导入和另存为 JSON。

“推荐”只检查基础输入。只有勾选自动运行且唯一匹配时才开始执行。手动选择方案总是从基础输入开始。修改只影响分析模型，原始字节与汇编列保持不变。更多细节见[操作与边界](docs/interactive.md)。

## 设计文档

- [IR 模拟](docs/simulation.md) 介绍如何设置初始寄存器和内存、逐步查看计算结果、核对分支选择。快捷键为 Ctrl+Alt+M。
- [栈变量与参数](docs/stack.md) 介绍如何从内层函数的读取追到调用方的写入、检查字节覆盖，以及按需查看 Windows 参数候选。快捷键为 Ctrl+Alt+S。
- [静态库签名](docs/signatures.md) 说明如何收录函数、在其他构建中识别相同实现、核对原型和选择候选名。
- [C++ 与可选 Python SDK](docs/sdk.md) 包含脚本构建、快照查询、编辑、扩展注册和 SSA 说明。
- [Trace 回放](docs/trace.md) 说明如何导入教学记录、按线程定位、查看缺口和动态依赖。
- [需求与可行性](docs/requirements.md) 区分已确定的目标、工程选型和研究风险。
- [分析与编辑模型](docs/architecture.md) 说明如何处理手工修改、Pass 依赖和历史版本。
- [分析方案、规则和插件](docs/profiles.md) 说明如何切换目标方案、自动分析并保留可比较的历史。
- [平台语义与自动命名](docs/semantics.md) 说明如何配置结构体和函数输入，沿 SSA 定位字段读写和后续使用，区分已实现功能与后续目标。
- [里程碑与验收样例](docs/roadmap.md) 定义首个可交互版本及后续阶段的验证方法。

## 在 Windows 上构建和运行

使用 Visual Studio 2022 的 x64 C++ 工具、CMake 3.24 或更新版本、vcpkg 和 Qt 6 的 MSVC x64 套件（已验证 Qt 6.8.3，含 Widgets 和 Test）。将环境变量 `VCPKG_ROOT` 指向 vcpkg 根目录，`QTDIR` 指向含有 `lib/cmake/Qt6` 的套件目录。CMake 配置时会按 [vcpkg 清单](vcpkg.json) 安装 Capstone、Boost.Graph、nlohmann-json 和 spdlog。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" "-DCMAKE_PREFIX_PATH=$env:QTDIR"
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix out/Refract
& ./out/Refract/Refract.exe
```

安装目录带有 Qt 平台插件和项目依赖，目标机还需要 x64 MSVC 运行库。命令行可传多个 PE 或项目文件路径，每个文件独立打开。用 `--check` 可不显示窗口检查程序初始化。构建及测试命令中的 Release 换成 Debug 即可检查调试版。

## M6 Windows 调试对照实验

MSVC x64 构建还提供 `out/Refract/RefractLab.exe`。在终端运行，按回车各前进一步，输入 q 退出。加 `--test` 自动完成六步并验证。实验程序仅启动自身的子进程，不能指定外部程序、PID 或地址。

[固定算术程序](lab/fixture.asm) 在 EAX 中计算 10 + 20，保存到一个 32 位内存单元，再减 7、重新读回和异或 1。[实验程序](lab/main.cpp) 用 Capstone 解码这一段链接到自身的指令，模拟器只解释样例使用的操作数形式。Windows 调试事件提供独立的实际观测。每一行把指令 RVA、汇编、模拟与实际的 EAX 和内存值并排列出。六次执行后分别为 31 和 30。任一位置或结果不符即报告失败。

此样例验证调试事件、地址重定位、单步和状态对照。不模拟其他寄存器、标志、异常或一般内存寻址。请直接运行，避免在另一调试器中调试子进程。运行环境需允许 Windows 子进程调试。

## M7 语义实验

在底部“教学实验 · VM”查看五个[固定样例](src/experiments.cpp)。直接表达式、栈式操作序列和四寄存器操作序列共用一个纯 u8 表达式模型。按字节回绕折叠常量，消去加零、与 255、连续两次与同一常量异或。对 256 个输入逐一对照原表达式、简化结果与独立定义的 `(x + 7) mod 256`。

前三项应无差异。第四项只能解释 8 步中的前 3 步，保留已知前缀并停止比较。第五项故意将结果改成 x + 8，应出现 256 个差异和首个反例。运行 `ctest --test-dir build -C Release -R experiments -V` 可查看报告。这些实验只验证固定指令模型，不识别或还原任意程序中的虚拟机。
