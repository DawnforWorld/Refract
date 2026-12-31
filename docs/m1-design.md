# Refract M1 详细设计说明书

**v0.2 设计已确认**　M1 计划在 Windows 上只读打开可移植可执行文件（PE）、可执行与可链接格式文件（ELF）或原始二进制文件（BIN）。你可以从入口或手选地址查看单个函数的汇编和控制流图（CFG）。样本只作为数据读取。

本次修订让预览与正式打开共用映射检查，说明更换解析库、解码器和图实现时怎样保持调用方不变，并明确取消、失败和结果晚到时界面显示哪一份数据。[评审稿](https://github.com/DawnforWorld/Refract/tree/8c0dca9ee34a05dd6592cf60a1bdb58d44199ca3/docs)中的接口、源码兼容范围和 LIEF 接入方式已确认，实测情况见[测试计划](m1-test-plan.md)。

## 更换实现时，调用方能保持什么不变

建议把**调用方式和可观察的行为**一起写进接口约定。换掉文件解析库后，调用方仍然用同一份代码打开文件。对同一个有效输入，入口、地址、文件偏移和代码块应当一致。文件损坏时，错误类别和旧工程是否保留也要一致。

| 评审重点 | 建议采用的约定 | 对使用者的影响 |
| --- | --- | --- |
| 接口稳定到哪一层 | 保留公开头文件、目标名、调用方式和行为。更换实现后重新构建调用方。 | 现有源码可沿用。M1 不承诺把任意新版动态库放到旧程序旁就能运行。 |
| 哪些实现可替换 | 格式解析和解码在模块内部选择实现。图算法在构建时选择。 | 替换只影响适配、构建和部署。调用方继续使用函数、值和只读结果。 |
| 哪些结果允许不同 | 地址、字节、指令类别、分支及错误原因按语义核对。 | 允许显示空格、耗时和内部编号不同。程序不能靠解析汇编文本来判断跳转。 |

### 已确定的边界

[总体架构](architecture.md#打开文件和浏览函数需要哪些模块)沿用已确认的七个节点和依赖。R1 要求保留调用关系，选中已知目标后单独打开被调函数。[需求分析书](requirements.md#打开文件并定位代码)中的 D1、L1 至 L4、F1、F2 的汇编与图联动，以及 Q1、Q2、Q5 是本阶段的依据。

[Loader](../modules/loader/include/refract/loader.hpp) 已支持 PE、ELF 与 BIN，三种输入共用 [Image](../modules/image/include/refract/image.hpp) 的地址视图。`Decoder` 已提供连续反汇编和[单条结构化指令](#新增单条解码入口)。[图查询](#graph-只验证结构和回答查询)支持对已有的块和边构图。函数分析、会话和桌面界面仍待实现。实测范围见[文件加载](m1-test-plan.md#结构化加载验证结果)、[单条解码](m1-test-plan.md#单条指令解码验证结果)与[图查询](m1-test-plan.md#图查询验证结果)。

### 推荐的第一项替换试验

用固定的指令记录替换真实解码器，让它输出不同格式的汇编文本。若同一函数的代码块、分支目标或选中位置跟着改变，就说明上层仍在依赖某个解码器的显示习惯。这个问题应在接入第二款解码库前解决。

## 七个节点怎样完成一次分析

桌面程序只向会话提交请求。会话先委托加载器准备候选输入，再把只读视图交给函数分析。只有当前请求的结果可以成为供界面回看的快照。

```mermaid
flowchart TB
    File["PE 和 ELF 元数据"] --> Image["地址视图校验映射"]
    Raw["BIN 手动参数"] --> Image
    Image --> Function["函数分析、解码和构图"]
    Pick["入口或手选地址"] --> Function
    Function --> Publish["会话发布快照"]
    Publish --> Assembly["汇编视图"]
    Publish --> Blocks["控制流图视图"]
```

图 1　箭头表示输入和结果的传递。函数分析负责调用解码和构图，两者之间没有构建依赖。

| 节点 | 模块间的直接依赖 | 对外提供的结果 |
| --- | --- | --- |
| `Desktop` | `Session` | 选址、汇编、图、诊断和当前选择 |
| `Session` | `Loader`、`Function` | 请求标识、进度、快照和查询结果 |
| `Loader` | `Image` | 格式、指令模式、映射、可选入口和提示 |
| `Image` | 无 | 只读字节、地址来源和可读范围 |
| `Function` | `Image`、`Decoder`、`Graph` | 指令、代码块、边、调用及未解析出口 |
| `Decoder` | 无 | 原有汇编接口及新增的结构化指令 |
| `Graph` | 无 | 带条件的有向图和可达性查询 |

库目标沿用 `Refract::` 前缀，位于 `modules/<模块小写名>/`。公开头文件放在 `include/refract/`，实现和第三方适配器放在 `src/`。`Desktop` 是 `apps/desktop/` 下的可执行程序。“无”指不依赖其他 Refract 模块。

### 哪些依赖对调用方可见

- `Loader` 返回 `Image`，`Function` 接收 `Image`。两条边用 CMake 的 `PUBLIC`，让调用方获得声明所需的头文件。`Loader` 不调用解码器，`Function` 不判断文件格式。
- 其余五条内部边用 `PRIVATE`。`Function` 对外只提供函数结果查询，解码对象和图实现藏在内部。`Session` 通过加载结果查询映射，通过函数结果查询指令与边，公开头文件只声明会话自己的请求、事件和只读查询类型。
- `Desktop` 只链接 `Session` 和界面所需的库。核心公开头文件不引入 Qt、LIEF、Capstone、Boost 或 spdlog。静态库的最终链接和动态库的部署仍需核对[实际构建清单](m1-test-plan.md#验证实际构建和分发边界)。

## 哪些工作交给开源库

优先复用成熟库。文件加载器内部保留 PE、ELF 两个转换入口，共用 LIEF。原始字节没有格式头，直接按用户参数交给地址视图。平台统一负责地址含义、错误处理和结果版本。

| 能力 | 首选实现 | 自己保留的职责 |
| --- | --- | --- |
| PE 和 ELF | [LIEF 的 PE 解析器](https://lief.re/doc/stable/formats/pe/index.html)和 [ELF 解析器](https://lief.re/doc/stable/formats/elf/index.html) | 将文件头、节和段转换成映射，独立检查原始范围与入口 |
| x86 和 x64 | 继续使用 [Capstone](https://www.capstone-engine.org/) | 统一指令分类、目标地址、停止原因和原始字节来源 |
| 有向图 | [Boost.Graph 1.88.0](https://www.boost.org/doc/libs/1_88_0/libs/graph/doc/index.html) | `Graph` 验证块和边，保证查询结果顺序一致。`Function` 解释边标签、调用关系和未解析出口。 |
| 界面和日志 | Qt 6 Widgets、spdlog | 管理界面选择和会话诊断，关闭日志后仍可查错误 |

PE 的备选是 [pe-parse](https://github.com/trailofbits/pe-parse)，ELF 的备选是 [ELFIO](https://github.com/serge1/ELFIO)。分开采用两款库需要维护两套依赖和适配测试。现有两种格式共用 LIEF，保留各自的记录转换入口。若某种格式不能通过验收，可以单独替换该入口。

### 让两种构建使用同一份预编译库

1. 由 CMake 固定下载 [LIEF 1.0.0 的 win64 包](https://github.com/lief-project/LIEF/releases/tag/1.0.0)，按[测试计划中的摘要](m1-test-plan.md#验证第三方库接入)校验。按[官方接入说明](https://lief.re/doc/stable/installation.html)选择静态库目标 `LIEF::LIEF`。分发时核对[许可证](https://github.com/lief-project/LIEF/blob/1.0.0/LICENSE)和包内第三方声明。
2. 该静态库使用 Release 的 `/MT`。由加载器私有的适配 DLL 以匹配配置链接。主工程保留自己的 Debug 和 Release 设置。两者部署同一份适配 DLL，代价是多一个文件，调试库内部也受限。
3. 跨 DLL 只传指针、长度、定宽整数和调用方提供的记录区。谁分配谁释放。适配层在返回前销毁 LIEF 对象并捕获异常，避免[跨运行库传递对象](https://learn.microsoft.com/en-us/cpp/c-runtime-library/potential-errors-passing-crt-objects-across-dll-boundaries?view=msvc-170)。

[适配器构建配置](../modules/loader/src/adapters/lief/CMakeLists.txt)在独立构建目录中链接 LIEF。每个构建目录只产生一份 Release 适配 DLL，供 Debug 和 Release 调用方使用。`Decoder`、`Image` 或 `Graph` 独立使用时无需下载或部署 LIEF。

```cmake
find_package(LIEF 1.0.0 EXACT CONFIG REQUIRED COMPONENTS STATIC NO_DEFAULT_PATH)
target_link_libraries(refract_formats PRIVATE LIEF::LIEF)
set_property(TARGET refract_formats PROPERTY
    MSVC_RUNTIME_LIBRARY MultiThreaded)
```

## 如何保持接口可替换

公开入口使用 C++17。调用方需要的是稳定的输入、结果和错误。一次操作可用一个函数表达时，直接传函数。需要隐藏资源时，用只读句柄。M1 不增加通用插件框架、全局注册表或每个模块各一套基类。

### 统一结果和生命周期

下文的 `Result<T>` 是各模块的结果类型简写。内部可用 `std::variant` 保存成功值或本模块错误。先以 `ok()` 判断，再用 `value()` 或 `error()` 读取对应分支。返回的引用只在结果对象存活且未被移动或赋值时有效。跨任务保留内容时复制值或持有只读句柄。

| 返回内容 | 必须稳定的含义 | 谁负责保管 |
| --- | --- | --- |
| 成功值 | 空列表代表查询成功但没有候选。空入口和地址零是两种状态。 | 调用方拥有返回值。视图和快照句柄可复制，共享不可变数据。 |
| 局部结果 | 已确定的指令和路径可用，另附停止位置、原因和未解析出口。 | 函数结果持有指令、来源和诊断，不借用解码器缓冲区。 |
| 失败 | 提供阶段、稳定错误码、可选位置或字段、可恢复范围和说明。 | 上层保留原因并补充上下文。界面根据错误码处理，不匹配日志文本。 |

新接口返回可预期的输入错误和后端失败。跨模块转换时保留首个错误的阶段、码和位置。会话在任务边界捕获未处理异常并报告失败，界面无需捕获第三方异常。原有 `decode_x86` 保留异常语义。

### 实现在哪里替换

| 位置 | 生产路径 | 测试怎样走同一条路径 |
| --- | --- | --- |
| `Loader` 的格式解析 | 私有 `load_with` 接收解析函数。输入只读字节和格式，输出原始头记录或错误。 | 传入固定记录或缺项。识别、范围检查、入口处理仍用正式代码。 |
| `Function` 的指令发现 | 私有 `analyze_with` 接收单条解码函数，默认传 `decode_one`。 | 传入能按地址返回记录或故障的函数，沿用正式的发现、划块和构图。 |
| `Graph` 的存储和算法 | 生产目标用 Boost.Graph 实现 `graph.hpp`。 | 测试构建只替换实现源文件。同一调用方分别链接两版，每个程序只含一种实现。 |
| `Session` 的任务完成顺序 | 工作任务交回候选，发布规则独立于调度方式。 | 在提交候选前用测试同步点暂停，再按指定顺序放行。 |

以下示例位于 `modules/function/src/` 内部。生产入口传入默认实现，测试可传入捕获固定表和计数器的函数对象。

```cpp
using DecodeOne = std::function<StepResult(
    ByteView, X86Mode, std::uint64_t)>;

Result<FunctionResult> analyze_with(
    const image::Image& view, image::Address start,
    const AnalysisOptions& options, const DecodeOne& decode);
```

`analyze_with` 和 `load_with` 同步执行，只在调用期间借用函数及输入。每个测试独立传入替身，互不改动默认后端。替身不进入公开头文件，也不能跳过结果校验。

### 更换实现的步骤

1. 在对应模块内部实现新的解析、解码或图操作。由构建配置或测试工厂选择实现，公开头文件不引用第三方类型。
2. 保留原调用方源码。使用相同样本和独立预期运行两版，按[替换测试](m1-test-plan.md#验证模块替换和独立复用)逐项比较。缺少能力时给出明确诊断。
3. 需要改变既有行为时，增加新入口并提供迁移示例，标明兼容范围和旧接口退役条件。应用程序二进制接口（ABI）兼容性单独评审，M1 按源码兼容和重新构建验收。

## Image 怎样定位并读取字节

`image.hpp` 区分分析地址 `Address` 与文件偏移 `FileOffset`。两者均显式构造，以字节为单位，使用无符号 64 位值。每个视图绑定输入标识、映射版本和指令模式 `image::Mode`。x86 的地址上限为 `0xFFFFFFFF`，x64 为 `0xFFFFFFFFFFFFFFFF`。位宽由模式推导，调用方不能再传一份独立位宽。

| 入口 | 输入与成功结果 | 边界行为 |
| --- | --- | --- |
| `Image::create` | 接收转移所有权的输入、指令模式和区间清单，返回只读视图 | 范围不合法时返回字段和原因，禁止发布一半的映射 |
| `check_start` | 输入分析地址，确认该处有唯一的文件字节 | 未映射、补零或冲突返回 `InvalidStart` 及原因。加载和直接分析共用此检查。 |
| `locate` | 输入分析地址，返回文件偏移、补零、未映射或冲突，以及来源和连续长度 | 仅文件字节具有偏移。连续长度截至下一处来源变化 |
| `addresses` | 输入有效文件偏移，按地址和区间编号返回全部映射 | 未映射时返回空列表。文件外偏移返回 `OutOfRange` |
| `read` | 输入地址和最大长度，返回带来源的只读片段和实际长度 | 只读到当前连续区间末尾。补零片段按长度描述。未映射或冲突返回错误 |

### 校验区间后再换算

1. 每个区间记录地址 `A`、内存长度 `M`、文件偏移 `O`、文件长度 `F` 和来源。先验证 `0 ≤ F ≤ M`。如有文件内容，确保偏移没有越过文件末尾，再比较 `F` 与输入文件总长度减去偏移后的差值。
2. 对非空区间，先检查 `A` 未超过模式上限，再比较 `M − 1` 与上限减去 `A` 的差。这样，最后一个字节可以恰好位于最大地址。
3. 对地址 `X ≥ A`，令 `d = X − A`。当 `d < F` 时偏移为 `O + d`。当 `F ≤ d < M` 时表示补零。其余地址不属于该区间。

相同地址对应同一文件偏移时保留所有来源。不同偏移或文件与补零同时命中时，`locate` 报告 `Conflict`，即使字节相同也不任选一个。`addresses` 仍列出原始映射候选。`read` 在来源变化处停止，调用方可逐段续读。计算下一地址前检查是否已到模式上限，禁止回绕到零。

文件片段持有底层数据的只读引用，调用方释放视图后仍可读。解码器仅在一次调用中借用片段。修改映射创建新视图，旧快照仍使用原版本。

## Loader 怎样把文件变成地址视图

`loader.hpp` 提供 `load_file(path, options)` 和 `load_bytes(bytes, options)`。前者只读取得一份输入，后者接收按值传入的字节数组。两者使用相同的识别和校验路径，返回 `Result<LoadedImage>`。

`LoadedImage` 保存视图、格式、原始入口字段、可选分析起点、节或段摘要和提示。模式与位宽从视图查询。加载结果提供只读映射查询，转交视图处理。传给第三方的字节与用于映射的内容一致，禁止再次按文件名读取。

### 根据格式构造映射

| 输入 | 取哪些信息 | M1 如何使用 |
| --- | --- | --- |
| [PE 文件](https://learn.microsoft.com/en-us/windows/win32/debug/pe-format) | 校验签名、机器类型、可选头、节表和原始范围。读取映像基址、入口相对地址和节记录。 | 节起点为基址加节相对地址。按虚拟长度映射，原始数据较长时排除尾部填充，较短时补零。 |
| [ELF 文件头](https://gabi.xinuos.com/elf/02-eheader.html)与[程序头](https://gabi.xinuos.com/elf/07-pheader.html) | 校验类别、字节序、机器和程序头表。处理可执行文件和共享对象的 `PT_LOAD` 段。 | 使用 `p_vaddr`、`p_offset`、`p_filesz` 和 `p_memsz`，无需节表。文件长度大于内存长度时报错。 |
| BIN | 要求显式选择 x86 或 x64。预览文件起点、长度、基址和分析起点。 | 默认映射全文件，偏移、基址和起点均为零。预览创建候选视图，确认后才发布。 |

校验表项总长时先检查起点和单项大小，再用剩余空间除以单项大小核对数量。加基址前先检查剩余地址空间。PE 原始范围按声明的完整长度检查，不能通过裁掉填充掩盖截断。虚拟长度为零而原始长度非零时，保留节摘要并提示，不自动当作代码。

### 入口与错误的区别

PE 的入口相对地址和 ELF 的 `e_entry` 为零时均视为没有入口。`Loader` 将非零入口换算为分析地址，调用 `Image::check_start`。入口不可定位时保留视图并提示选址。用户显式指定的起点优先，同一检查失败时拒绝请求。BIN 的零起点按普通地址检查。

`Loader` 只计算一次 BIN 默认参数。`Session` 通过 `raw_defaults` 提供给界面。预览和独立调用都走 `load_file` 或 `load_bytes`，确认预览时复用候选。界面只显示返回的起止地址、偏移和诊断，不自行换算。

第三方返回对象后仍要检查必需字段和记录数量。识别失败不能自动转为 BIN，用户可明确选择**作为原始二进制打开**。

## 加载失败时返回什么

加载器先检查读取结果，再判断格式和架构，随后验证区间，最后检查用户指定的分析起点。错误记录包含阶段、错误码、输入标识和已知的文件偏移、分析地址或字段名。缺失的位置保持空值，不能用零代替。

| 错误码 | 触发条件 | 调用方如何处理 |
| --- | --- | --- |
| `ReadFailed`、`EmptyInput` | 文件无法读取，或输入长度为零 | 显示读取原因或空文件提示，允许重新选择 |
| `UnknownFormat` | 自动识别没有找到受支持的格式 | 显示手动打开 BIN 的选项，等待用户操作 |
| `MalformedHeader` | 已识别的格式缺少必需字段，表被截断，或声明的记录与实际读取数量不符 | 指出表名、偏移或缺少的字段。可选的 ELF 节表缺失不属于此错误。 |
| `UnsupportedArch` | 机器类型、字节序或位宽不受支持 | 展示原值，禁止改用其他解码模式 |
| `ModeRequired` | BIN 未指定模式 | 提示选择 x86 或 x64，禁止自动推断 |
| `OutOfRange`、`InvalidMapping` | 文件范围越界、手动长度为零或 ELF 文件段长于内存段 | 指出范围或冲突字段。允许修改手动参数后重新预览。 |
| `AddressOverflow`、`InvalidStart` | 超出模式位宽，或指定起点没有唯一可读的文件字节 | 分别定位地址计算和起点字段 |
| `BackendFailure`、`LimitReached` | 适配器不可用，或任务超出给定的资源限额 | 与格式错误分开显示。保留原工程，明确失败阶段。 |

### 加载器和适配器怎样交接

适配器只接收当前输入字节和格式。第一次查询返回记录数，调用方检查数量及分配范围，准备记录区。第二次填入文件头摘要和各节或段的原始数值。结构携带版本和长度，容量不足时不接收部分记录。

先核对两次调用的版本、容量和记录数。协议不一致或适配 DLL 缺失时返回 `BackendFailure`。交接成功后，若记录与文件声明不符，返回 `MalformedHeader`。原始数据越界仍按 `OutOfRange` 报告。只在解析 PE 或 ELF 时加载适配器，BIN 无需调用它。

[头部检查](../modules/loader/src/headers.cpp)先按内容判断机器、位宽和表边界。[私有适配器](../modules/loader/src/adapters/lief/adapter.cpp)将 PE 的全部节或 ELF 的全部程序头写入[定长记录](../modules/loader/src/adapters/format_api.hpp)。[映射转换](../modules/loader/src/structured.cpp)先核对记录数，再筛出 `PT_LOAD`。若先过滤，一个合法的非加载段也会造成数量不符。`records[i].table_index` 保留原表序号，`view.regions()[i]` 给出同一映射的范围。

[加载器客户端](../modules/loader/src/adapters/format_client.cpp)只按宿主可执行文件所在目录的绝对路径[加载 `refract_formats.dll`](https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-loadlibraryexw)，依赖项限定为系统目录。这样移动样本或改变工作目录都不会改变解析器位置。适配器只在结构化加载期间使用。两次解析的代价是额外的时间和临时内存。如果大文件测量表明这里成为瓶颈，再比较由 DLL 保留解析句柄的方案，重验并发、异常释放与缺少 DLL 的行为。

## Decoder 怎样保留旧接口并提供结构化指令

保留 `decoder.hpp`、`Refract::Decoder` 和 `decode_x86`。旧调用方仍可一次解码一段连续字节。为函数分析另设单条指令入口，避免它从汇编字符串猜测目标地址。

```cpp
// 现有调用示例
#include <refract/decoder.hpp>
#include <array>

std::array<std::uint8_t, 3> bytes{0x90, 0xC3, 0x0F};
auto decoded = refract::decode_x86(
    bytes, refract::X86Mode::x64, 0x401020);
```

旧接口返回两条指令，`bytes_consumed` 为 2。空视图返回空结果。非空的空指针输入抛出 `std::invalid_argument`，后端故障抛出 `std::runtime_error`。以[现有独立调用方](../tests/consumer/main.cpp)检查兼容性。

### 新增单条解码入口

[`instruction.hpp`](../modules/decoder/include/refract/instruction.hpp) 的 `refract::decode_one` 只解码第一条指令。调用方传入字节、`X86Mode` 和这条指令的分析地址。解码模块无需包含 `image.hpp`。示例见[只链接解码器的独立工程](../tests/instruction-consumer/main.cpp)。

```cpp
StepResult decode_one(ByteView bytes, X86Mode mode,
                      std::uint64_t address);
```

| 输出 | 必须提供的内容 | 下游如何使用 |
| --- | --- | --- |
| 成功 | 地址、正长度、原始字节、汇编文本、指令类别和结构化操作数 | 校验长度未超过输入。记录寄存器、立即数或内存操作数及已知位宽。 |
| 控制转移 | 顺序、条件、无条件、调用、返回或未知。提供可选的直接目标和能否顺序继续。 | 直接目标使用分析地址。未知目标保持空值。地址零可表示有效目标。 |
| 无法解码 | 停止地址及 `Undecodable`，有确切依据时附加截断或非法编码说明 | 保留此前的有效指令，当前路径停止。禁止跳过一个字节继续猜测。 |
| 后端失败 | `BackendFailure` 和诊断 | 终止任务，保留原快照，不能把故障表示为路径正常结束。 |

`StepResult` 用 `ok()` 区分成功和失败。成功时 `value()` 返回 `DecodedInstruction`。失败时 `error()` 返回带 `code`、`address` 和 `reason` 的 `DecodeError`。空输入返回 `Undecodable`。非零长度的空指针、无效模式或超出模式范围的起始地址返回 `InvalidInput`。后端无法可靠地区分截断和非法编码时，只报告停止地址。

#### 读取结构化结果

| 查询 | 返回内容与边界 |
| --- | --- |
| `address`、`bytes`、`size()` | 返回首字节地址和自有字节副本。长度取自副本。只向后端传入地址空间内至多 `max_x86_instruction_size` 个字节，当前为 15。 |
| `mnemonic`、`operand_text` | 用于显示汇编。控制流和操作数直接从后端详情转换。 |
| `operands` | 每个操作数的 `value` 保存 `RegisterOperand`、`ImmediateOperand` 或 `MemoryOperand`。`width_bits` 是已知的逻辑位宽。立即数编码可能更短。内存项给出可选的段、基址、索引寄存器，以及比例和有符号位移。 |
| `flow`、`can_fall_through()` | 顺序、条件分支和调用允许顺序继续。无条件跳转、返回和未知转移不允许。调用的顺序路径只表示可能返回。是否有可读取的下一地址仍由 `Function` 判断。 |
| `direct_target` | 直接近跳转和近调用给出已换算的分析地址，地址零有效。寄存器、内存和需要段信息的远转移没有可直接使用的线性目标。返回指令的栈调整量也不作为目标。 |

例如，在 `0x401022` 解码 `74 06` 得到条件跳转，目标为 `0x40102A`，顺序后继为 `0x401024`。解码 `FF E0` 得到无条件间接跳转，操作数在 x86 下是 `eax`，在 x64 下是 `rax`。目标未知，不能自行连边。

#### 为什么保留两个入口

直接扩充原来的 `Instruction` 会让连续反汇编为每一条指令解析操作数并复制字节。两个入口共用[后端资源管理](../modules/decoder/src/capstone_decoder.hpp)，只有 `decode_one` 开启详情。旧调用方继续使用原有类型和异常约定。新结果拥有字节、文本和操作数，不借用后端缓冲区。

函数分析会连续请求单条指令。[单条实现](../modules/decoder/src/instruction.cpp)在每个线程内按模式复用解码器，减少重复初始化，代价是已用过的模式会保留工作缓冲区直到线程退出。若未来需要按会话切换后端或释放资源，再评估显式上下文。届时仍需通过[线程隔离与失败测试](m1-test-plan.md#单条指令解码验证结果)。

内部 `decode_one_with` 会校验成功记录的长度、地址和原始字节，也检查失败记录的停止地址。出现不一致时以调用方的地址报告 `BackendFailure`。后续 `Function` 可单独替换解码函数，因此仍需在接收结果时校验。

## Function 和 Graph 怎样构造单函数图

`function.hpp` 的 `analyze(view, start, options)` 接收只读视图、起点、取消信号和可选的指令数上限。`Function` 在内部把 `image::Mode` 显式转换为 `X86Mode`。结果可查询指令、来源、块范围、带标签的边、调用、出口和诊断。调用方无需包含 `decoder.hpp` 或 `graph.hpp`。

### 先发现指令，再划分代码块

1. 调用 `check_start`。失败时返回 `InvalidStart`，不调用解码器。成功后用先进先出队列，先加入顺序后继，再加入直接目标。记录已经尝试的地址和已占用的范围。
2. 按解码器声明的单条指令最大长度取连续文件字节，遇到空洞、补零、冲突或地址上限就停。只记录当前指令实际消耗的来源。返回地址不符、长度为零、超出输入或字节不符时，报告 `BackendFailure` 并放弃候选。
3. 依下表记录后继。已处理的起点不重复解码。新路径与已有指令字节重叠但起点不同，保留先确认的指令，将冲突路径标为未解析。
4. 收集入口、有效目标和控制转移后的有效顺序后继作为块首。按地址切块，遇到另一个块首或路径终点时结束。拆块后补上仍然成立的顺序边，再验证所有边的端点。

| 末条指令 | 函数内后继 | 单独记录的内容 |
| --- | --- | --- |
| 顺序或条件分支 | 顺序继续。条件分支还保留成立目标。 | 同一对端点允许同时有成立和不成立两条边。 |
| 直接跳转或返回 | 跳转仅跟踪目标。返回没有后继。 | 返回出口，或无法读取的目标及原因 |
| 调用 | 保留可能返回到下一条的边 | 按 R1 保存调用位置和可选目标，不沿调用边展开。 |
| 间接跳转或未知转移 | 没有已确认的目标就不连边 | 未解析出口和来源。其他已确认路径继续分析。 |

### 如何区分部分结果和失败

解码停止时，`FunctionResult` 保留有效部分、停止地址和原因。首条即无法解码时，返回含定位和诊断的成功值，指令和块均为空。每次解码新地址前检查取消和指令数上限。若仍有待解码指令但上限已到，返回 `LimitReached`。只剩已经处理过的地址时允许正常结束。取消、超限或后端故障均不交付部分结果。

### Graph 只验证结构和回答查询

[`graph.hpp`](../modules/graph/include/refract/graph.hpp) 的 `refract::graph::Graph` 接收块标识和边。调用方给每个块分配一个 64 位无符号的 `BlockId`，用 `Edge{source, target, label}` 表示一条有向边。`EdgeLabel` 是 32 位无符号值，含义和优先顺序由调用方定义。例如[独立示例](../tests/graph-consumer/main.cpp)用 1 表示条件成立、2 表示不成立。零是有效的标识和标签。

| 入口 | 成功结果 | 失败或边界 |
| --- | --- | --- |
| `Graph::build(blocks, edges)` | 返回只读图。允许空图，保留自环和每一条平行边，包括标签相同的重复边。 | 块标识重复时返回 `DuplicateBlock`。再按输入顺序检查每条边的源和目标，缺端点返回 `UnknownBlock`。 |
| `successors(id)` | 返回全部出边，先按标签升序，再按目标标识升序排列。 | 已知终点返回空列表，未知标识返回 `UnknownBlock`。 |
| `reachable(start)` | 返回包含起点的可达标识，去重后升序排列 | 未知起点返回 `UnknownBlock`。有环时仍能结束。 |

构图成功后可以释放输入。复制图句柄会共享只读数据，查询返回的列表可独立保留。失败时从 `error()` 读取 `code`、`block`、`field` 和 `reason`。`field` 区分重复标识 `blocks`、缺少的端点 `source` 或 `target`，以及查询参数 `id` 或 `start`。构图失败不修改已有的图。

块标识只在所属结果内有效。`Function` 维护标识到起始地址的映射，负责按起始地址、边标签和目标地址展示及比较。若内部构图失败，报告构图阶段与原错误码，不发布候选。

### 为什么用带标签的邻接表

T05.2 的两种条件指向同一块。只按端点存储一条边会丢失一个条件。按块标识直接分配空间也无法处理相隔很远的标识。[生产实现](../modules/graph/src/graph.cpp)将排好序的块标识映射到连续的内部编号，在 Boost.Graph 的[邻接表](https://www.boost.org/doc/libs/1_88_0/libs/graph/doc/adjacency_list.html)中逐条保存边。公开接口不暴露内部编号或 Boost 类型。

每次查询可达性时，[广度优先搜索](https://www.boost.org/doc/libs/1_88_0/libs/graph/doc/breadth_first_search.html)使用独立的访问标记。按编号顺序读取标记即可得到升序结果。代价是每次都要为全图的块准备并扫描标记，即使起点仅能到达一个块。若实际分析中频繁查询大图的小片段且耗时明显，再比较只记录已访问块并排序的方案。

[测试用邻接表](../tests/support/reference_graph.cpp)通过有序容器和显式栈完成相同查询。两种实现各自链接[同一份调用代码](../tests/modules/graph.cpp)，可单独替换和回归，无需引入运行时注册接口。结果见[图查询验证](m1-test-plan.md#图查询验证结果)。

## Session 和 Desktop 怎样保持界面与结果一致

`session.hpp` 分开控制操作和只读查询。`Session` 接收请求并交给后台任务。`Snapshot` 是已发布的只读结果，提供映射、指令、代码块、边和来源查询。绘图和汇编控件只接收快照与选择，不持有可提交任务的会话。

| 操作 | 处理方式 | 用户能看到什么 |
| --- | --- | --- |
| `preview_raw` | 调用加载器准备 BIN 候选，成功事件返回预览标识和范围 | 可核对映射，不触发解码，不切换工程。 |
| `open` | 按路径加载，或凭预览标识采用同一份 BIN 候选 | 有起点时自动分析。无有效入口时可浏览映射并选址。 |
| `analyze` | 指定输入版本与起点，后台生成函数结果 | 选中已知调用目标时另开函数视图，原图可返回。 |
| `cancel` | 标记请求已取消，在读取、解码和构图边界检查 | 不再发布该请求的结果。迟到的回调不能改写当前选择。 |
| `snapshot` | 按快照标识返回只读句柄 | 汇编和图同时切换。旧句柄在持有者释放前仍有效。 |

### 发布和失败规则

1. 按目标视图记录最新请求序号。任务固定所依据的工程、输入和映射版本。打开新文件时先保留当前工程。不同视图的分析互不替代，切换工程成功后，旧工程的未完成请求全部失效。
2. 完成时在同一临界区依次判断已接受取消、视图或版本过期、任务失败、任务成功。对应终态为 `Cancelled`、`Stale`、`Failed`、`Completed`。每个请求只入队一个终态，只有仍有效的成功结果能改变显示内容。界面取出事件后再核对视图和序号。
3. 有起点的 `open` 在分析完成后一起提交映射和结果。局部停止仍属成功。没有有效入口时只提交可浏览的映射。取消、过期、无效参数、超限和后端失败均保留最近一次提交，旧请求不会因新请求失败而恢复发布资格。
4. 关闭视图后使相关请求失效，解除界面订阅。任务退出前持有输入。销毁会话前等待任务退出，已交付的只读句柄仍可查询。发布后的取消不撤回结果。

### BIN 预览何时失效

每个视图只保留最新候选。提交新预览立即使旧标识失效。更改参数或关闭对话框时，取消进行中的请求，用 `discard_preview` 丢弃已生成的预览。确认时消费标识，不再按路径读取。使用已丢弃、已消费或已替换的标识时，`open` 返回的请求以 `NotFound` 失败。确认成功才切换工程。

### 联动与错误显示

界面按快照标识加指令地址定位代码块。选择块时高亮对应汇编和文件字节，反向选择指令时定位所属块。拖动代码块只更新与快照关联的布局。切换版本后清理失效选择。

错误面板展示阶段、字段或地址、原因及可继续的操作。spdlog 仅记录必要诊断和耗时。关闭日志不影响错误面板。会话的公开头文件不包含 Qt 类型。

## 评审公开接口的最小集合

以下为 C++17 声明节选，省略命名空间、构造和私有成员。同步入口返回后可释放临时参数。后台任务由会话持有参数副本或只读句柄。

### 加载与查询

```cpp
// loader.hpp
Result<LoadedImage> load_file(
    const std::filesystem::path& path, const Options& options);
Result<LoadedImage> load_bytes(
    std::vector<std::uint8_t> bytes, const Options& options);

// image.hpp 中 Image 的公开成员
static Result<Image> create(Input bytes, Mode mode,
                            std::vector<Region> regions);
Mode mode() const;
Result<Address> check_start(Address address) const;
Location locate(Address address) const;
Result<std::vector<MappingHit>> addresses(FileOffset pos) const;
Result<ReadSlice> read(Address start, std::size_t limit) const;
```

`Location` 的类别为文件字节、补零、未映射或冲突，另带来源清单及可选偏移。`MappingHit` 保留区间标识和对应地址。对合法文件偏移查询不到映射时返回空列表。最大读取长度为零时返回空片段，不读取数据。

### 分析与会话

```cpp
// function.hpp
Result<FunctionResult> analyze(
    const image::Image& view, image::Address start,
    const AnalysisOptions& options);

// session.hpp 中 Session 的公开成员
RawOptions raw_defaults() const;
RequestId preview_raw(PreviewRequest request);
bool discard_preview(PreviewId id);
RequestId open(OpenRequest request);
RequestId analyze(AnalysisRequest request);
bool cancel(RequestId id);
Result<Snapshot> snapshot(SnapshotId id) const;
std::vector<Event> take_events();
```

`raw_defaults` 返回起始偏移、基址和起点均为零的选项。长度缺省表示剩余全部字节，模式待选。`PreviewRequest` 携带路径、参数和目标视图。`OpenRequest` 中的路径和预览标识二选一。`AnalysisRequest` 指定视图、输入版本和起点。

提交后以请求标识关联事件。事件包含目标视图、状态和诊断。预览成功返回预览数据，打开或分析成功返回快照标识。`discard_preview` 只在确实移除候选时返回真。

首次成功取消返回真，重复取消或请求已经结束时返回假。查询已失效的标识返回 `NotFound`。持有的快照与视图可跨线程只读共享，提交、取消和提取事件由同一控制线程串行执行。

## 如何在另一个工程中验证接口

[独立调用工程](../tests/loader-consumer/CMakeLists.txt)使用 C++17，从内存加载 BIN，检查双向定位和越界处理。先指定 `Loader` 组件，`Image` 随之引入。以下示例假设当前目录下有 `Refract` 源码。

```cmake
cmake_minimum_required(VERSION 3.24)
project(ViewExample LANGUAGES CXX)
set(REFRACT_COMPONENTS Loader)
add_subdirectory(Refract)
add_executable(view_example main.cpp)
target_link_libraries(view_example PRIVATE Refract::Loader)
```

将以下示例保存为 `main.cpp`。在两种构建中使用同一份源码。

```cpp
#include <refract/loader.hpp>
#include <refract/image.hpp>
#include <cstdint>
#include <utility>
#include <vector>

int main() {
    using namespace refract;
    std::vector<std::uint8_t> bytes(0x300);
    auto opts = loader::Options::raw_x64();
    opts.file_offset = image::FileOffset{0x100};
    opts.length = 0x200;
    opts.base = image::Address{0x400000};
    opts.start = image::Address{0x400020};

    auto r = loader::load_bytes(std::move(bytes), opts);
    if (!r.ok()) return 1;
    auto view = r.value().view;
    auto hit = view.locate(image::Address{0x400020});
    if (!hit.file_offset) return 2;
    return hit.file_offset->value() == 0x120 ? 0 : 3;
}
```

`raw_x64()` 显式选择模式。调用方可以在装入前修改其他参数。`locate` 直接返回含位置类别和可选偏移的值。预期退出码为 0。把起点改为 `0x400200` 后，加载应返回 `InvalidStart`，示例退出码为 1。

默认的 `Options{}` 按内容识别 PE 或 ELF。未知格式返回 `UnknownFormat`。使用 `Options::raw()` 时必须另设 `mode`，也可直接用 `raw_x86()` 或 `raw_x64()`。`raw_range()` 只为 BIN 返回已校验的首末地址、偏移和长度。调用方持有 `LoadedImage` 即可使用同一份字节，文件被替换后也不会重读。

要读取结构化文件，在 `add_subdirectory` 前设置 `set(REFRACT_BUILD_FORMAT_ADAPTER ON)`，并在创建程序后调用 `refract_deploy_format_adapter(view_example)`。沿用 `Refract::Loader` 链接目标。参见[可独立构建的示例](../tests/format-consumer/CMakeLists.txt)和[文件检查程序](../tests/format-consumer/main.cpp)。

| 查询 | 字段与约定 |
| --- | --- |
| 输入和架构 | `format` 表示格式，`kind` 区分可执行文件、动态库、共享对象和原始数据，`view.mode()` 表示指令模式。 |
| 入口和选址 | `image_base` 只对 PE 有值。`raw_entry` 保留 PE 相对入口或 ELF 的 `e_entry`，即使字段为零。`start` 是通过校验的分析地址，可为空。 |
| 文件与内存 | `records` 保存节名或 `PT_LOAD`、标志和原始文件长度。`view.regions()` 中的文件长度已排除 PE 尾部对齐填充。BIN 直接查区间和 `raw_range()`。 |
| 提示与失败 | `notices` 可包含 `NoEntry`、`UnusableEntry` 或 `EmptyVirtualSection`。失败时读取 `error()` 中的字段、位置与可用的原始字段值 `field_value`。 |

`Input` 的标识只区分进程中的不同采集，同一次采集可创建多份视图。每次成功创建新视图都会分配新映射版本。复制视图保留原标识和版本。`regions()` 的引用依赖视图存活，`Location::sources` 是该清单中从零开始的编号。文件片段拥有独立的只读引用，使用 `data()` 时须保留片段。补零片段的 `size()` 可以非零，`data()` 为空。

### 按依赖顺序实现

`Image` 和 BIN 路径已通过 T03、T04 的模块检查，PE、ELF 已通过 T01、T02 的加载检查。结构化解码和图查询已经独立验证。随后实现函数分析、会话与桌面联动，用 T05 和替换测试完成验收。
