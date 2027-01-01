#include "browser.hpp"

#include <QAbstractTableModel>
#include <QComboBox>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace refract;

namespace {
QString str(const std::string& text) { return QString::fromStdString(text); }
QString address(Address va) { return str(hex(va)); }
QVariant tag(Address va) { return QVariant::fromValue<qulonglong>(va); }
} // namespace

class SymbolModel final : public QAbstractTableModel {
public:
    explicit SymbolModel(QObject* parent) : QAbstractTableModel(parent) {}
    int rowCount(const QModelIndex& = {}) const override { return static_cast<int>(rows_.size()); }
    int columnCount(const QModelIndex& = {}) const override { return 2; }
    Address at(int row) const { return rows_.at(row); }
    QVariant data(const QModelIndex& index, int role) const override
    {
        if (!index.isValid() || !module_)
            return {};
        const auto va = at(index.row());
        if (role == Qt::UserRole)
            return tag(va);
        if (role == Qt::ForegroundRole && !index.column())
            return QColor("#88b6ff");
        if (role == Qt::DisplayRole)
            return index.column() ? title(va) : address(va - module_->image().base);
        if (role == Qt::ToolTipRole) {
            auto text = address(va) + "   " + str(module_->name(va));
            if (const auto it = module_->functions().find(va); it != module_->functions().end())
                text += "\n" + str(it->second.source + "  ·  " + it->second.name);
            if (module_->comments().contains(va))
                text += "\n" + str(module_->comments().at(va));
            for (const auto& item : module_->candidates(va))
                text += "\n" + str(item.library + " " + item.version + " · " + item.name + " " + item.prototype);
            return text;
        }
        return {};
    }
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override
    {
        if (orientation == Qt::Horizontal && role == Qt::DisplayRole)
            return section ? "名称 / 标注" : "RVA";
        return {};
    }
    void populate(const Module* module, int kind, const QString& query)
    {
        beginResetModel();
        module_ = module;
        rows_.clear();
        kind_ = kind;
        if (module_) {
            const auto matches = [&](Address va) {
                if (query.isEmpty() || title(va).contains(query, Qt::CaseInsensitive)
                    || address(va).contains(query, Qt::CaseInsensitive)
                    || address(va - module_->image().base).contains(query, Qt::CaseInsensitive))
                    return true;
                const auto it = module_->functions().find(va);
                for (const auto& candidate : module_->candidates(va))
                    if (str(candidate.name + " " + candidate.library + " " + candidate.prototype)
                        .contains(query, Qt::CaseInsensitive))
                        return true;
                return it != module_->functions().end() && str(it->second.name).contains(query, Qt::CaseInsensitive);
            };
            const auto load = [&](const auto& items) {
                for (const auto& [va, _] : items)
                    if (matches(va))
                        rows_.push_back(va);
            };
            if (kind == 0) load(module_->functions());
            if (kind == 1) load(module_->imports());
            if (kind == 2)
                for (auto va : module_->bookmarks())
                    if (matches(va))
                        rows_.push_back(va);
            if (kind == 3) load(module_->comments());
            if (kind == 4) load(module_->names());
            if (kind == 5)
                for (const auto& [va, _] : module_->functions())
                    if (!module_->candidates(va).empty() && matches(va))
                        rows_.push_back(va);
        }
        endResetModel();
    }

private:
    QString title(Address va) const
    {
        if ((kind_ == 2 || kind_ == 3) && module_->comments().contains(va))
            return str(module_->comments().at(va));
        if (kind_ == 5 && !module_->candidates(va).empty())
            return str(module_->name(va)) + " · " + str(module_->candidates(va).front().library);
        return str(module_->name(va));
    }
    int kind_{};
    const Module* module_{};
    std::vector<Address> rows_;
};

