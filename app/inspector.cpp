#include "window.hpp"
#include "graph.hpp"
#include "browser.hpp"

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>

using namespace refract;

namespace {
QString str(const std::string& text) { return QString::fromStdString(text); }

QString state(const Snapshot& snap, Address id)
{
    if (!snap.analysis->reachable.contains(id))
        return "不可达";
    if (id == snap.function->entry)
        return "入口";
    return "idom  " + str(hex(snap.analysis->idom.at(id)));
}

QVariant tag(std::uint64_t value) { return QVariant::fromValue<qulonglong>(value); }

QStringList phiInputs(const Ssa& ssa, const Definition& def)
{
    QStringList result;
    if (const auto it = ssa.phis.find(def); it != ssa.phis.end()) {
        for (const auto& arg : it->second) {
            const auto pred = arg.predecessor ? hex(*arg.predecessor) + " / " + edgeName(arg.edge) : "entry";
            result << str(pred + " → " + describe(arg.value));
        }
    }
    return result;
}

QStringList uses(const std::vector<Use>& references)
{
    QStringList result;
    for (const auto& ref : references)
        result << QString("%1  /  %2%3").arg(str(hex(ref.address)), ref.phi ? "φ " : "arg ").arg(ref.operand + 1);
    return result;
}
} // namespace

void Window::refreshSsa()
{
    definitions_->clear();
    const auto& ssa = session_.current().analysis->ssa;
    for (const auto& [def, refs] : ssa.uses) {
        auto* item = new QTreeWidgetItem(definitions_, {str(describe(def)),
            phiInputs(ssa, def).join("\n"), uses(refs).join("\n")});
        item->setData(0, Qt::UserRole, tag(def.address));
        if (def.origin == Origin::phi)
            item->setForeground(0, QColor("#69e3cf"));
        for (int col = 0; col < 3; ++col)
            item->setToolTip(col, item->text(col));
    }
}

void Window::refreshFields()
{
    fieldLabels_.clear();
    accesses_->clear();
    const auto* module = workspace_.module();
    if (!module)
        return;
    const auto accesses = module->fieldAccesses(session_.current());
    layoutInfo_->setText(QString("%1  ·  %2 处静态访问  ·  #%3")
        .arg(module->layout().empty() ? "PE 文件头" : "PE 文件头 + 项目配置")
        .arg(accesses.size()).arg(session_.cursor()));
    for (const auto& item : accesses) {
        const auto field = item.field.empty() ? QString(" + (%1) · 未确定").arg(item.offset)
                                              : "." + str(item.field);
        const auto role = str(item.structure) + field;
        fieldLabels_[item.instruction] = role;
        const auto operation = item.access == "read" ? "读" : item.access == "write" ? "写"
            : item.access == "read/write" ? "读写" : "地址";
        QStringList consumers;
        for (auto va : item.consumers)
            consumers << str(hex(va));
        auto* row = new QTreeWidgetItem(accesses_, {str(hex(item.instruction)),
            QString(operation) + (item.bits ? QString::number(item.bits) : QString{}),
            str(item.object) + " / " + role, str(item.type), consumers.mid(0, 3).join("  ")
            + (consumers.size() > 3 ? " …" : ""), str(item.source)});
        row->setData(0, Qt::UserRole, tag(item.instruction));
        if (!item.consumers.empty())
            row->setData(4, Qt::UserRole, tag(item.consumers.front()));
        row->setToolTip(4, consumers.join("\n"));
        row->setToolTip(5, str(item.source));
        row->setForeground(2, QColor(item.field.empty() ? "#efbc78" : "#80dccd"));
    }
}

void Window::refreshCode()
{
    const auto& snap = session_.current();
    const auto& f = *snap.function;
    const auto prior = workspace_.location().instruction;
    rows_.clear();
    code_->clear();
    graph_->display(f, *snap.analysis, static_cast<GraphView::Mode>(graphMode_->currentIndex()));
    for (const auto& [id, block] : f.blocks) {
        const bool live = snap.analysis->reachable.contains(id);
        for (std::size_t i = 0; i < block.size(); ++i) {
            const auto& inst = block[i];
            const auto bytes = QByteArray(reinterpret_cast<const char*>(inst.bytes.data()),
                static_cast<qsizetype>(inst.bytes.size())).toHex(' ').toUpper();
            auto* item = new QTreeWidgetItem(code_, {str(hex(inst.address)),
                bytes.isEmpty() ? "—" : QString::fromLatin1(bytes), str(inst.assembly), str(refract::render(inst, f.arch))});
            item->setData(0, Qt::UserRole, tag(id));
            item->setData(1, Qt::UserRole, tag(i));
            item->setToolTip(0, state(snap, id));
            for (int j = 1; j < 4; ++j)
                item->setToolTip(j, item->text(j));
            item->setForeground(0, QColor(i == 0 ? "#88b6ff" : "#8096b6"));
            item->setForeground(1, QColor("#8697ae"));
            item->setForeground(3, QColor(inst.op == Operation::unknown ? "#efbc78" : "#80dccd"));
            if (!live)
                for (int j = 0; j < 4; ++j)
                    item->setForeground(j, QColor("#6f8099"));
            rows_[inst.address] = item;
        }
    }
    refreshFields();
    updateSymbols();
    refreshStack();
    if (simulated_.lock() != snap.function || simulationVersion_ != session_.cursor())
        resetSimulation();
    code_->setCurrentItem(rows_.at(prior));
    code_->scrollToItem(code_->currentItem());
    inspect();
}

