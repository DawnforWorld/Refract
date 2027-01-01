#include "window.hpp"
#include "replay.hpp"

#include <QCheckBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace refract;

namespace {
QString str(const std::string& text) { return QString::fromStdString(text); }
QString offset(std::optional<std::int64_t> n)
{
    if (!n)
        return "—";
    if (!*n)
        return "0";
    return (*n < 0 ? "−" : "+") + str(hex(*n < 0 ? Address{0} - Address(*n) : Address(*n)));
}

QString role(const std::string& name)
{
    static const std::map<std::string, QString> names{
        {"register","寄存器压栈"}, {"flags","标志位"}, {"return","返回地址"},
        {"store","写内存"}, {"load","取内存"}, {"update","读改写"},
        {"push-source","压栈前取值"}, {"push","压栈"}, {"pop","出栈"},
        {"leave","恢复帧指针"}, {"target","调用目标"}, {"call","返回状态未知"},
        {"abi-return","按约定返回"}, {"alias","未知地址写入"}, {"opaque","未建模指令"}};
    auto it = names.find(name);
    return it == names.end() ? str(name) : it->second;
}

void link(QTreeWidgetItem* row, Location target)
{
    row->setData(0, Qt::UserRole, qulonglong(target.function));
    row->setData(1, Qt::UserRole, qulonglong(target.instruction));
    row->setToolTip(0, "双击定位指令  " + str(hex(target.instruction))
                       + "\n所属函数  " + str(hex(target.function)));
}
} // namespace

void Window::setupStack()
{
    stackPage_ = new QWidget;
    auto* pane = new QVBoxLayout(stackPage_);
    pane->setContentsMargins(4, 3, 4, 2);
    pane->setSpacing(3);
    auto* options = new QHBoxLayout;
    useCallers_ = new QCheckBox("沿调用链");
    useCallers_->setObjectName("useCallers");
    useCallers_->setChecked(true);
    useCallers_->setToolTip("在直接 call 上按 Enter 进入函数。按本页最近选定的调用路径推断，取消勾选仅分析当前函数。");
    windowsAbi_ = new QCheckBox("Windows ABI");
    windowsAbi_->setObjectName("windowsAbi");
    windowsAbi_->setToolTip("显式假设遵循 Windows 调用约定。显示参数候选，x64 调用返回后保留栈顶。");
    stackInfo_ = new QLabel;
    stackInfo_->setObjectName("stackInfo");
    stackInfo_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    options->addWidget(useCallers_);
    options->addWidget(windowsAbi_);
    options->addWidget(stackInfo_, 1);
    auto* expand = new QPushButton("展开来源");
    expand->setToolTip("展开当前行的字节来源、读者和覆盖点");
    options->addWidget(expand);
    connect(expand, &QPushButton::clicked, this, [this] {
        auto* row = stackList_->currentItem();
        if (!row)
            return;
        if (row->parent())
            row = row->parent();
        row->setExpanded(!row->isExpanded());
        stackList_->scrollToItem(row, QAbstractItemView::PositionAtTop);
    });
    pane->addLayout(options);
    stackList_ = new QTreeWidget;
    stackList_->setObjectName("stackEvents");
    stackList_->setHeaderLabels({"指令 RVA", "操作", "用途", "入口 SP", "当前 SP", "链首 SP", "字节", "值", "来源与去向"});
    stackList_->setIndentation(15);
    stackList_->setUniformRowHeights(true);
    stackList_->setAlternatingRowColors(true);
    stackList_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    stackList_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    stackList_->setExpandsOnDoubleClick(false);
    stackList_->header()->setMinimumSectionSize(40);
    const int widths[]{113, 57, 103, 78, 79, 78, 48, 151, 200};
    for (int i = 0; i < stackList_->columnCount(); ++i)
        stackList_->setColumnWidth(i, widths[i]);
    stackList_->headerItem()->setToolTip(3, "相对于该指令所属函数入口时的栈顶");
    stackList_->headerItem()->setToolTip(4, "相对于该指令执行前的栈顶");
    stackList_->headerItem()->setToolTip(5, "相对于最外层函数入口时的栈顶，同一偏移指向同一地址");
    stackList_->headerItem()->setToolTip(7, "SP0 表示已知栈段的起始栈顶。寄存器名表示写入时的符号值。");
    pane->addWidget(stackList_);
    tabs_->addTab(stackPage_, "栈变量与参数");
    connect(tabs_, &QTabWidget::currentChanged, this, [this] { refreshStack(); });
    for (auto* toggle : {useCallers_, windowsAbi_})
        connect(toggle, &QCheckBox::toggled, this, [this] { refreshStack(); });
    connect(stackList_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* row) {
        if (row->data(0, Qt::UserRole + 1).isValid()) {
            const EventId id{row->data(0, Qt::UserRole + 1).toUInt(),
                             row->data(1, Qt::UserRole + 1).toULongLong()};
            tabs_->setCurrentWidget(replay_);
            replay_->seek(id);
            return;
        }
        const auto function = row->data(0, Qt::UserRole);
        if (!function.isValid())
            return;
        const auto instruction = row->data(1, Qt::UserRole).toULongLong();
        attempt([&] { navigate(instruction, function.toULongLong()); });
    });
}

