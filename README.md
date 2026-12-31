# Refract

Refract 是面向 Windows 的交互式二进制静态分析平台，重点研究反混淆与虚拟化代码的语义恢复。

**当前可以构建并测试 x86 和 x64 指令解码模块。** 这项工作属于第一个里程碑（M0）。文件加载器和桌面浏览功能尚未实现。

首版计划支持 PE、ELF 和原始 BIN 文件。届时，你可以从入口或指定地址开始，在 Qt 界面中查看汇编和控制流图，调整分析步骤（Pass）的顺序并比较中间结果。修改常量或分支目标后，可以重新分析或回到修改前的版本。整个流程无需运行目标程序或编写脚本。

## 查看项目文档

- 当前评审 [M1 详细设计说明书 v0.1](docs/m1-design.md) 和 [M1 测试计划 v0.1](docs/m1-test-plan.md)。先看[接口的兼容范围](docs/m1-design.md#更换实现时调用方能保持什么不变)，再看[如何验证替换](docs/m1-test-plan.md#验证模块替换和独立复用)。
- [总体架构设计说明书 v0.2](docs/architecture.md) 的模块划分和依赖关系已确认。可查看[模块依赖总图](docs/architecture.md#模块总览与依赖方向)和 [M1 的七个节点](docs/architecture.md#打开文件和浏览函数需要哪些模块)。
- [需求分析书 v0.3](docs/requirements.md) 记录已确认的首版范围、使用场景和验收依据。
- 查找各阶段的交付内容、测试输入和预期结果，请查看[里程碑与验收样例](project/roadmap.md)。
- 编写或评审文档时，参考[文档编制标准](project/development.md#文档编制标准)和[需求与验收对照](project/development.md#需求与验收对照)。

## 在 Windows 上构建和测试

准备一台装有 Visual Studio 2022 x64 C++ 工具、Windows SDK 和 CMake 3.24 或更高版本的 Windows 计算机。首次配置需要联网，无需预装 Qt、Python 或额外的包管理器。

在项目根目录打开 PowerShell，运行完整验证。

```powershell
cmake -P cmake/Verify.cmake
```

脚本依次验证 Debug 和 Release 配置，遇到失败就停止。成功时，主工程的 `toolchain` 和独立调用工程的 `decoder_consumer` 在两种配置下均显示 `Passed`。

### 单独验证主工程

如需查看解码结果，使用 `ctest` 的 `-V` 选项显示详细输出。

```powershell
cmake --preset windows-x64
cmake --build --preset windows-x64-release
ctest --preset windows-x64-release -V
cmake --build --preset windows-x64-debug
ctest --preset windows-x64-debug -V
```

[集成测试](tests/toolchain.cpp) 用两种模式解码固定字节 `48 89 D8`，把结果写入 Qt 文本控件并通过 spdlog 输出。32 位模式应得到 `dec eax` 和 `mov eax, ebx`，64 位模式应得到 `mov rax, rbx`。测试仅解码这些字节，不执行它们。

### 构建目录和依赖

主工程在 `out/build/windows-x64/` 下构建，独立调用工程在 `out/build/consumer/` 下构建。[CMake 依赖配置](cmake/Dependencies.cmake) 校验压缩包的 SHA-256，首次解压后复用 `out/packages/`。

| 依赖 | 使用方式 |
| --- | --- |
| [Qt Base 6.12.1](https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6121/qt6_6121_msvc2022_64/qt.qt6.6121.win64_msvc2022_64/) | 官方 MSVC x64 预编译套件同时提供 Debug 和 Release。可在首次配置时用 `-DQt6_ROOT=...` 指定本地套件 |
| [Capstone 5.0.9](https://anaconda.org/conda-forge/libcapstone) | CMake 直接解压 conda-forge 的 Windows x64 二进制包。两种构建共用一个 C 接口 DLL，无需安装 Conda |
| [spdlog 1.17.0](https://github.com/gabime/spdlog) | 仅提取头文件和许可证。头文件随引用它们的代码编译，不单独构建日志库 |

## 在另一个工程中使用解码模块

[解码接口](modules/decoder/include/refract/decoder.hpp) 最低要求 C++17。作为子工程时，Refract 默认只引入解码所需的 Capstone。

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
