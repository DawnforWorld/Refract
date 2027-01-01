#include "window.hpp"
#include "browser.hpp"
#include "graph.hpp"

#include <QApplication>
#include <QClipboard>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTreeWidget>

#include <algorithm>

using namespace refract;

namespace {
QString str(const std::string& text) { return QString::fromStdString(text); }
} // namespace

void Window::markDirty()
{
    dirty_ = true;
    setWindowModified(true);
}

void Window::setupNavigation()
{
    browser_->onJump = [this](Address va, std::optional<Address> owner) {
        attempt([&] { navigate(va, owner); });
    };
    browser_->onReferences = [this](Address va) { showReferences(va); };
    browser_->onRename = [this](Address va) { attempt([&] { annotate(va, false); }); };
    code_->setContextMenuPolicy(Qt::ActionsContextMenu);
    const auto command = [this](const QString& title, const QKeySequence& key, Action action) {
        auto* item = new QAction(title, code_);
        item->setShortcut(key);
        item->setShortcutContext(Qt::WidgetShortcut);
        connect(item, &QAction::triggered, this, [this, action] { attempt(action); });
        code_->addAction(item);
        return item;
    };
    command("跟随调用或跳转", QKeySequence(Qt::Key_Return), [this] { follow(); });
    command("查看交叉引用", QKeySequence("X"), [this] { showReferences(selected().address); });
    command("重命名 / 恢复原名", QKeySequence("F2"), [this] { annotate(selected().address, false); });
    command("编辑注释", QKeySequence(Qt::Key_Semicolon), [this] { annotate(selected().address, true); });
    command("添加 / 移除书签", QKeySequence("Ctrl+B"), [this] { toggleBookmark(); });
    command("查找指令", QKeySequence::Find, [this] { findInstruction(); });
    command("复制地址与汇编", QKeySequence::Copy, [this] {
        const auto& inst = selected();
        QApplication::clipboard()->setText(str(hex(inst.address) + "  " + inst.assembly));
    })->setObjectName("copyInstruction");
    connect(code_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem*, int column) {
        attempt([&] {
            if (column == 3 && !selected().exits.empty() && selected().exits.front().target)
                navigate(*selected().exits.front().target, workspace_.location().function);
            else
                follow();
        });
    });
    code_->setToolTip("双击跟随目标 · 右键查看引用、命名、注释、书签与查找");
}

void Window::navigate(Address va, std::optional<Address> function)
{
    const auto previous = workspace_.location();
    auto* module = workspace_.module();
    if (!function && rows_.contains(va))
        function = previous.function;
    if (!function && module)
        function = module->containing(va);
    rememberPage();
    workspace_.navigate(function.value_or(va), va);
    if (workspace_.location().function != previous.function) {
        showPage();
        browser_->refreshList();
    } else {
        code_->setCurrentItem(rows_.at(va));
        back_->setEnabled(workspace_.canBack());
        forward_->setEnabled(workspace_.canForward());
    }
    code_->setFocus();
    code_->scrollToItem(code_->currentItem(), QAbstractItemView::PositionAtCenter);
}

void Window::moveHistory(bool forward)
{
    rememberPage();
    if (forward ? workspace_.forward() : workspace_.back()) {
        showPage();
        code_->setFocus();
    }
}

void Window::jumpDialog()
{
    const auto* module = workspace_.module();
    if (!module)
        return;
    const auto& image = module->image();
    bool ok = false;
    const auto text = QInputDialog::getText(this, "跳转",
        "十六进制地址，例如 va:140001000、rva:1000 或 file:400\n直接输入默认为 VA，使用 entry:1000 按 RVA 新建函数",
        QLineEdit::Normal, "rva:" + str(hex(selected().address - image.base)), &ok).trimmed().toLower();
    if (!ok)
        return;
    const auto kind = text.contains(':') ? text.section(':', 0, 0) : "va";
    const auto value = text.section(':', -1).trimmed().toULongLong(&ok, 16);
    if (!ok || text.count(':') > 1 || text.contains('-'))
        throw std::invalid_argument("地址格式错误");
    auto va = value;
    if (kind == "file") {
        auto mapped = image.address(value);
        if (!mapped)
            throw std::invalid_argument("该文件偏移没有唯一映射");
        va = *mapped;
    } else if (kind == "rva" || kind == "entry") {
        if (value >= image.imageSize)
            throw std::invalid_argument("RVA 超出映像");
        va = image.base + value;
    } else if (kind != "va")
        throw std::invalid_argument("不支持的地址格式");
    if (!image.isCode(va) && image.offset(va))
        return showReferences(va);
    navigate(va, kind == "entry" ? std::optional<Address>(va) : std::nullopt);
}

