# Refract

Refract 是面向 Windows 的交互式二进制静态分析平台，重点研究反混淆与虚拟化代码的语义恢复。

**当前可以在 Windows x64 上只读打开 PE、ELF 和原始 BIN，在文件偏移与映射地址之间双向定位，并用 x86 或 x64 模式解码。** 对已有的代码块和边，可以[查询后继和可达块](#查询后继和可达块)。[文件检查](#查看-pe-和-elf-的入口和映射)、[单条解码](#查看一条指令的操作数和跳转目标)和图查询均提供独立 C++ 示例。从指令自动构造单函数控制流图和桌面浏览仍待实现。

首版计划支持 PE、ELF 和原始 BIN 文件。届时，你可以从入口或指定地址开始，在 Qt 界面中查看汇编和控制流图，调整分析步骤（Pass）的顺序并比较中间结果。修改常量或分支目标后，可以重新分析或回到修改前的版本。整个流程无需运行目标程序或编写脚本。

## 查看项目文档

- [总体架构设计说明书 v0.4](docs/architecture.md) 的[分层边界](docs/architecture.md#如何判断一条依赖能否加入)和[目录约定](docs/architecture.md#源码和测试应放在哪里)已确认。沿用 v0.3 已确认的[模块依赖图](docs/architecture.md#模块总览与依赖方向)与接口约定。
- [M1 详细设计说明书 v0.2](docs/m1-design.md) 和 [M1 测试计划 v0.2](docs/m1-test-plan.md) 已确认。可从[设计原则复核](project/development.md#本次如何复核软件设计原则)按问题查找接口和测试。
- [需求分析书 v0.3](docs/requirements.md) 记录已确认的首版范围、使用场景和验收依据。
- 查找各阶段的交付内容、测试输入和预期结果，请查看[里程碑与验收样例](project/roadmap.md)。
- 编写或评审文档时，参考[文档编制标准](project/development.md#文档编制标准)、[设计取舍的记录方式](project/development.md#如何记录影响多个模块的决定)和[需求与验收对照](project/development.md#需求与验收对照)。

## 在 Windows 上构建和测试

准备一台装有 Visual Studio 2022 x64 C++ 工具、Windows SDK 和 CMake 3.24 或更高版本的 Windows 计算机。首次配置需要联网，无需预装 Qt、Python 或额外的包管理器。

在项目根目录打开 PowerShell，运行完整验证。

```powershell
cmake -P cmake/Verify.cmake
```

脚本依次验证 Debug 和 Release，遇到失败就停止。每种配置运行主工程 31 项测试和 5 个独立工程各 1 项测试。另检查两种配置部署的格式适配 DLL 是否一致。覆盖范围见[BIN 加载](docs/m1-test-plan.md#首批实现验证结果)、[模块边界](docs/m1-test-plan.md#模块边界验证结果)、[PE 与 ELF 加载](docs/m1-test-plan.md#结构化加载验证结果)、[单条解码](docs/m1-test-plan.md#单条指令解码验证结果)和[图查询](docs/m1-test-plan.md#图查询验证结果)。

### 查看一条指令的操作数和跳转目标

完整验证后，运行[单独链接解码器的示例](tests/instruction-consumer/main.cpp)。它先解码地址 `0x401022` 的条件跳转，再解码后面的寄存器间接跳转。

```powershell
.\out\build\instruction-consumer\Release\instruction_example.exe
```

```text
conditional target=0x40102a fallthrough=0x401024
indirect target=unknown register=rax
```

第一条指令有两个可能的去向。第二条需要知道 `rax` 的值才能确定目标，解码器只报告寄存器。已知跳转到地址零时，`direct_target` 会保存零。没有直接目标时该字段为空。详情见[单条指令接口](docs/m1-design.md#新增单条解码入口)。

### 查询后继和可达块

完整验证后，运行[图查询示例](tests/graph-consumer/main.cpp)。块 1 的两个分支都到块 2，块 2 跳回自身，块 3 与它们隔离。

```powershell
.\out\build\graph-consumer\Release\graph_example.exe
```

```text
1 -> 2 (taken)
1 -> 2 (not taken)
reachable(1) = 1 2
```

`successors(1)` 保留两条条件边。`reachable(1)` 从起点出发，每个可达块只列一次。示例直接提供块和边，未读取二进制文件。

在外部工程中，用 `set(REFRACT_COMPONENTS Graph)` 选择组件，再用 `add_subdirectory` 引入 Refract，只需链接 `Refract::Graph`。见[独立构建配置](tests/graph-consumer/CMakeLists.txt)和[接口约定](docs/m1-design.md#graph-只验证结构和回答查询)。

### 查看 PE 和 ELF 的入口和映射

运行完整验证后，在项目根目录用[独立检查程序](tests/format-consumer/main.cpp)打开生成的样本。将路径改成自己的文件即可查看其他输入。程序只读文件，不执行其中的代码。

```powershell
$inspect = ".\out\build\format-consumer\Release\inspect_image.exe"
& $inspect .\out\build\windows-x64\tests\fixtures\Release\T01\pe32
& $inspect .\out\build\windows-x64\tests\fixtures\Release\T02\elf64
```

PE32 从入口 `0x401020` 定位到偏移 `0x220`。ELF64 没有入口，`start=none` 表示可以浏览映射后再选址。`backed` 是区间内来自文件的字节数，`memory` 是映射长度。

```text
PE x86 base=0x400000 raw_entry=0x1020 start=0x401020 offset=0x220
  .text address=0x401000 offset=0x200 backed=0x60 memory=0x60
ELF x64 raw_entry=0x0 start=none
  PT_LOAD address=0x401000 offset=0x1000 backed=0x60 memory=0x80
```

检查程序旁须有 `refract_formats.dll`。外部工程在 `add_subdirectory` 前设置 `REFRACT_COMPONENTS` 为 `Loader` 并开启 `REFRACT_BUILD_FORMAT_ADAPTER`。创建可执行目标后调用 `refract_deploy_format_adapter(目标名)`，完整示例见[独立工程配置](tests/format-consumer/CMakeLists.txt)。

### 单独验证主工程

如需查看解码结果，使用 `ctest` 的 `-V` 选项显示详细输出。

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64-release
ctest --preset windows-x64-release -V
cmake --build --preset windows-x64-debug
ctest --preset windows-x64-debug -V
```

[集成测试](tests/integration/toolchain.cpp) 用两种模式解码固定字节 `48 89 D8`，把结果写入 Qt 文本控件并通过 spdlog 输出。32 位模式应得到 `dec eax` 和 `mov eax, ebx`，64 位模式应得到 `mov rax, rbx`。测试仅解码这些字节，不执行它们。

### 检查模块边界

使用 Visual Studio 打开 `out/build/windows-x64/Refract.sln`。`Refract/Foundation` 下有 `refract_image`、`refract_decoder` 和 `refract_graph`，`Refract/Domain` 下有 `refract_loader`。源码按[模块名称](modules/CMakeLists.txt)定位。依赖检查失败时，先对照报错的目标、属性、预期值与实际值，核对[哪些依赖对调用方可见](docs/m1-design.md#哪些依赖对调用方可见)。

配置主工程时自动检查真实目标。构建时单独编译公开头文件。配置后可单独运行六个故意违反规则的测试，确认检查能报出对应的错误。

```powershell
ctest --preset windows-x64-debug -L architecture --no-tests=error
```

### 单独验证 BIN 地址映射

只需要地址映射时，可以在 Visual Studio 2022 的 x64 工具环境下单独构建[加载示例](tests/loader-consumer/main.cpp)。这个工程不下载第三方库。

```powershell
cmake -S tests/loader-consumer -B out/build/loader-consumer -G "Visual Studio 17 2022" -A x64
cmake --build out/build/loader-consumer --config Release
ctest --test-dir out/build/loader-consumer -C Release -V --no-tests=error
```

示例将 `0x200` 字节映射到 `0x400000`。应看到以下两项结果。

```text
T03: 0x400020 -> 0x120 -> 0x400020
T04: 0x400200 -> InvalidStart, previous view retained
```

外部工程在 `add_subdirectory` 前设置 `REFRACT_COMPONENTS`，再链接相应目标。默认仍只引入解码器。目标的选择方式见[最小调用示例](docs/m1-design.md#如何在另一个工程中验证接口)。

| 需要的功能 | 组件与链接目标 | 调用方式 |
| --- | --- | --- |
| 自行提供映射区间 | `Image`、`Refract::Image` | [创建视图](modules/image/include/refract/image.hpp)，查询地址、来源或受限字节片段 |
| 识别 PE、ELF | `Loader`、`Refract::Loader` | 部署格式适配 DLL，调用 `load_file(path)` 或 `load_bytes(bytes)`。用 `Options::start` 指定起点。 |
| 打开 BIN | `Loader`、`Refract::Loader` | [加载文件或内存](modules/loader/include/refract/loader.hpp)，显式选择 `Options::raw_x86()` 或 `Options::raw_x64()`。自动引入 `Image` |
| 只解码字节 | `Decoder`、`Refract::Decoder` | 用 [`decode_one`](modules/decoder/include/refract/instruction.hpp) 读取一条结构化指令，用 [`decode_x86`](modules/decoder/include/refract/decoder.hpp) 连续反汇编。两者都需要 Capstone。 |
| 查询已知的块和边 | `Graph`、`Refract::Graph` | 用 [`Graph::build`](modules/graph/include/refract/graph.hpp) 构图，调用 `successors` 和 `reachable`。无需额外部署 DLL。 |

### 构建目录和依赖

主工程在 `out/build/windows-x64/` 下构建。独立工程分别位于 `out/build/` 下的 `consumer/`、`instruction-consumer/`、`graph-consumer/`、`loader-consumer/` 和 `format-consumer/`。[CMake 依赖配置](cmake/Dependencies.cmake)在首次下载时校验压缩包的 SHA-256，随后复用已解压的包。完整验证共用 `out/packages/`。

| 依赖 | 使用方式 |
| --- | --- |
| [Qt Base 6.12.1](https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6121/qt6_6121_msvc2022_64/qt.qt6.6121.win64_msvc2022_64/) | 官方 MSVC x64 预编译套件同时提供 Debug 和 Release。可在首次配置时用 `-DQt6_ROOT=...` 指定本地套件 |
| [Capstone 5.0.9](https://anaconda.org/conda-forge/libcapstone) | CMake 直接解压 conda-forge 的 Windows x64 二进制包。两种构建共用一个 C 接口 DLL，无需安装 Conda |
| [Boost.Graph 1.88.0](https://www.boost.org/doc/libs/1_88_0/libs/graph/doc/index.html) | `Graph` 私有使用 [conda-forge 的头文件包](https://anaconda.org/conda-forge/libboost-headers)。Debug 和 Release 共用头文件。许可证为 [Boost Software License 1.0](https://www.boost.org/LICENSE_1_0.txt)。 |
| [LIEF 1.0.0](https://github.com/lief-project/LIEF/releases/tag/1.0.0) | [格式适配器](cmake/FormatAdapter.cmake)链接 win64 包中的静态库。主工程选择 `Loader` 时默认构建，外部工程按需开启。只需 BIN 时可设置 `-DREFRACT_BUILD_FORMAT_ADAPTER=OFF`。 |
| [spdlog 1.17.0](https://github.com/gabime/spdlog) | 仅提取头文件和许可证。头文件随引用它们的代码编译，不单独构建日志库 |

## 在另一个工程中使用解码模块

[连续解码](modules/decoder/include/refract/decoder.hpp)与[单条解码](modules/decoder/include/refract/instruction.hpp)均使用 C++17。作为子工程时，Refract 默认只引入解码所需的 Capstone。

1. 在调用工程的 `CMakeLists.txt` 中用 `add_subdirectory` 引用 Refract 根目录。
2. 将目标链接到 `Refract::Decoder`。
3. 参照[独立调用工程](tests/consumer/CMakeLists.txt)，将运行需要的 DLL 复制到程序目录。

传入连续字节容器或指针和长度时，接口只读访问这些字节。调用期间请保持源数据有效。返回结果拥有自己的指令文本。

在 Refract 根目录下运行示例，验证独立调用工程能否通过 `decoder_consumer` 测试。

```powershell
cmake -S tests/consumer -B out/build/consumer `
    -G "Visual Studio 17 2022" -A x64 `
    "-DREFRACT_PACKAGES_DIR:PATH=$PWD/out/packages"
cmake --build out/build/consumer --config Release
ctest --test-dir out/build/consumer -C Release --output-on-failure
```