void Window::selectStack()
{
    if (tabs_->currentWidget() != stackPage_)
        return;
    stackList_->clearSelection();
    auto [begin, end] = stackRows_.equal_range(workspace_.location());
    if (begin == end)
        return;
    stackList_->setCurrentItem(begin->second);
    for (auto it = begin; it != end; ++it)
        it->second->setSelected(true);
    stackList_->scrollToItem(begin->second, QAbstractItemView::PositionAtCenter);
}

void Window::refreshStack()
{
    if (tabs_->currentWidget() != stackPage_ || !workspace_.module())
        return;
    auto report = workspace_.stack(useCallers_->isChecked(), windowsAbi_->isChecked());
    report.attachTrace(replay_->trace());
    const auto base = workspace_.module()->image().base;
    const auto rva = [base](Location site) { return str(hex(site.instruction - base)); };
    stackRows_.clear();
    stackList_->clear();
    QStringList path;
    for (auto site : report.callers)
        path.append(rva(site));
    path.append(str(hex(workspace_.location().function - base)));
    const auto route = path.join(" → ");
    const auto warning = !report.diagnostics.empty() ? "  ·  上下文或结果受限" : "";
    stackInfo_->setText(QString("静态推断  ·  %1 层调用%2  ·  %3").arg(report.callers.size()).arg(warning, route));
    QStringList detail{route, "展开查看每段字节的来源、读者和覆盖点，双击跳转。"};
    for (const auto& diagnostic : report.diagnostics)
        detail.append(str(diagnostic));
    stackInfo_->setToolTip(detail.join("\n"));
    for (const auto& e : report.events) {
        const bool write = e.kind == "write", stop = e.kind == "barrier";
        const QString action = write ? "写" : e.kind == "read" ? "读" : stop ? "中断"
            : e.kind == "argument" ? "候选" : "调整";
        QString usage = role(e.role);
        if ((e.role == "store" || e.role == "load") && e.entryOffset && *e.entryOffset < 0)
            usage = "帧内槽位";
        if (e.kind == "read" && e.sources.size() == 1 && e.sources[0].writer
            && (e.sources[0].role == "register" || e.sources[0].role == "flags" || e.sources[0].role == "return"))
            usage = e.sources[0].role == "register" ? "已存寄存器" : role(e.sources[0].role);
        auto* row = new QTreeWidgetItem(stackList_, {rva(e.site), action, usage,
            offset(e.entryOffset), offset(e.spOffset), offset(e.rootOffset),
            e.bytes ? QString::number(e.bytes) : "—", stop ? "—" : str(e.value), {}});
        stackRows_.emplace(e.site, row);
        link(row, e.site);
        row->setForeground(0, QColor(e.site.function == workspace_.location().function ? "#92c4ff" : "#a0b2cc"));
        row->setForeground(1, QColor(write ? "#f1b97b" : e.kind == "read" ? "#80dccd" : "#bfa3eb"));
        row->setToolTip(7, row->text(7));
        QStringList summary;
        for (const auto& obs : e.observations) {
            auto* item = new QTreeWidgetItem(row);
            item->setFirstColumnSpanned(true);
            item->setText(0, "  Trace  " + str(describe(obs.id)) + "    [" + str(hex(obs.address))
                + "] = " + (obs.value ? str(hex(*obs.value)) : "未记录值")
                + (obs.bytesMatch ? "    指令字节一致" : "    仅地址映射") + (obs.gap ? "    前有缺口" : ""));
            item->setToolTip(0, "双击定位到 Trace 事件");
            item->setForeground(0, QColor("#80dccd"));
            item->setData(0, Qt::UserRole + 1, obs.id.thread);
            item->setData(1, Qt::UserRole + 1, qulonglong(obs.id.sequence));
        }
        const auto child = [&](const QString& what, std::optional<Location> target, const QString& info) {
            auto* item = new QTreeWidgetItem(row, {target ? rva(*target) : "未知", what, info});
            item->setFirstColumnSpanned(true);
            item->setText(0, "  " + what + "   " + item->text(0) + "    " + info);
            item->setForeground(0, QColor("#97b7d9"));
            if (target)
                link(item, *target);
        };
        for (const auto& part : e.sources) {
            if (write && !part.writer && e.sources.size() == 1)
                continue;
            const QString what = write ? "覆盖" : "来自";
            const auto range = QString("字节 [%1, %2)").arg(part.first).arg(part.first + part.size);
            const auto info = part.writer ? QString("%1    ←    %2 +%3").arg(range, role(part.role)).arg(part.writerOffset)
                                          : range;
            child(what, part.writer, info);
            summary << what + " " + (part.writer ? rva(*part.writer) : "未知");
        }
        if (e.producer && *e.producer != e.site && e.kind != "read") {
            child("值定义", e.producer, {});
            summary << "值定义 " + rva(*e.producer);
        }
        for (auto site : e.readers)
            child("被读取", site, {});
        for (auto site : e.overwrites)
            child("被覆盖", site, {});
        if (!e.readers.empty() || !e.overwrites.empty())
            summary.prepend(QString("%1 处读取  ·  %2 处覆盖").arg(e.readers.size()).arg(e.overwrites.size()));
        if (!e.observations.empty())
            summary.prepend(QString("Trace ×%1").arg(e.observations.size()));
        row->setText(8, summary.join("  ·  "));
        row->setToolTip(8, summary.join("\n"));
    }
    selectStack();
}
