#include "window.hpp"
#include "graph.hpp"
#include "replay.hpp"
#include "browser.hpp"

#include <spdlog/spdlog.h>

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLineEdit>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QTabWidget>
#include <QTreeWidget>

#include <algorithm>

using namespace refract;

namespace {
QString str(const std::string& text) { return QString::fromStdString(text); }

QByteArray readFile(const QString& path, qint64 limit = 128 * 1024 * 1024)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        throw std::runtime_error(file.errorString().toStdString());
    const auto bytes = file.read(limit + 1);
    if (bytes.size() > limit)
        throw std::invalid_argument("文件过大");
    if (file.error() != QFileDevice::NoError)
        throw std::runtime_error(file.errorString().toStdString());
    return bytes;
}

void writeFile(const QString& path, const std::string& data)
{
    if (data.size() > 256 * 1024 * 1024)
        throw std::invalid_argument("项目超过 256 MiB，无法保存");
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
    if (pass == "core.native.inspect") return "指令与出口统计";
    if (pass == "core.native.identities") return "整数恒等式";
    if (pass == "core.native.propagate") return "跨块常量传播";
    if (pass == "core.native.branches") return "判定条件分支";
    if (pass == "core.ir.constant-propagation") return "常量传播";
    if (pass == "core.ir.constant-folding") return "常量折叠";
    return str(pass);
}
} // namespace

