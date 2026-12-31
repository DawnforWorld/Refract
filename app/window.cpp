#include "window.hpp"
#include "graph.hpp"
#include "replay.hpp"

#include <spdlog/spdlog.h>

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLineEdit>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QTabWidget>
#include <QTreeWidget>

#include <algorithm>

using namespace refract;

namespace {
QString str(const std::string& text) { return QString::fromStdString(text); }

QByteArray readFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error(file.errorString().toStdString());
    constexpr auto limit = 128 * 1024 * 1024;
    const auto bytes = file.read(limit + 1);
    if (bytes.size() > limit)
        throw std::invalid_argument("文件超过 128 MiB");
    if (file.error() != QFileDevice::NoError)
        throw std::runtime_error(file.errorString().toStdString());
    return bytes;
}

void writeFile(const QString& path, const std::string& data)
{
    if (data.size() > 128 * 1024 * 1024)
        throw std::invalid_argument("项目超过 128 MiB，无法保存");
    QSaveFile file(path);
    const auto length = static_cast<qint64>(data.size());
    if (!file.open(QIODevice::WriteOnly) || file.write(data.data(), length) != length || !file.commit())
        throw std::runtime_error(file.errorString().toStdString());
}

QString savePath(QWidget* parent, const QString& title, const QString& suffix, const QString& source)
{
    auto path = QFileDialog::getSaveFileName(parent, title, {}, "Refract (*." + suffix + ")");
    if (path.isEmpty())
        return {};
    if (!path.endsWith("." + suffix, Qt::CaseInsensitive)) {
        path += "." + suffix;
        if (QFileInfo::exists(path) && QMessageBox::question(parent, title, "覆盖 " + path + "？")
                != QMessageBox::Yes)
            return {};
    }
    if (!source.isEmpty() && QFileInfo(path) == QFileInfo(source))
        throw std::invalid_argument("不能覆盖原始输入");
    return path;
}

QString passTitle(const std::string& pass)
{
    if (pass == "demo.review.describe") return "只读检查";
    if (pass == "core.ir.constant-propagation") return "常量传播";
    if (pass == "core.ir.constant-folding") return "常量折叠";
    return str(pass);
}
} // namespace

Window::Window(QWidget* parent) : QMainWindow(parent)
{
    setup();
    refresh();
}

void Window::attempt(const Action& action)
{
    try {
        action();
    } catch (const std::exception& ex) {
        spdlog::warn("{}", ex.what());
        QMessageBox::warning(this, "操作未完成", QString::fromUtf8(ex.what()));
    }
}

void Window::replace(Session next)
{
    QScopedValueRollback guard(refreshing_, true);
    session_ = std::move(next);
    dirty_ = false;
    projectFile_.clear();
    sourceFile_.clear();
    nodes_.clear();
    history_->clear();
    compareTo_->clear();
    code_->clear();
    replay_->setTrace({});
    tabs_->setCurrentIndex(0);
    draft_ = choices_.front();
    profiles_->setCurrentIndex(0);
    refresh();
    spdlog::info("Opened {} ({} snapshots)", session_.name(), session_.size());
}

void Window::open(const QString& path, std::optional<std::uint32_t> rva)
{
    const auto contents = readFile(path);
    if (path.endsWith(".refract", Qt::CaseInsensitive)) {
        replace(Session::load(contents.toStdString()));
        projectFile_ = path;
        return;
    }
    const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(contents.constData()),
                                 static_cast<std::size_t>(contents.size()));
    const auto file = QFileInfo(path);
    replace(Session(decode(bytes, rva), file.fileName().toStdString()));
    sourceFile_ = file.absoluteFilePath();
}

void Window::openTrace(const QString& path)
{
    replay_->setTrace(parseTrace(readFile(path).toStdString(), *session_.at(0).function));
    tabs_->setCurrentWidget(replay_);
}

void Window::loadSample(int index)
{
    if (!index)
        replace(Session(integerExample(), "整数表达式"));
    else
        replace(Session(decode(examplePe(index == 1 ? Architecture::x86 : Architecture::x64)),
                        index == 1 ? "PE32 菱形图" : "PE32+ 菱形图"));
}

bool Window::saveProject()
{
    auto path = projectFile_;
    if (path.isEmpty())
        path = savePath(this, "保存项目", "refract", sourceFile_);
    if (path.isEmpty())
        return false;
    writeFile(path, session_.save());
    dirty_ = false;
    projectFile_ = path;
    setWindowModified(false);
    detail_->setText("已保存  " + path);
    return true;
}