ModuleBrowser::ModuleBrowser(QWidget* parent) : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    auto* tools = new QHBoxLayout;
    kind_ = new QComboBox;
    kind_->setObjectName("symbolKind");
    kind_->addItems({"函数", "导入", "书签", "注释", "命名", "库候选"});
    tools->addWidget(kind_);
    search_ = new QLineEdit;
    search_->setObjectName("symbolSearch");
    search_->setPlaceholderText("搜索名称 / 地址");
    search_->setClearButtonEnabled(true);
    tools->addWidget(search_, 1);
    layout->addLayout(tools);
    model_ = new SymbolModel(this);
    symbols_ = new QTableView;
    symbols_->setObjectName("symbols");
    symbols_->setModel(model_);
    symbols_->verticalHeader()->hide();
    symbols_->verticalHeader()->setDefaultSectionSize(25);
    symbols_->horizontalHeader()->setStretchLastSection(true);
    symbols_->setColumnWidth(0, 83);
    symbols_->setSelectionMode(QAbstractItemView::SingleSelection);
    symbols_->setSelectionBehavior(QAbstractItemView::SelectRows);
    symbols_->setAlternatingRowColors(true);
    symbols_->setShowGrid(false);
    symbols_->setWordWrap(false);
    layout->addWidget(symbols_, 1);
    status_ = new QLabel;
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layout->addWidget(status_);
    timer_ = new QTimer(this);
    timer_->setInterval(12);
    connect(timer_, &QTimer::timeout, this, &ModuleBrowser::advance);
    connect(kind_, &QComboBox::currentIndexChanged, this, [this] {
        search_->clear();
        refreshList();
    });
    connect(search_, &QLineEdit::textChanged, this, [this] { refreshList(); });
    connect(search_, &QLineEdit::returnPressed, this, [this] { showItem(0); });
    connect(symbols_, &QTableView::activated, this, [this](const QModelIndex& i) { showItem(i.row()); });
    symbols_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(symbols_, &QTableView::customContextMenuRequested, this, [this](const QPoint& p) {
        const auto index = symbols_->indexAt(p);
        if (!index.isValid())
            return;
        const auto va = model_->at(index.row());
        QMenu menu;
        auto* rename = menu.addAction("重命名 / 恢复原名");
        auto* xrefs = menu.addAction("查看交叉引用");
        auto* selected = menu.exec(symbols_->viewport()->mapToGlobal(p));
        if (selected == rename) onRename(va);
        if (selected == xrefs) onReferences(va);
    });
}

void ModuleBrowser::showItem(int row)
{
    if (!module_ || row < 0 || row >= model_->rowCount())
        return;
    const auto va = model_->at(row);
    if (!module_->image().isCode(va))
        return onReferences(va);
    onJump(va, module_->containing(va));
}

void ModuleBrowser::setupTabs(QTabWidget* tabs)
{
    tabs_ = tabs;
    refs_ = new QTreeWidget;
    refs_->setObjectName("references");
    refs_->setHeaderLabels({"方向", "引用位置", "所在函数", "类型", "目标 VA", "名称 / 内容"});
    fields_ = new QTreeWidget;
    fields_->setObjectName("fields");
    fields_->setHeaderLabels({"文件偏移", "类型", "PE 结构 / 节", "值 / VA", "范围 / 属性"});
    for (auto* table : {refs_, fields_}) {
        table->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
        table->setRootIsDecorated(false);
        table->setAlternatingRowColors(true);
        table->setUniformRowHeights(true);
    }
    tabs->addTab(refs_, "交叉引用");
    tabs->addTab(fields_, "PE 结构");
    connect(refs_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* row, int column) {
        const auto dest = row->data(4, Qt::UserRole).toULongLong();
        if (column >= 4 && module_->image().isCode(dest))
            onJump(dest, module_->containing(dest));
        else
            onJump(row->data(1, Qt::UserRole).toULongLong(), row->data(2, Qt::UserRole).toULongLong());
    });
    connect(fields_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* row) {
        const auto value = row->data(0, Qt::UserRole);
        if (value.isValid())
            onJump(value.toULongLong(), {});
    });
}

void ModuleBrowser::attach(Module* module)
{
    timer_->stop();
    module_ = module;
    lastUpdate_ = 0;
    function_.reset();
    target_.reset();
    refs_->clear();
    fields_->clear();
    kind_->setCurrentIndex(0);
    search_->clear();
    setVisible(module_);
    for (auto* tab : {refs_, fields_})
        tabs_->setTabVisible(tabs_->indexOf(tab), module_ != nullptr);
    refreshList();
    if (module_) {
        refreshFields();
        if (!paused_ && foreground_)
            timer_->start();
    }
}

void ModuleBrowser::setPaused(bool paused)
{
    paused_ = paused;
    if (paused)
        timer_->stop();
    refreshList();
}