void Window::showReferences(Address target)
{
    findChild<QWidget*>("inspectorPane")->show();
    browser_->showReferences(target, workspace_.location().function, true);
}

void Window::follow()
{
    const auto addr = selected().address;
    const auto* module = workspace_.module();
    if (!module || !refs_.contains(addr))
        return;
    const auto& ref = refs_.at(addr);
    const auto dest = ref.to;
    if (!module->image().isCode(dest)) {
        showReferences(dest);
        return;
    }
    if (ref.kind == ReferenceKind::call && module->functions().contains(dest))
        navigate(dest, dest);
    else
        navigate(dest);
}

void Window::findInstruction()
{
    bool ok = false;
    auto query = QInputDialog::getText(this, "查找下一条", "地址、字节、汇编、IR、符号或注释",
                                      QLineEdit::Normal, lastSearch_, &ok).trimmed();
    if (!ok || query.isEmpty())
        return;
    lastSearch_ = query;
    const auto start = code_->indexOfTopLevelItem(code_->currentItem());
    const auto count = code_->topLevelItemCount();
    for (int i = 1; i <= count; ++i) {
        auto* row = code_->topLevelItem((start + i) % count);
        for (int column = 0; column < code_->columnCount(); ++column)
            if (row->text(column).contains(query, Qt::CaseInsensitive)) {
                code_->setCurrentItem(row);
                code_->scrollToItem(row, QAbstractItemView::PositionAtCenter);
                return;
            }
    }
    detail_->setText("当前函数未找到  " + query);
}

void Window::annotate(Address address, bool comment)
{
    auto* module = workspace_.module();
    if (!module)
        return;
    const auto& annotations = comment ? module->comments() : module->names();
    const auto original = annotations.contains(address) ? str(annotations.at(address)) : QString{};
    bool ok = false;
    const auto input = QInputDialog::getText(this, comment ? "指令注释" : "符号命名",
        str(hex(address)) + "  ·  " + (comment ? "留空删除" : "留空恢复原名"),
        QLineEdit::Normal, original, &ok).trimmed();
    if (!ok || original == input)
        return;
    if (comment)
        module->comment(address, input.toStdString());
    else
        module->rename(address, input.toStdString());
    markDirty();
    browser_->refreshList();
    updateSymbols();
    inspect();
}

void Window::toggleBookmark()
{
    if (auto* module = workspace_.module()) {
        auto va = selected().address;
        module->bookmark(va, !module->bookmarks().contains(va));
        markDirty();
        browser_->refreshList();
        updateSymbols();
    }
}

void Window::updateSymbols()
{
    refs_.clear();
    auto* module = workspace_.module();
    code_->setColumnHidden(4, !module);
    if (!module)
        return;
    const auto entry = workspace_.location().function;
    for (const auto& ref : module->outgoing(entry))
        refs_[ref.from] = ref;
    const auto& img = module->image();
    summary_->setText(str(module->name(entry)) + "   /   " + summary_->property("details").toString());
    summary_->setToolTip(str(module->name(entry) + "  ·  RVA " + hex(entry - img.base)
        + "  ·  " + module->functions().at(entry).source));
    for (const auto& [va, item] : rows_) {
        QStringList info;
        const bool starred = module->bookmarks().contains(va);
        if (starred)
            info << "★";
        if (module->names().contains(va) || module->usesSignature(va))
            info << str(module->name(va));
        if (fieldLabels_.contains(va))
            info << fieldLabels_.at(va);
        if (refs_.contains(va)) {
            const auto& ref = refs_.at(va);
            auto target = module->preview(ref.to);
            if (target != hex(ref.to))
                info << "→ " + str(target);
            if (module->usesSignature(ref.to)) {
                const auto& prototype = module->candidates(ref.to).front().prototype;
                if (!prototype.empty())
                    info << str(prototype);
            }
        }
        if (module->comments().contains(va))
            info << str(module->comments().at(va));
        item->setText(4, info.join("  "));
        graph_->annotate(va, item->text(4));
        item->setToolTip(4, item->text(4));
        item->setForeground(4, QColor(starred ? "#f7bb62" : "#91b7f7"));
        const auto offset = img.offset(va);
        auto pos = str("VA " + hex(va) + "  ·  RVA " + hex(va - img.base)
            + (offset ? "  ·  file " + hex(*offset) : ""));
        item->setToolTip(0, pos + "\n" + item->toolTip(0).section('\n', -1));
        item->setToolTip(2, item->text(2) + "\n" + item->text(1) + "\n" + item->text(4) + "\n" + pos);
    }
}
