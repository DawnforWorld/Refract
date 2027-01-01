# 静态库签名

## 从已知构建收录函数

1. 打开带已知名称的参考文件。构建测试生成的 `sample_catalog.dll` 导出了 `weighted_total`，与 `module_fixture.dll` 链接了同一个 `sample_math.lib`。
2. 搜索 `weighted_total` 并进入函数。在底部“静态库签名”中点击“收录当前函数”。填入库名、库版本、构建配置和可选的原型，例如 `unsigned weighted_total(unsigned, unsigned)`。签名始终取自输入文件，即使当前正看简化后的快照。
3. 点击“导出”写入 JSON。签名文件含原始代码字节，项目存档也会嵌入已导入的签名库。请只分享有权分发的内容。
4. 打开同一构建配置的 `module_fixture.dll`，在“静态库签名”中导入刚才的文件。左侧选择“库候选”，或直接搜索候选名、库名和原型。打开 `shipping_cost`，选中调用行即可检查目标函数的匹配长度、库版本与原型。双击候选锁定名称，F2 留空可恢复自动名称。移除库后仍保留手工名称。

## 匹配边界

- 在已发现的函数中匹配。只收录从入口开始的连续代码，所有图出口都已解析，且至少有一次返回。字节数和全部原始字节必须一致。调用位移、链接布局、编译器版本或优化选项变化都可能造成漏报。不会因为名字相似而认定同源。
- 精确匹配说明代码字节相同，不能单独证明源函数身份、调用约定或被调用目标一致。原型是签名作者提供的文本，当前不推断参数值。单一候选且不少于 12 字节时才自动显示名称。用户名称和导出名优先，短函数或多个候选只列证据。
- 每个项目同时启用一种用户指定的构建配置。程序校验 Windows 平台与 x86/x64 架构，无法从 PE 确认实际编译选项。不同库可以在相同配置下合并，重复导入幂等，导入失败保留原库。更换配置前可导出，再移除旧库。
- JSON 版本 1 包含 `schemaVersion`、`platform`、`arch`、`build`、`entries`。每条记录含 `code` 十六进制字节串和 `name`、`prototype`、`library`、`version`。文件上限 16 MiB、20,000 条记录、每种实现至多 64 个候选。与第三方签名格式不兼容。

## Python 批量使用

```python
from pathlib import Path
import refract as rf

root = Path("build/Release")
source = rf.Workspace.open((root / "sample_catalog.dll").read_bytes())
m = source.module
entry = next(va for va, symbol in m.functions.items() if symbol.name == "weighted_total")
m.add_signature(entry, rf.LibrarySymbol("weighted_total",
    "unsigned weighted_total(unsigned, unsigned)", "SampleMath", "1"), "MSVC Release")
target = rf.Workspace.open((root / "module_fixture.dll").read_bytes())
other = target.module
other.import_signatures(m.export_signatures())
progress = other.scan(10000)
for va in other.functions:
    for candidate in other.candidates(va):
        print(hex(va), other.name(va), candidate.library, candidate.prototype)
```

C++ 接口见 [Module](../include/refract/module.hpp)。[跨 DLL 回归测试](../tests/signatures.cpp)覆盖重链接、手工优先、不同名称共用实现、短函数、单字节变化、导入失败与项目重开。