Window::Window(QWidget* parent) : QMainWindow(parent)
{
    choices_.push_back(nativeProfile());
    setup();
    browser_->attach(nullptr);
    showPage();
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

void Window::replace(Workspace next)
{
    QScopedValueRollback guard(refreshing_, true);
    workspace_ = std::move(next);
    simulationInput_->clear();
    dirty_ = false;
    projectFile_.clear();
    sourceFile_.clear();
    browser_->attach(workspace_.module());
    tabs_->setCurrentIndex(0);
    showPage();
    spdlog::info("Opened {} ({} snapshots)", session_.name(), session_.size());
}

void Window::rememberPage()
{
    workspace_.page().draft = draft_;
    workspace_.page().baseline = static_cast<Id>(std::max(0, compareTo_->currentIndex()));
}

void Window::showPage()
{
    QScopedValueRollback guard(refreshing_, true);
    nodes_.clear();
    history_->clear();
    compareTo_->clear();
    rows_.clear();
    code_->clear();
    const auto& page = workspace_.page();
    tabs_->setTabVisible(tabs_->indexOf(signaturePage_), workspace_.module() != nullptr);
    tabs_->setTabVisible(tabs_->indexOf(layoutPage_), workspace_.module() != nullptr);
    tabs_->setTabVisible(tabs_->indexOf(stackPage_), workspace_.module() != nullptr);
    tabs_->setTabVisible(tabs_->indexOf(simulationPage_), workspace_.module() != nullptr);
    const auto selected = page.instruction;
    replay_->setTrace(page.trace.empty() ? Trace{} : parseTrace(page.trace, *session_.at(0).function));
    const int defaultPlan = workspace_.module() ? 2 : 0;
    draft_ = choices_.at(defaultPlan);
    profiles_->setCurrentIndex(defaultPlan);
    back_->setEnabled(workspace_.canBack());
    forward_->setEnabled(workspace_.canForward());
    go_->setEnabled(workspace_.module() != nullptr);
    workspace_.focus(selected);
    refresh();
    if (page.draft) {
        draft_ = *page.draft;
        const auto plan = std::ranges::find(choices_, draft_);
        profiles_->setPlaceholderText(str(draft_.id) + "  ·  自定义");
        profiles_->setCurrentIndex(plan == choices_.end() ? -1 : static_cast<int>(plan - choices_.begin()));
        refreshSteps();
    }
    compareTo_->setCurrentIndex(static_cast<int>(page.baseline));
    compare();
}

void Window::open(const QString& path, std::optional<std::uint32_t> rva)
{
    if (path.endsWith(".refract", Qt::CaseInsensitive)) {
        replace(Workspace::load(readFile(path, 256 * 1024 * 1024).toStdString()));
        projectFile_ = path;
        return;
    }
    const auto contents = readFile(path);
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(contents.constData());
    const auto file = QFileInfo(path);
    replace(Workspace::open(Bytes(bytes, bytes + contents.size()), file.fileName().toStdString(), rva));
    sourceFile_ = file.absoluteFilePath();
}

void Window::openTrace(const QString& path)
{
    auto text = readFile(path).toStdString();
    replay_->setTrace(parseTrace(text, *session_.at(0).function));
    workspace_.page().trace = std::move(text);
    markDirty();
    tabs_->setCurrentWidget(replay_);
}

void Window::loadSample(int index)
{
    if (!index)
        replace(Workspace(Session(integerExample(), "整数表达式")));
    else
        replace(Workspace::open(examplePe(index == 1 ? Architecture::x86 : Architecture::x64),
                                index == 1 ? "PE32 菱形图" : "PE32+ 菱形图"));
}

bool Window::saveProject(bool forceDialog)
{
    auto path = forceDialog ? QString{} : projectFile_;
    if (path.isEmpty())
        path = savePath(this, "保存项目", "refract", sourceFile_);
    if (path.isEmpty())
        return false;
    saveAs(path);
    return true;
}

void Window::saveAs(const QString& path)
{
    if (pathInUse_ && pathInUse_(path))
        throw std::invalid_argument("目标项目已在另一个标签中打开");
    if (!path.endsWith(".refract", Qt::CaseInsensitive)
        || (!sourceFile_.isEmpty() && QFileInfo(path) == QFileInfo(sourceFile_)))
        throw std::invalid_argument("保存时请选择独立的 .refract 文件");
    rememberPage();
    writeFile(path, workspace_.save());
    dirty_ = false;
    projectFile_ = path;
    setWindowModified(false);
    detail_->setText("已保存  " + path);
    if (onSaved_)
        onSaved_(path);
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

void Window::setupLayout()
{
    layoutPage_ = new QWidget;
    auto* pane = new QVBoxLayout(layoutPage_);
    pane->setContentsMargins(0, 4, 0, 0);
    auto* controls = new QHBoxLayout;
    layoutInfo_ = new QLabel;
    layoutInfo_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    layoutInfo_->setTextFormat(Qt::PlainText);
    controls->addWidget(layoutInfo_, 1);
    controls->addWidget(button("编辑配置", "editLayout", [this] { editLayout(); }));
    controls->addWidget(button("导入配置", "importLayout", [this] {
        const auto path = QFileDialog::getOpenFileName(this, "替换当前项目的布局配置", {}, "JSON (*.json)");
        if (!path.isEmpty())
            openLayout(path);
    }));
    controls->addWidget(button("导出", "exportLayout", [this] {
        auto json = workspace_.module()->layout();
        if (json.empty())
            throw std::invalid_argument("请先编辑或导入布局配置");
        const auto path = savePath(this, "导出布局配置", "json", sourceFile_);
        if (!path.isEmpty())
            writeFile(path, QJsonDocument::fromJson(QByteArray::fromStdString(json)).toJson().toStdString());
    }));
    controls->addWidget(button("撤销配置", "clearLayout", [this] {
        workspace_.module()->clearLayout();
        layoutChanged();
    }));
    pane->addLayout(controls);
    accesses_ = new QTreeWidget;
    accesses_->setObjectName("accesses");
    accesses_->setHeaderLabels({"指令", "操作", "对象 / 字段", "类型", "直接使用", "静态依据"});
    accesses_->setRootIsDecorated(false);
    accesses_->setAlternatingRowColors(true);
    accesses_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    accesses_->setToolTip("双击定位字段指令，双击直接使用列定位首个使用点。");
    connect(accesses_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* row, int column) {
        const auto to = row->data(column == 4 && !row->text(4).isEmpty() ? 4 : 0, Qt::UserRole).toULongLong();
        if (rows_.contains(to)) {
            code_->setCurrentItem(rows_.at(to));
            code_->scrollToItem(rows_.at(to));
        }
    });
    pane->addWidget(accesses_);
    tabs_->addTab(layoutPage_, "字段访问");
}

void Window::openLayout(const QString& path)
{
    auto* module = workspace_.module();
    if (!module)
        throw std::invalid_argument("请先打开 PE");
    module->setLayout(readFile(path, 1024 * 1024).toStdString());
    layoutChanged();
}

void Window::editLayout()
{
    auto* module = workspace_.module();
    const auto existing = module->layout();
    QDialog dialog(this);
    dialog.setWindowTitle("平台与类型配置");
    auto* pane = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(QString("当前函数 RVA  %1  ·  %2\n仅在目标为 Windows 用户态时采用线程模板。"
        "字段偏移和函数 RVA 用十进制，位宽用 bits 指定。")
        .arg(workspace_.location().function - module->image().base)
        .arg(module->image().arch == Architecture::x64 ? "x64" : "x86"));
    hint->setWordWrap(true);
    pane->addWidget(hint);
    auto* editor = new QPlainTextEdit;
    editor->setObjectName("layoutText");
    const auto config = existing.empty() ? module->layoutTemplate() : existing;
    editor->setPlainText(QString::fromUtf8(QJsonDocument::fromJson(QByteArray::fromStdString(config)).toJson()));
    pane->addWidget(editor);
    auto* error = new QLabel;
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    error->setStyleSheet("color: #ff9ba8");
    pane->addWidget(error);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        try {
            module->setLayout(editor->toPlainText().toStdString());
            dialog.accept();
        } catch (const std::exception& e) {
            error->setText(QString::fromUtf8(e.what()));
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    pane->addWidget(buttons);
    dialog.resize(710, 580);
    if (dialog.exec() == QDialog::Accepted)
        layoutChanged();
}

void Window::layoutChanged()
{
    markDirty();
    refreshFields();
    updateSymbols();
    tabs_->setCurrentWidget(layoutPage_);
}

void Window::setupSignatures()
{
    signaturePage_ = new QWidget;
    auto* pane = new QVBoxLayout(signaturePage_);
    pane->setContentsMargins(0, 4, 0, 0);
    auto* controls = new QHBoxLayout;
    signatureInfo_ = new QLabel;
    signatureInfo_->setTextFormat(Qt::PlainText);
    signatureInfo_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    controls->addWidget(signatureInfo_, 1);
    controls->addWidget(button("收录当前函数", "addSignature", [this] { addSignature(); }));
    controls->addWidget(button("导入签名", "importSignatures", [this] {
        const auto path = QFileDialog::getOpenFileName(this, "合并相同构建配置的签名库", {}, "JSON (*.json)");
        if (!path.isEmpty())
            openSignatures(path);
    }));
    controls->addWidget(button("导出", "exportSignatures", [this] {
        const auto data = workspace_.module()->exportSignatures();
        const auto path = savePath(this, "导出签名库", "json", sourceFile_);
        if (!path.isEmpty())
            writeFile(path, data);
    }));
    controls->addWidget(button("移除库", "clearSignatures", [this] {
        if (workspace_.module()->signatureCount() && QMessageBox::question(this, "移除当前签名库",
                "从此项目移除所有签名？手工名称与外部文件将保留。") == QMessageBox::Yes) {
            workspace_.module()->clearSignatures();
            signaturesChanged();
        }
    }));
    pane->addLayout(controls);
    candidates_ = new QTreeWidget;
    candidates_->setObjectName("candidates");
    candidates_->setHeaderLabels({"位置", "候选名", "库 / 版本", "匹配依据", "函数原型"});
    candidates_->setRootIsDecorated(false);
    candidates_->setAlternatingRowColors(true);
    candidates_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    candidates_->setToolTip("双击采用并锁定候选名称。F2 清空手工名以恢复原名或唯一候选。");
    connect(candidates_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* row) {
        attempt([&] {
            auto* module = workspace_.module();
            const auto va = row->data(0, Qt::UserRole).toULongLong();
            const auto name = row->text(1).toStdString();
            if (module->names().contains(va) && QMessageBox::question(this, "手工名称",
                    "用所选候选名替换当前手工名称？") != QMessageBox::Yes)
                return;
            module->rename(va, name);
            signaturesChanged();
        });
    });
    pane->addWidget(candidates_);
    tabs_->addTab(signaturePage_, "静态库签名");
    browser_->onIndex = [this] {
        updateSymbols();
        updateSignatures();
    };
}

void Window::openSignatures(const QString& path)
{
    auto* module = workspace_.module();
    if (!module)
        throw std::invalid_argument("请先打开 PE");
    module->importSignatures(readFile(path, 16 * 1024 * 1024).toStdString());
    signaturesChanged();
}

void Window::signaturesChanged()
{
    markDirty();
    browser_->refreshList();
    updateSymbols();
    inspect();
    tabs_->setCurrentWidget(signaturePage_);
}

void Window::addSignature()
{
    auto* module = workspace_.module();
    const auto entry = workspace_.location().function;
    if (!module->signatureLength(entry))
        throw std::invalid_argument("仅支持字节连续、出口已解析且含返回指令的函数。");
    QDialog dialog(this);
    dialog.setWindowTitle("从原始函数生成精确签名");
    auto* form = new QFormLayout(&dialog);
    QLineEdit name(str(module->name(entry))), prototype, library, version, build(str(module->signatureBuild()));
    name.setObjectName("signatureName");
    prototype.setObjectName("signaturePrototype");
    library.setObjectName("signatureLibrary");
    version.setObjectName("signatureVersion");
    build.setObjectName("signatureBuild");
    build.setReadOnly(!module->signatureBuild().empty());
    build.setPlaceholderText("例如 MSVC 2022 Release");
    form->addRow("函数名", &name);
    form->addRow("原型（选填）", &prototype);
    form->addRow("库名称", &library);
    form->addRow("库版本", &version);
    form->addRow("构建配置", &build);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    dialog.resize(490, dialog.sizeHint().height());
    if (dialog.exec() == QDialog::Accepted) {
        const auto text = [](const QLineEdit& edit) { return edit.text().trimmed().toStdString(); };
        module->addSignature(entry, {text(name), text(prototype), text(library), text(version)}, text(build));
        signaturesChanged();
    }
}

void Window::updateSignatures()
{
    candidates_->clear();
    const auto* module = workspace_.module();
    if (!module || !code_->currentItem())
        return;
    const auto entry = workspace_.location().function;
    const auto status = QString("%1 条签名  ·  %2  ·  当前函数 %3")
        .arg(module->signatureCount()).arg(module->signatureCount() ? str(module->signatureBuild()) : "未导入")
        .arg(module->signatureLength(entry) ? QString("%1 字节").arg(module->signatureLength(entry)) : "不适合精确匹配");
    signatureInfo_->setText(status);
    signatureInfo_->setToolTip(status + "\n左侧切换到“库候选”可查看全模块匹配。双击候选行可锁定名称。");
    const auto show = [&](Address va, const QString& title) {
        const auto& matches = module->candidates(va);
        const auto size = module->signatureLength(va);
        const auto label = module->names().contains(va) ? "手工名优先" : module->usesSignature(va) ? "唯一候选"
            : matches.size() > 1 ? "存在歧义" : size < 12 ? "短函数" : "导出名优先";
        for (const auto& candidate : matches) {
            auto* row = new QTreeWidgetItem(candidates_, {title + "  " + str(hex(va)), str(candidate.name),
                str(candidate.library + " " + candidate.version),
                QString("%1 字节相同 · %2").arg(size).arg(label), str(candidate.prototype)});
            row->setData(0, Qt::UserRole, QVariant::fromValue<qulonglong>(va));
            row->setForeground(1, QColor("#69e3cf"));
            row->setToolTip(4, str(candidate.prototype));
        }
    };
    show(entry, "当前");
    if (const auto it = refs_.find(selected().address); it != refs_.end() && it->second.to != entry)
        show(it->second.to, "目标");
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
    findChild<QWidget*>("inspectorPane")->show();
    tabs_->setCurrentWidget(report_);
}

void Window::changeOrder(int delta)
{
    const auto index = steps_->currentRow();
    const auto other = index + delta;
    if (index >= 0 && other >= 0 && other < steps_->count()) {
        std::swap(draft_.steps.at(index), draft_.steps.at(other));
        markDirty();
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
    markDirty();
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
    summary_->setProperty("details", summary_->text());
    summary_->setToolTip({});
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
