#include "window.hpp"
#include <refract/simulate.hpp>

#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace refract;

namespace {
QString str(const std::string& s) { return QString::fromStdString(s); }
QString accesses(const std::vector<SimAccess>& values)
{
    QStringList result;
    for (const auto& a : values) {
        const auto name = a.address ? "[" + str(hex(*a.address)) + "]" : str(a.name);
        result << QString("%1:%2=%3").arg(name).arg(a.bits).arg(str(hex(a.value)));
    }
    return result.join("   ");
}

Address number(const QString& text)
{
    bool ok = false;
    auto value = text.toULongLong(&ok, text.startsWith("0x") ? 16 : 10);
    if (!ok || text.startsWith('-'))
        throw std::invalid_argument("请输入十进制或 0x 十六进制无符号整数");
    return value;
}

Simulation runModel(const Function& f, const QString& source)
{
    std::map<std::string, Address> registers;
    std::map<Address, std::uint8_t> memory;
    const auto fields = source.toLower().split(QRegularExpression("[,，\\s]+"), Qt::SkipEmptyParts);
    for (const auto& field : fields) {
        const auto parts = field.split('=');
        if (parts.size() != 2)
            throw std::invalid_argument("请输入 寄存器=值 或 [地址]=十六进制字节串");
        const auto& key = parts.front();
        if (key.startsWith('[') && key.endsWith(']')) {
            auto address = number(key.mid(1, key.size()-2));
            const auto& data = parts.back();
            if (!QRegularExpression("^(?:[0-9a-f]{2})+$").match(data).hasMatch()
                || address > UINT64_MAX - Address(data.size()/2-1))
                throw std::invalid_argument("请按地址顺序输入完整的十六进制字节，例如 [0x2000]=78000000");
            for (auto byte : QByteArray::fromHex(data.toLatin1()))
                if (!memory.emplace(address++, std::uint8_t(byte)).second)
                    throw std::invalid_argument("重复的内存输入");
        } else if (!registers.emplace(key.toStdString(), number(parts.back())).second) {
            throw std::invalid_argument("重复的寄存器输入");
        }
    }
    return simulate(f, std::move(registers), std::move(memory));
}
} // namespace

void Window::setupSimulation()
{
    simulationPage_ = new QWidget;
    auto* pane = new QVBoxLayout(simulationPage_);
    pane->setContentsMargins(4, 3, 4, 2);
    pane->setSpacing(3);
    auto* line = new QHBoxLayout;
    line->addWidget(new QLabel("初始值"));
    simulationInput_ = new QLineEdit;
    simulationInput_->setObjectName("simulationInput");
    simulationInput_->setToolTip("使用完整寄存器名，多个输入用空格分隔。内存按地址递增填写字节，如 [0x2000]=78563412。");
    line->addWidget(simulationInput_, 1);
    line->addWidget(button("模拟", "simulate", [this] { runSimulation(); }));
    const auto move = [this](int delta) {
        if (!simulationSteps_->topLevelItemCount()) {
            runSimulation();
            return;
        }
        const int next = simulationSteps_->indexOfTopLevelItem(simulationSteps_->currentItem()) + delta;
        if (auto* row = simulationSteps_->topLevelItem(next))
            simulationSteps_->setCurrentItem(row);
    };
    line->addWidget(button("上一步", "simPrev", [move] { move(-1); }));
    line->addWidget(button("下一步", "simNext", [move] { move(1); }));
    pane->addLayout(line);
    simulationInfo_ = new QLabel;
    simulationInfo_->setObjectName("simulationInfo");
    simulationInfo_->setTextFormat(Qt::PlainText);
    simulationInfo_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    pane->addWidget(simulationInfo_);
    simulationSteps_ = new QTreeWidget;
    simulationSteps_->setObjectName("simulationSteps");
    simulationSteps_->setHeaderLabels({"步", "指令 RVA", "当前 IR", "读取", "写入", "标志位", "下一 RVA"});
    simulationSteps_->setUniformRowHeights(true);
    simulationSteps_->setRootIsDecorated(false);
    simulationSteps_->setAlternatingRowColors(true);
    simulationSteps_->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    const int widths[]{55, 103, 248, 220, 200, 218};
    for (int i = 0; i < 6; ++i)
        simulationSteps_->setColumnWidth(i, widths[i]);
    pane->addWidget(simulationSteps_, 1);
    tabs_->addTab(simulationPage_, "IR 模拟");
    connect(simulationInput_, &QLineEdit::returnPressed, this, [this] { attempt([this] { runSimulation(); }); });
    connect(simulationInput_, &QLineEdit::textChanged, this, [this] { resetSimulation(); });
    connect(simulationSteps_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item && simulated_.lock() == session_.current().function) {
            const auto va = item->data(0, Qt::UserRole).toULongLong();
            if (rows_.contains(va))
                code_->setCurrentItem(rows_.at(va));
        }
    });
}

