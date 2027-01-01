#include "replay.hpp"

#include <QComboBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace refract;

namespace {
QString str(const std::string& text) { return QString::fromStdString(text); }

QString join(const std::vector<std::string>& list)
{
    QStringList values;
    for (const auto& text : list)
        values << str(text);
    return values.join("  ");
}
} // namespace

Replay::Replay(QWidget* parent) : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 6, 0, 0);
    auto* tools = new QHBoxLayout;
    auto* open = new QPushButton("导入 Trace");
    threads_ = new QComboBox;
    threads_->setObjectName("threads");
    sequence_ = new QLineEdit;
    sequence_->setObjectName("sequence");
    sequence_->setMaximumWidth(125);
    sequence_->setPlaceholderText("事件序号");
    auto* go = new QPushButton("跳转");
    go->setObjectName("seek");
    auto* prev = new QPushButton("上一条");
    auto* next = new QPushButton("下一条");
    next->setObjectName("nextEvent");
    title_ = new QLabel;
    title_->setTextFormat(Qt::PlainText);
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    tools->addWidget(open);
    tools->addWidget(threads_);
    tools->addWidget(sequence_);
    tools->addWidget(go);
    tools->addWidget(prev);
    tools->addWidget(next);
    tools->addWidget(title_, 1);
    layout->addLayout(tools);

    events_ = new QTreeWidget;
    events_->setObjectName("events");
    events_->setHeaderLabels({"线程 / 序号", "运行地址", "静态映射", "记录", "读", "写", "依赖"});
    events_->setAlternatingRowColors(true);
    events_->setRootIsDecorated(false);
    events_->setUniformRowHeights(true);
    events_->header()->setSectionResizeMode(QHeaderView::Interactive);
    events_->setColumnWidth(2, 208);
    events_->setColumnWidth(4, 116);
    events_->setColumnWidth(5, 120);
    layout->addWidget(events_, 1);
    connect(open, &QPushButton::clicked, this, [this] { if (onImport) onImport(); });
    connect(threads_, &QComboBox::currentIndexChanged, this, [this] { filter(); });
    connect(events_, &QTreeWidget::currentItemChanged, this, [this] { showEvent(); });
    connect(go, &QPushButton::clicked, this, [this] { jump(); });
    connect(sequence_, &QLineEdit::returnPressed, this, [this] { jump(); });
    connect(prev, &QPushButton::clicked, this, [this] { moveBy(-1); });
    connect(next, &QPushButton::clicked, this, [this] { moveBy(1); });
    setTrace({});
}

void Replay::setTrace(Trace trace)
{
    const QSignalBlocker blockThreads(threads_);
    events_->clear();
    rows_.clear();
    trace_ = std::move(trace);
    threads_->clear();
    threads_->addItem("全部线程");
    std::set<std::uint32_t> seen;
    for (const auto& event : trace_.events) {
        if (seen.insert(event.id.thread).second)
            threads_->addItem(QString("T%1").arg(event.id.thread), event.id.thread);
        const auto mapping = (event.instruction ? str(hex(*event.instruction)) + "  " : "") + str(event.mapping);
        QStringList sources;
        bool uncertain = false;
        for (const auto& dep : event.dependencies) {
            sources << str(describe(dep));
            uncertain |= dep.certainty != Certainty::observed;
        }
        QString status = event.complete ? "已记录" : "读写缺失";
        if (event.missingBefore)
            status = QString("前缺 %1 条").arg(event.missingBefore) + (event.complete ? "" : " · 读写缺失");
        auto* row = new QTreeWidgetItem(events_, {str(describe(event.id)), str(hex(event.pc)), mapping,
            status, join(event.reads), join(event.writes), sources.join("   ")});
        if (!event.instruction)
            row->setForeground(2, QColor("#efbc78"));
        if (!event.complete || event.missingBefore)
            row->setForeground(3, QColor("#efbc78"));
        row->setForeground(6, QColor(uncertain ? "#efbc78" : "#69e3cf"));
        row->setData(0, Qt::UserRole, QVariant::fromValue<qulonglong>(rows_.size()));
        for (int col = 2; col <= 6; ++col)
            row->setToolTip(col, row->text(col));
        rows_.push_back(row);
    }
    sequence_->clear();
    title_->setText("按线程和序号定位已记录的事件");
    filter();
}

void Replay::filter(bool selectFirst)
{
    const bool all = threads_->currentIndex() == 0;
    sequence_->setEnabled(!all);
    QTreeWidgetItem* first = nullptr;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const bool hide = !all && trace_.events[i].id.thread != threads_->currentData().toUInt();
        rows_[i]->setHidden(hide);
        if (!hide && !first)
            first = rows_[i];
    }
    if (selectFirst) {
        events_->setCurrentItem(first);
        showEvent();
    }
}

void Replay::seek(EventId id)
{
    if (!trace_.find(id))
        return;
    const QSignalBlocker block(threads_);
    threads_->setCurrentIndex(threads_->findData(id.thread));
    filter(false);
    sequence_->setText(QString::number(id.sequence));
    jump();
    events_->scrollToItem(events_->currentItem(), QAbstractItemView::PositionAtCenter);
}

void Replay::jump()
{
    bool ok = false;
    const auto seq = sequence_->text().toULongLong(&ok);
    const auto pos = trace_.find({threads_->currentData().toUInt(), seq});
    if (threads_->currentIndex() <= 0 || !ok || !pos) {
        title_->setText("请选择线程并输入已记录的序号，缺失事件无法回放");
        return;
    }
    events_->setCurrentItem(rows_.at(*pos));
    showEvent();
}

void Replay::showEvent()
{
    if (!events_->currentItem())
        return;
    const auto index = events_->currentItem()->data(0, Qt::UserRole).toULongLong();
    const auto& event = trace_.events.at(index);
    title_->setText(str(trace_.run + "  /  " + trace_.module + "@" + trace_.version + "  ·  "
                        + describe(event.id)) + (event.instruction ? "" : "  ·  无静态定位"));
    if (event.instruction && locate)
        locate(*event.instruction);
}

void Replay::moveBy(int delta)
{
    if (!events_->currentItem())
        return;
    auto index = events_->indexOfTopLevelItem(events_->currentItem()) + delta;
    while (index >= 0 && index < events_->topLevelItemCount()) {
        auto* row = events_->topLevelItem(index);
        if (!row->isHidden()) {
            events_->setCurrentItem(row);
            return;
        }
        index += delta;
    }
}