const Instruction& Window::selected() const
{
    const auto* item = code_->currentItem();
    const auto id = item->data(0, Qt::UserRole).toULongLong();
    const auto offset = item->data(1, Qt::UserRole).toULongLong();
    return session_.current().function->blocks.at(id).at(offset);
}

void Window::inspect()
{
    if (!code_->currentItem())
        return;
    const auto id = code_->currentItem()->data(0, Qt::UserRole).toULongLong();
    const auto& inst = selected();
    graph_->highlight(id, inst.address);
    workspace_.focus(inst.address);
    selectStack();
    const auto* module = workspace_.module();
    const bool hasComment = module && module->comments().contains(inst.address);
    instructionNote_->setVisible(hasComment);
    if (hasComment) {
        instructionNote_->setText(str(inst.assembly) + "    ·    " + str(module->comments().at(inst.address)));
        instructionNote_->setToolTip(instructionNote_->text());
    }
    browser_->showReferences(inst.address, workspace_.location().function, false);
    updateSignatures();
    location_->setText(str(hex(inst.address)));
    operands_->clear();
    for (std::size_t i = 0; i < inst.args.size(); ++i) {
        if (!inst.args[i].name.empty())
            continue;
        operands_->addItem(QString("常量 %1 · u%2").arg(i + 1).arg(inst.sourceWidth ? inst.sourceWidth : inst.width),
                           static_cast<int>(i));
        operands_->setItemData(operands_->count() - 1, QString::number(inst.args[i].value), Qt::UserRole + 1);
    }
    for (std::size_t i = 0; i < inst.exits.size(); ++i) {
        const auto& edge = inst.exits[i];
        if (!edge.target)
            continue;
        operands_->addItem("目标  " + str(edgeName(edge.kind)), -1 - static_cast<int>(i));
        operands_->setItemData(operands_->count() - 1, str(hex(*edge.target)), Qt::UserRole + 1);
    }
    const bool editable = operands_->count() > 0;
    if (!editable)
        operands_->addItem("没有可编辑项");
    operands_->setEnabled(editable);
    value_->setEnabled(editable);
    apply_->setEnabled(editable);
    value_->setText(operands_->currentData(Qt::UserRole + 1).toString());
}

void Window::edit()
{
    const auto& inst = selected();
    const auto text = value_->text().trimmed();
    bool ok = false;
    const auto number = text.toULongLong(&ok, text.startsWith("0x", Qt::CaseInsensitive) ? 16 : 10);
    if (!ok || text.startsWith('-'))
        throw std::invalid_argument("请输入无符号整数或 0x 开头的十六进制数");
    const auto arg = operands_->currentData().toInt();
    if (arg >= 0) {
        const auto i = static_cast<std::size_t>(arg);
        session_.edit(session_.cursor(), ConstantEdit{inst.address, i, inst.args.at(i).value, number});
    } else {
        const auto id = code_->currentItem()->data(0, Qt::UserRole).toULongLong();
        const auto& edge = inst.exits.at(-1 - arg);
        session_.edit(session_.cursor(), TargetEdit{id, edge.kind, edge.target.value(), number});
    }
    dirty_ = true;
    refresh();
}

void Window::compare()
{
    if (compareTo_->currentIndex() < 0)
        return;
    differences_->clear();
    const auto& a = session_.at(compareTo_->currentIndex());
    const auto& b = session_.current();
    auto diff = [&](Address id, const QString& left, const QString& right) {
        if (left == right)
            return;
        auto* item = new QTreeWidgetItem(differences_, {str(hex(id)), left, right});
        item->setForeground(1, QColor("#efa3ad"));
        item->setForeground(2, QColor("#69e3cf"));
        item->setToolTip(1, left);
        item->setToolTip(2, right);
    };
    for (const auto& [id, block] : a.function->blocks) {
        diff(id, state(a, id), state(b, id));
        const auto& other = b.function->blocks.at(id);
        for (std::size_t i = 0; i < block.size(); ++i)
            if (block[i] != other[i])
                diff(block[i].address, str(refract::render(block[i], a.function->arch)),
                     str(refract::render(other[i], b.function->arch)));
    }
    const auto& left = a.analysis->ssa;
    const auto& right = b.analysis->ssa;
    if (left != right) {
        std::set<Definition> keys;
        for (const auto* ssa : {&left, &right})
            for (const auto& [def, _] : ssa->uses)
                keys.insert(def);
        for (const auto& def : keys) {
            const auto summary = [&](const Ssa& ssa) {
                if (!ssa.uses.contains(def))
                    return QString("—");
                return str(describe(def)) + "  " + phiInputs(ssa, def).join(", ")
                    + "  →  " + uses(ssa.uses.at(def)).join(", ");
            };
            diff(def.address, summary(left), summary(right));
        }
    }
    if (!differences_->topLevelItemCount())
        new QTreeWidgetItem(differences_, {"无差异", "IR、可达性、直接支配关系与 SSA 相同"});
}