void Window::resetSimulation()
{
    simulated_.reset();
    simulationSteps_->clear();
    simulationInfo_->setText("从当前版本的函数入口开始  ·  最多 1024 步  ·  遇到缺失输入或调用时停止");
    simulationInfo_->setToolTip({});
    simulationInput_->setPlaceholderText(session_.current().function->arch == Architecture::x64
        ? "例如 rcx=7 rdx=4 rsp=0x100000" : "例如 ecx=7 esp=0x100000 [0x100004]=04000000");
}

void Window::runSimulation()
{
    resetSimulation();
    const auto& f = *session_.current().function;
    const auto result = runModel(f, simulationInput_->text());
    simulated_ = session_.current().function;
    simulationVersion_ = session_.cursor();
    const auto base = workspace_.module()->image().base;
    const auto rva = [base](Address va) { return str(hex(va-base)); };
    std::map<Address, QString> text;
    for (const auto& [_, block] : f.blocks)
        for (const auto& inst : block)
            text.emplace(inst.address, str(refract::render(inst, f.arch)));
    int i = 0;
    for (const auto& step : result.steps) {
        auto* row = new QTreeWidgetItem(simulationSteps_, {QString::number(++i), rva(step.instruction),
            text.at(step.instruction), accesses(step.reads), accesses(step.writes), str(step.flags),
            step.next ? rva(*step.next) : "—"});
        row->setData(0, Qt::UserRole, qulonglong(step.instruction));
        row->setForeground(1, QColor("#92c4ff"));
        row->setForeground(4, QColor("#80dccd"));
        for (int col = 1; col < row->columnCount(); ++col)
            row->setToolTip(col, row->text(col));
    }
    if (result.stop != "return" && result.stop != "unresolved edge") {
        auto* stop = new QTreeWidgetItem(simulationSteps_, {"停止", rva(result.pc), text.at(result.pc), str(result.stop)});
        stop->setData(0, Qt::UserRole, qulonglong(result.pc));
        stop->setForeground(0, QColor("#efbc78"));
        stop->setToolTip(3, str(result.stop));
    }
    QStringList state;
    const std::string acc = f.arch == Architecture::x64 ? "rax" : "eax";
    if (result.registers.contains(acc))
        state.append(str(acc + "=" + hex(result.registers.at(acc))));
    for (const auto& [name, value] : result.registers)
        if (name != acc)
            state.append(str(name + "=" + hex(value)));
    simulationInfo_->setText(QString("模拟  ·  版本 #%1  ·  %2 步  ·  %3  %4  ·  最终状态  %5")
        .arg(session_.cursor()).arg(i).arg(rva(result.pc), str(result.stop), state.join("   ")));
    simulationInfo_->setToolTip(simulationInfo_->text());
    simulationSteps_->setCurrentItem(simulationSteps_->topLevelItem(0));
}
