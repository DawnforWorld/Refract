# Refract 项目交接

这里记录当前阶段。长期约定见 [AGENTS.md](../AGENTS.md)，历史变更看 Git。开始时先核对当前分支和工作区。用户本次明确指定的任务优先。

## 当前阶段

**M1 已完成只读地址视图和显式 BIN 加载，已补充三个模块的依赖检查。** [需求 v0.3](../docs/requirements.md)、[总体架构 v0.3](https://github.com/DawnforWorld/Refract/blob/8c0dca9ee34a05dd6592cf60a1bdb58d44199ca3/docs/architecture.md)、[M1 详细设计 v0.2](../docs/m1-design.md)和[M1 测试计划 v0.2](../docs/m1-test-plan.md)已确认，评审基线为 `8c0dca9`。

| 状态 | 内容与依据 |
| --- | --- |
| 已验证 | M0 解码与构建。M1 已提供 `Refract::Image` 和 `Refract::Loader`，支持只读 BIN 文件及字节、双向定位、错误诊断、保留视图与片段。[实测记录](../docs/m1-test-plan.md#首批实现验证结果) |
| 评审中 | [架构 v0.4 的分层与目录约定](../docs/architecture.md#如何判断一条依赖能否加入)保留原模块图和接口。项目组织和文档变更按[决策记录方法](../project/development.md#如何记录影响多个模块的决定)交代依据、代价和验证，勿把实施结果当作用户确认。 |
| 待实现 | PE、ELF 结构化加载、结构化解码、函数、图、会话和桌面界面。后续增加自研 IR、Pass 编排、快照与方案切换 |
| 后续可选 | 调试器、模拟执行、运行记录、Python 自动化。首版静态分析不依赖这些功能 |

## 用户要求继续时的下一步

按[详细设计](../docs/m1-design.md#哪些工作交给开源库)把 PE 和 ELF 的结构化加载接入 `Loader`。保留显式 BIN 路径，不把格式解析器带入 `Image`、`Decoder`。

1. 由 CMake 校验 LIEF 的预编译包，创建私有 Release、`/MT` 适配 DLL，验证两种调用方、版本与容量检查、适配器缺失时仍能使用 BIN。
2. 按 T01、T02 实现格式识别、记录校验、映射和入口。补齐 T04 的异常文件与解析替换测试。沿用 `Image::create`、`check_start` 和已公开的加载入口。
3. 补充结构化解码、函数和图、会话与界面，保留 `decode_x86`。按 T05 和 R1 核对路径、联动与被调函数。

每步交付对应自动化用例、独立调用验证和实际结果。先前的临时试验不能代替工程内的可重复测试。

## 最近验证与交接方法

M1 前期独立试验通过。CMake 校验并提取 LIEF 1.0.0 win64 SDK，使用 Release、`/MT` 私有适配 DLL，Debug 与 Release 调用方读取 4 个自建 PE、ELF 输入的元数据一致。无节表 ELF 有提示。见[范围与限制](../docs/m1-test-plan.md#本次试验记录)。尚未将 LIEF 接入正式构建。

`40344ad` 运行 `cmake -P cmake/Verify.cmake`，Debug 和 Release 各通过主工程 9 项和独立调用 2 项测试。三个公开头分别编译通过，已核对编译器读取记录、全新目录的按需构建及关闭测试时的错误诊断。见[边界实测](../docs/m1-test-plan.md#模块边界验证结果)。T03、T04 只完成部分模块检查，T01、T02、T05 与七节点检查待验。

交接时直接更新上述状态和下一步，写明实际通过或失败的检查、阻塞原因及复现方法。保留仍待解决的事项，不要复制整段聊天记录。
