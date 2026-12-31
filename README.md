# Refract

Refract 是面向 Windows 的交互式二进制**静态分析**项目，重点研究反混淆与虚拟化代码的语义恢复。

首版计划在 Windows 上打开 **PE、ELF 和原始 BIN**，先分析 x86、x64。用户从文件入口或指定地址开始，在 Qt 界面里查看汇编与控制流图，调整分析步骤（Pass）的顺序，逐步比较结果。可修改常量和分支目标，重新分析并回到修改前的版本。整个流程无需运行目标程序或编写脚本。

## 接手项目

先读 [AGENTS.md](AGENTS.md) 了解协作约定，再看[项目交接页](docs/status.md)确认已完成的工作和下一步。不会自动加载项目指引的工具，可以直接要求它阅读这两个文件。

## 设计文档

- [需求分析书 v0.2](docs/requirements.md) 记录三项已确认的取舍、首版范围、操作示例及验收条件。另有[可批注的 Word 版](docs/Refract-Requirements-v0.2.docx)。
- [开发流程与需求追踪](docs/development.md) 说明每个阶段先写什么、如何验证和处理需求变更。
- [分析与编辑模型](docs/architecture.md) 说明如何处理手工修改、Pass 依赖和历史版本。
- [分析方案、规则和插件](docs/profiles.md) 说明如何切换目标方案、自动分析并保留可比较的历史。
- [平台语义与自动命名](docs/semantics.md) 说明类型、字段、行为和静态库签名怎样共同解释一段代码。
- [里程碑与验收样例](docs/roadmap.md) 定义首个可交互版本及后续阶段的验证方法。

## 在 Windows 上复现 M0

安装 Visual Studio 2022 的 x64 C++ 工具、Windows SDK 和 CMake 3.24 或更新版本。首次配置需要联网，不用预装 Qt、Python 或额外的包管理器。

在项目根目录执行以下命令，依次构建和测试主工程、独立调用工程的 Debug 与 Release，任一步失败即停止。

```powershell
cmake -P cmake/Verify.cmake
```

仅验证主工程时可分步运行。

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64-release
ctest --preset windows-x64-release -V
cmake --build --preset windows-x64-debug
ctest --preset windows-x64-debug -V
```

主工程和独立调用工程各自在 `out/build/windows-x64/` 和 `out/build/consumer/` 下构建。[CMake 依赖配置](cmake/Dependencies.cmake) 校验压缩包的 SHA-256，首次解压后复用 `out/packages/`。两种构建只生成本工程的库和测试程序。

| 依赖 | 使用方式 |
| --- | --- |
| [Qt Base 6.12.1](https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6121/qt6_6121_msvc2022_64/qt.qt6.6121.win64_msvc2022_64/) | 官方 MSVC x64 预编译套件同时提供 Debug 和 Release。可在首次配置时用 `-DQt6_ROOT=...` 指定本地套件 |
| [Capstone 5.0.9](https://anaconda.org/conda-forge/libcapstone) | CMake 直接解压 conda-forge 的 Windows x64 二进制包。两种构建共用一个 C 接口 DLL，无需安装 Conda |
| [spdlog 1.17.0](https://github.com/gabime/spdlog) | 仅提取头文件和许可证。头文件随引用它们的代码编译，不单独构建日志库 |

[集成测试](tests/toolchain.cpp) 用两种模式解码固定字节 `48 89 D8`，把结果写入 Qt 文本控件并通过 spdlog 输出。32 位模式应得到 `dec eax` 和 `mov eax, ebx`，64 位模式应得到 `mov rax, rbx`。测试仅解码这些字节，不执行它们。

## 在另一个工程中使用解码模块

通过 `add_subdirectory` 引用 Refract 根目录，链接 `Refract::Decoder`。作为子工程时默认只引入解码所需的 Capstone。[公开接口](modules/decoder/include/refract/decoder.hpp) 最低要求 C++17。输入使用只读字节视图，支持连续字节容器及“指针和长度”，不复制输入。调用期间由调用方保管源数据，返回结果拥有自己的指令文本。参考[独立工程](tests/consumer/CMakeLists.txt)将运行需要的 DLL 复制到程序目录。

```powershell
cmake -S tests/consumer -B out/build/consumer -G "Visual Studio 17 2022" -A x64 "-DREFRACT_PACKAGES_DIR:PATH=$PWD/out/packages"
cmake --build out/build/consumer --config Release
ctest --test-dir out/build/consumer -C Release --output-on-failure
```