bool Window::allowReplace()
{
    if (!dirty_)
        return true;
    const auto choice = QMessageBox::question(this, "未保存的实验", "保存当前实验历史？",
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    return choice == QMessageBox::Discard || (choice == QMessageBox::Save && saveProject());
}

void Window::closeEvent(QCloseEvent* event)
{
    event->ignore();
    attempt([&] { if (allowReplace()) event->accept(); });
}

void Window::importPlan()
{
    const auto path = QFileDialog::getOpenFileName(this, "导入方案", {}, "JSON (*.json)");
    if (path.isEmpty())
        return;
    auto plan = importProfile(readFile(path).toStdString());
    if (auto issue = session_.registry().missing(plan); !issue.empty())
        throw std::invalid_argument(issue);
    choices_.push_back(plan);
    profiles_->addItem(str(plan.id) + "  " + str(plan.version));
    activate(profiles_->count() - 1);
}

void Window::savePlan()
{
    auto copy = draft_;
    bool ok = false;
    const auto id = QInputDialog::getText(this, "另存为方案", "方案 ID", QLineEdit::Normal,
                                          str(copy.id) + "-copy", &ok).trimmed();
    if (!ok || id.isEmpty())
        return;
    copy.id = id.toStdString();
    for (const auto& existing : choices_)
        if (existing.id == copy.id)
            throw std::invalid_argument("方案 ID 已存在");
    const auto path = savePath(this, "保存分析方案", "json", sourceFile_);
    if (path.isEmpty())
        return;
    writeFile(path, exportProfile(copy));
    choices_.push_back(copy);
    profiles_->addItem(id);
    activate(profiles_->count() - 1);
}

void Window::activate(int index)
{
    draft_ = choices_.at(index);
    session_.begin(0, draft_);
    dirty_ = true;
    refresh();
}

void Window::recommend()
{
    const auto result = session_.registry().recommend(*session_.at(0).function, choices_, autoRun_->isChecked());
    QStringList lines;
    for (std::size_t i = 0; i < choices_.size(); ++i) {
        const auto& evidence = result.evidence[i];
        lines << QString("%1  ·  %2  ·  %3  ·  %4").arg(str(choices_[i].id),
            str(choices_[i].rule), evidence.matches ? "匹配" : "未匹配", str(evidence.reason));
    }
    if (result.run) {
        draft_ = choices_.at(*result.run);
        session_.begin(0, draft_, true);
        run(false);
        lines << "已运行唯一匹配的方案 " + str(draft_.id);
    } else {
        session_.select(0);
        refresh();
        lines << (autoRun_->isChecked() ? "没有唯一匹配，保留基础结果" : "已关闭自动运行，保留基础结果");
    }
    report_->setPlainText(lines.join("\n"));
    tabs_->setCurrentIndex(1);
}

void Window::changeOrder(int delta)
{
    const auto index = steps_->currentRow();
    const auto other = index + delta;
    if (index >= 0 && other >= 0 && other < steps_->count()) {
        std::swap(draft_.steps.at(index), draft_.steps.at(other));
        refreshSteps(other);
    }
}

void Window::addPass(const std::string& pass)
{
    if (draft_.steps.size() >= 128)
        throw std::invalid_argument("最多 128 步");
    const auto& registry = session_.registry();
    const auto& capability = registry.passes.at(pass).capability;
    draft_.dependencies.try_emplace(capability, registry.installed.at(capability));
    std::string id;
    int i = 0;
    do {
        id = "step-" + std::to_string(++i);
    } while (std::ranges::any_of(draft_.steps, [&](const Step& step) { return step.id == id; }));
    draft_.steps.push_back({id, pass});
    refreshSteps(static_cast<int>(draft_.steps.size()) - 1);
}

void Window::refreshSteps(int row)
{
    QScopedValueRollback guard(refreshing_, true);
    steps_->clear();
    const auto& snap = session_.current();
    const auto next = snap.plan == draft_ ? snap.next : 0;
    for (std::size_t i = 0; i < draft_.steps.size(); ++i) {
        const auto& step = draft_.steps[i];
        auto* item = new QListWidgetItem(QString("%1   %2   %3").arg(i + 1, 2, 10, QChar('0'))
            .arg(passTitle(step.pass), i < next ? "✓" : i == next ? "◀" : ""), steps_);
        item->setCheckState(step.enabled ? Qt::Checked : Qt::Unchecked);
        item->setToolTip(str(step.id + " · " + step.pass));
        if (i == next)
            item->setForeground(QColor("#69e3cf"));
    }
    steps_->setCurrentRow(row >= 0 ? row : std::min(static_cast<int>(next), steps_->count() - 1));
}

void Window::run(bool one, bool restart, bool cache)
{
    const auto& current = session_.current();
    const auto oldSize = session_.size();
    try {
        if (restart || !current.plan || current.plan != draft_) {
            auto source = session_.cursor();
            // Reordering a running plan starts at its input. Explicit branches
            // and user edits instead take the selected version as their input.
            if (!restart && current.plan) {
                while (session_.at(source).next && !session_.at(source).edit)
                    source = session_.at(source).parent.value();
                if (!session_.at(source).next && !session_.at(source).edit)
                    source = session_.at(source).parent.value();
            }
            session_.begin(source, draft_);
        }
        if (one)
            session_.step(cache);
        else
            session_.finish(cache);
    } catch (...) {
        dirty_ |= oldSize != session_.size();
        refresh();
        throw;
    }
    dirty_ |= oldSize != session_.size();
    refresh();
    spdlog::info("Snapshot #{}: {}", session_.cursor(), session_.current().detail);
}

void Window::refresh()
{
    QScopedValueRollback guard(refreshing_, true);
    const auto& snap = session_.current();
    const auto& f = *snap.function;
    setWindowTitle(str(session_.name()) + "[*]  ·  Refract");
    setWindowModified(dirty_);
    if (snap.plan) {
        draft_ = *snap.plan;
        const auto it = std::ranges::find(choices_, draft_);
        profiles_->setCurrentIndex(it == choices_.end() ? -1 : static_cast<int>(it - choices_.begin()));
        profiles_->setPlaceholderText(str(draft_.id) + "  ·  自定义");
    }
    refreshSteps();
    refreshHistory();
    summary_->setText(QString("%1    /    %2    ·    %3 / %4 块可达    ·    #%5")
        .arg(f.arch == Architecture::x64 ? "x64" : "x86", str(hex(f.entry)))
        .arg(snap.analysis->reachable.size()).arg(f.blocks.size()).arg(session_.cursor()));
    refreshCode();
    refreshSsa();
    compare();

    QStringList lines;
    if (snap.plan) {
        lines << str(snap.plan->id + "@" + snap.plan->version + "    " + snap.plan->rule);
        for (const auto& [capability, version] : snap.plan->dependencies)
            lines << str(capability + "@" + version);
        if (auto issue = session_.registry().missing(*snap.plan); !issue.empty())
            lines << "无法重跑  " + str(issue);
    }
    QStringList trace;
    for (auto id = std::optional<Id>(session_.cursor()); id; id = session_.at(*id).parent) {
        const auto& step = session_.at(*id);
        trace.prepend(QString("#%1   %2   %3   %4 μs  %5").arg(*id).arg(str(step.action), str(step.detail))
            .arg(step.elapsedUs).arg(step.cached ? "缓存" : ""));
    }
    report_->setPlainText((lines + trace).join("\n"));
    detail_->setText(QString("#%1   %2   ·   %3   ·   %4 μs  %5").arg(session_.cursor())
        .arg(str(snap.action), str(snap.detail)).arg(snap.elapsedUs).arg(snap.cached ? "缓存命中" : ""));
}

void Window::refreshHistory()
{
    while (nodes_.size() < session_.size()) {
        const auto id = nodes_.size();
        const auto& snap = session_.at(id);
        auto* item = snap.parent ? new QTreeWidgetItem(nodes_.at(*snap.parent)) : new QTreeWidgetItem(history_);
        auto title = QString("#%1  ").arg(id);
        if (snap.plan)
            title += str(snap.plan->id) + "  /  ";
        if (snap.edit || (snap.action == "Edit" && !snap.next))
            title += "用户假设";
        else if (!snap.parent)
            title += "原始输入";
        else if (snap.plan && snap.next) {
            const auto& step = snap.plan->steps.at(snap.next - 1);
            title += passTitle(step.pass);
            title += !step.enabled ? "  已禁用" : snap.changed ? "  Δ" : "  无改动";
        } else
            title += snap.action == "Auto" ? "自动" : "手动";
        item->setText(0, title);
        item->setData(0, Qt::UserRole, QVariant::fromValue<qulonglong>(id));
        item->setToolTip(0, str(snap.detail));
        if (snap.changed)
            item->setForeground(0, QColor("#69e3cf"));
        if (item->parent())
            item->parent()->setExpanded(true);
        nodes_.push_back(item);
        compareTo_->addItem(title);
    }
    history_->setCurrentItem(nodes_.at(session_.cursor()));
    history_->scrollToItem(history_->currentItem());
}
