# Refract

Refract 是面向 Windows 的交互式二进制分析项目，重点研究反混淆与虚拟化代码的语义恢复。目标是让分析者能在同一函数上调整 Pass 顺序、修改中间表示或控制流，逐步查看结果，回到任意一次实验的起点。

**当前进度为 M0 工具链验证。** 仓库包含需求、架构提案、验收计划和一个不显示窗口的集成测试。桌面应用、图算法与自研 IR 尚未实现。

## 设计文档

- [需求与可行性](docs/requirements.md) 区分已确定的目标、工程选型和研究风险。
- [分析与编辑模型](docs/architecture.md) 说明如何处理手工修改、Pass 依赖和历史版本。
- [分析方案、规则和插件](docs/profiles.md) 说明如何切换目标方案、自动分析并保留可比较的历史。
- [平台语义与自动命名](docs/semantics.md) 说明类型、字段、行为和静态库签名怎样共同解释一段代码。
- [里程碑与验收样例](docs/roadmap.md) 定义首个可交互版本及后续阶段的验证方法。

## 在 Windows 上复现 M0

使用 Visual Studio 2022 的 x64 C++ 工具、CMake 3.24 或更新版本、vcpkg 和 Qt 6 的 MSVC x64 套件。将环境变量 `VCPKG_ROOT` 指向 vcpkg 根目录，`QTDIR` 指向含有 `lib/cmake/Qt6` 的套件目录。CMake 配置时会按 [vcpkg 清单](vcpkg.json) 安装 Capstone 和 spdlog。

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake" "-DCMAKE_PREFIX_PATH=$env:QTDIR"
cmake --build build --config Release
ctest --test-dir build -C Release -V
```

[集成测试](tests/toolchain.cpp) 用两种模式解码固定字节 `48 89 D8`，把结果写入 Qt 文本控件并通过 spdlog 输出。32 位模式应得到 `dec eax` 和 `mov eax, ebx`，64 位模式应得到 `mov rax, rbx`。测试仅解码这些字节，不执行它们。