void ModuleBrowser::setForeground(bool foreground)
{
    if (foreground_ == foreground)
        return;
    foreground_ = foreground;
    if (!foreground)
        timer_->stop();
    else if (module_ && !paused_ && module_->progress().pending && !module_->progress().limited)
        timer_->start();
}

void ModuleBrowser::refreshList()
{
    const auto pos = symbols_->currentIndex().data(Qt::UserRole);
    model_->populate(module_, kind_->currentIndex(), search_->text().trimmed());
    if (!module_)
        return;
    if (pos.isValid()) {
        for (int row = 0; row < model_->rowCount(); ++row)
            if (model_->at(row) == pos.toULongLong()) {
                symbols_->selectRow(row);
                break;
            }
    }
    const auto state = module_->progress();
    const auto label = state.limited ? "已达上限" : !state.pending ? "索引完成" : paused_ ? "索引暂停" : "索引中";
    status_->setText(QString(" %1 项  ·  %2  ·  %3 个引用")
        .arg(model_->rowCount()).arg(label).arg(module_->references().size()));
    if (!module_->diagnostics().empty())
        status_->setText(QString("⚠ %1 截断  %2 失败 · ").arg(state.truncated).arg(state.failed) + status_->text());
    if (foreground_ && !paused_ && state.pending && !state.limited && !timer_->isActive())
        timer_->start();
    QStringList issues;
    for (const auto& d : module_->diagnostics())
        issues << str(d);
    status_->setToolTip(issues.join("\n"));
}

void ModuleBrowser::advance()
{
    QElapsedTimer clock;
    clock.start();
    auto progress = module_->progress();
    do {
        progress = module_->scan(1);
    } while (progress.pending && !progress.limited && clock.elapsed() < 8);
    if (!progress.pending || progress.limited)
        timer_->stop();
    if (!timer_->isActive() || progress.scanned >= lastUpdate_ + 1024) {
        lastUpdate_ = progress.scanned;
        refreshList();
        if (onIndex && module_->signatureCount())
            onIndex();
        if (target_ && function_)
            showReferences(*target_, *function_, false);
    }
}

void ModuleBrowser::showReferences(Address target, Address function, bool bringToFront)
{
    if (!module_)
        return;
    function_ = function;
    target_ = target;
    refs_->clear();
    const auto append = [&](const Reference& ref, const QString& direction) {
        auto* item = new QTreeWidgetItem(refs_, {direction, address(ref.from), str(module_->name(ref.function)),
            str(describe(ref.kind)), address(ref.to), str(module_->preview(ref.to))});
        item->setData(1, Qt::UserRole, tag(ref.from));
        item->setData(2, Qt::UserRole, tag(ref.function));
        item->setData(4, Qt::UserRole, tag(ref.to));
        item->setForeground(1, QColor("#88b6ff"));
        item->setForeground(4, QColor("#69e3cf"));
        item->setToolTip(1, "双击定位引用位置");
        item->setToolTip(4, "双击跟随代码目标");
        item->setToolTip(5, item->text(5));
    };
    for (const auto& ref : module_->incoming(target))
        append(ref, "引用此处");
    for (const auto& ref : module_->outgoing(function))
        append(ref, "本函数");
    tabs_->setTabText(tabs_->indexOf(refs_), QString("交叉引用 · %1").arg(address(target)));
    if (bringToFront)
        tabs_->setCurrentWidget(refs_);
}

void ModuleBrowser::refreshFields()
{
    const auto& image = module_->image();
    for (const auto& field : module_->fields()) {
        auto* item = new QTreeWidgetItem(fields_, {address(field.offset), str(field.type), str(field.name),
                                                 address(field.value), QString::number(field.value)});
        if (field.name == "OptionalHeader.AddressOfEntryPoint" && image.isCode(image.entry))
            item->setData(0, Qt::UserRole, tag(image.entry));
    }
    for (const auto& section : image.sections) {
        const auto flags = section.flags;
        const auto range = QString("%1 / %2  ·  %3%4%5").arg(address(section.virtualSize), address(section.rawSize),
            flags & 0x40000000 ? "R" : "-", flags & 0x80000000 ? "W" : "-", flags & 0x20000000 ? "X" : "-");
        const auto va = image.base + section.rva;
        auto* item = new QTreeWidgetItem(fields_, {address(section.fileOffset), "SECTION", str(section.name),
                                                  address(va), range});
        if (image.isCode(va))
            item->setData(0, Qt::UserRole, tag(va));
    }
}
