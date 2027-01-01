#include "window.hpp"
#include "graph.hpp"
#include "replay.hpp"
#include "browser.hpp"
#include <refract/experiments.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

using namespace refract;

namespace {
QVBoxLayout* pane(QWidget* parent, int margins = 0)
{
    auto* layout = new QVBoxLayout(parent);
    layout->setContentsMargins(margins, margins, margins, margins);
    layout->setSpacing(7);
    return layout;
}

QLabel* caption(const QString& text)
{
    auto* label = new QLabel(text);
    label->setObjectName("caption");
    return label;
}

QTreeWidget* table(const QStringList& labels, const char* name)
{
    auto* view = new QTreeWidget;
    view->setObjectName(name);
    view->setHeaderLabels(labels);
    view->setRootIsDecorated(false);
    view->setUniformRowHeights(true);
    view->setAlternatingRowColors(true);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setTextElideMode(Qt::ElideRight);
    view->header()->setMinimumSectionSize(50);
    return view;
}
} // namespace

QPushButton* Window::button(const QString& title, const char* name, Action action)
{
    auto* b = new QPushButton(title);
    b->setObjectName(name);
    b->setCursor(Qt::PointingHandCursor);
    if (action)
        connect(b, &QPushButton::clicked, this, [this, action] { attempt(action); });
    return b;
}

void Window::setup()
{
    resize(1460, 880);
    auto* center = new QWidget;
    setCentralWidget(center);
    auto* layout = pane(center, 12);
    auto* tools = new QHBoxLayout;
    auto* brand = new QLabel("◩  REFRACT");
    brand->setObjectName("brand");
    tools->addWidget(brand);
    auto* openButton = button("打开", "open", [this] {
        const auto path = QFileDialog::getOpenFileName(this, "打开文件", {},
            "PE 或项目 (*.exe *.dll *.sys *.refract);;全部文件 (*)");
        if (!path.isEmpty() && allowReplace())
            open(path);
    });
    openButton->setShortcut(QKeySequence::Open);
    tools->addWidget(openButton);
    auto* save = button("保存项目", "save", [this] { saveProject(); });
    save->setShortcut(QKeySequence::Save);
    tools->addWidget(save);
    auto* sample = button("示例", "samples", {});
    auto* menu = new QMenu(sample);
    sample->setMenu(menu);
    int index = 0;
    for (const auto& name : {"整数表达式", "PE32 菱形图", "PE32+ 菱形图"}) {
        auto* action = menu->addAction(name);
        action->setObjectName(QString("sample%1").arg(index));
        connect(action, &QAction::triggered, this, [this, index] {
            attempt([&] { if (allowReplace()) loadSample(index); });
        });
        ++index;
    }
    tools->addWidget(sample);
    back_ = button("←", "back", [this] { moveHistory(false); });
    forward_ = button("→", "forward", [this] { moveHistory(true); });
    go_ = button("跳转", "rva", [this] { jumpDialog(); });
    back_->setShortcut(QKeySequence("Alt+Left"));
    forward_->setShortcut(QKeySequence("Alt+Right"));
    go_->setShortcut(QKeySequence("Ctrl+G"));
    back_->setToolTip("返回上一处 · Alt + ←");
    forward_->setToolTip("前进 · Alt + →");
    go_->setToolTip("跳转到 VA、RVA 或文件偏移 · Ctrl + G");
    for (auto* b : {back_, forward_, go_})
        tools->addWidget(b);
    tools->addStretch();
    tools->addWidget(caption("方案"));
    profiles_ = new QComboBox;
    profiles_->setObjectName("profiles");
    profiles_->setMinimumContentsLength(10);
    profiles_->setMaximumWidth(220);
    profiles_->addItems({"A   传播 → 折叠", "B   折叠 → 传播", "PE   整数与控制流"});
    connect(profiles_, &QComboBox::activated, this, [this](int i) { attempt([&] { activate(i); }); });
    tools->addWidget(profiles_);
    tools->addWidget(button("推荐", "recommend", [this] { recommend(); }));
    autoRun_ = new QCheckBox("唯一匹配时运行");
    autoRun_->setObjectName("autoRun");
    tools->addWidget(autoRun_);
    auto* step = button("单步   F10", "step", [this] { run(true); });
    step->setShortcut(Qt::Key_F10);
    tools->addWidget(step);
    auto* runAll = button("▶  运行   F5", "run", [this] { run(false); });
    runAll->setShortcut(Qt::Key_F5);
    tools->addWidget(runAll);
    layout->addLayout(tools);

    auto* body = new QSplitter;
    body->setChildrenCollapsible(false);
    layout->addWidget(body, 1);
    auto* navigator = new QWidget;
    navigator->setObjectName("navigatorPane");
    navigator->setMinimumWidth(240);
    navigator->setMaximumWidth(450);
    body->addWidget(navigator);
    auto* side = pane(navigator);
    browser_ = new ModuleBrowser;
    side->addWidget(browser_, 5);
    auto* planBar = new QHBoxLayout;
    planBar->addWidget(caption("流程步骤"), 1);
    planBar->addWidget(button("导入", "import", [this] { importPlan(); }));
    planBar->addWidget(button("另存为", "savePlan", [this] { savePlan(); }));
    side->addLayout(planBar);
    steps_ = new QListWidget;
    steps_->setObjectName("steps");
    steps_->setToolTip("勾选启用步骤 · 可重复插入同一 Pass");
    side->addWidget(steps_, 2);
    connect(steps_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (!refreshing_) {
            draft_.steps.at(steps_->row(item)).enabled = item->checkState() == Qt::Checked;
            markDirty();
        }
    });
    auto* change = new QHBoxLayout;
    change->addWidget(button("↑", "up", [this] { changeOrder(-1); }));
    change->addWidget(button("↓", "down", [this] { changeOrder(1); }));
    auto* add = button("+ 步骤", "add", {});
    auto* addMenu = new QMenu(add);
    for (const auto& [name, pass] : session_.registry().passes) {
        auto* action = addMenu->addAction(QString::fromStdString(name));
        action->setObjectName(QString::fromStdString(name));
        connect(action, &QAction::triggered, this, [this, name] { attempt([&] { addPass(name); }); });
    }
    add->setMenu(addMenu);
    change->addWidget(add);
    change->addWidget(button("删除", "remove", [this] {
        const auto i = steps_->currentRow();
        if (i >= 0) {
            draft_.steps.erase(draft_.steps.begin() + i);
            markDirty();
            refreshSteps(i - 1);
        }
    }));
    side->addLayout(change);
    auto* branch = new QHBoxLayout;
    branch->addWidget(button("从此处分支", "branch", [this] { run(false, true); }));
    branch->addWidget(button("无缓存重跑", "fresh", [this] { run(false, true, false); }));
    side->addLayout(branch);
    auto* treeBar = new QHBoxLayout;
    treeBar->addWidget(caption("实验历史"), 1);
    treeBar->addWidget(button("回到上一步", "undo", [this] {
        if (auto id = session_.current().parent) {
            session_.select(*id);
            refresh();
        }
    }));
    side->addLayout(treeBar);
    history_ = table({"版本"}, "history");
    history_->setHeaderHidden(true);
    history_->setRootIsDecorated(true);
    history_->setIndentation(12);
    history_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    history_->header()->setStretchLastSection(false);
    history_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    side->addWidget(history_, 4);
    connect(history_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
        if (item && !refreshing_) {
            session_.select(item->data(0, Qt::UserRole).toULongLong());
            refresh();
        }
    });

    auto* workspace = new QSplitter(Qt::Vertical);
    body->addWidget(workspace);
    auto* views = new QSplitter;
    workspace->addWidget(views);
    auto* listing = new QWidget;
    views->addWidget(listing);
    auto* instructions = pane(listing);
    summary_ = caption({});
    summary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* listingBar = new QHBoxLayout;
    listingBar->addWidget(summary_, 1);
    auto* listingMode = new QComboBox;
    listingMode->setObjectName("listingMode");
    listingMode->addItems({"汇编 + IR", "汇编", "低层 IR"});
    listingBar->addWidget(listingMode);
    auto* raw = new QCheckBox("字节");
    raw->setObjectName("rawBytes");
    listingBar->addWidget(raw);
    auto* showGraph = new QCheckBox("图");
    showGraph->setObjectName("showGraph");
    showGraph->setChecked(true);
    showGraph->setToolTip("在代码列表或图上按空格切换");
    listingBar->addWidget(showGraph);
    instructions->addLayout(listingBar);
    code_ = table({"地址", "原始字节", "汇编 / 输入", "低层 IR", "符号 / 注释"}, "code");
    code_->header()->setStretchLastSection(false);
    code_->setColumnWidth(0, 108);
    code_->setColumnWidth(1, 170);
    code_->setColumnHidden(1, true);
    code_->setColumnWidth(2, 195);
    code_->setColumnWidth(4, 158);
    connect(raw, &QCheckBox::toggled, this, [this](bool checked) { code_->setColumnHidden(1, !checked); });
    connect(listingMode, &QComboBox::currentIndexChanged, this, [this](int mode) {
        code_->setColumnHidden(2, mode == 2);
        code_->setColumnHidden(3, mode == 1);
        code_->header()->setSectionResizeMode(2, mode == 1 ? QHeaderView::ResizeToContents : QHeaderView::Interactive);
        if (mode == 0)
            code_->setColumnWidth(2, 195);
    });
    code_->header()->moveSection(4, 3);
    code_->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    instructions->addWidget(code_, 1);
    connect(code_, &QTreeWidget::currentItemChanged, this, [this] {
        if (!refreshing_)
            inspect();
    });
    auto* cfg = new QWidget;
    cfg->setObjectName("graphPane");
    connect(showGraph, &QCheckBox::toggled, cfg, &QWidget::setVisible);
    views->addWidget(cfg);
    auto* flow = pane(cfg);
    auto* graphBar = new QHBoxLayout;
    graphBar->addWidget(caption("控制流图"), 1);
    graphMode_ = new QComboBox;
    graphMode_->setObjectName("graphMode");
    graphMode_->addItems({"汇编", "低层 IR", "概览"});
    graphBar->addWidget(graphMode_);
    graphBar->addWidget(button("适应窗口", "fit", [this] { graph_->fit(); }));
    flow->addLayout(graphBar);
    graph_ = new GraphView;
    graph_->onSelect = [this](Address id) {
        code_->setCurrentItem(rows_.at(id));
        code_->scrollToItem(rows_.at(id));
    };
    connect(graphMode_, &QComboBox::currentIndexChanged, this, [this](int mode) {
        const auto& snap = session_.current();
        graph_->display(*snap.function, *snap.analysis, static_cast<GraphView::Mode>(mode));
        updateSymbols();
        inspect();
    });
    auto* toggle = new QAction("展开列表 / 显示控制流图", this);
    toggle->setShortcut(Qt::Key_Space);
    toggle->setShortcutContext(Qt::WidgetShortcut);
    connect(toggle, &QAction::triggered, this, [this, showGraph] {
        showGraph->toggle();
        code_->setFocus();
    });
    code_->addAction(toggle);
    graph_->addAction(toggle);
    flow->addWidget(graph_, 1);

    auto* bottom = new QWidget;
    bottom->setObjectName("inspectorPane");
    workspace->addWidget(bottom);
    auto* inspector = pane(bottom);
    instructionNote_ = new QLabel;
    instructionNote_->setObjectName("instructionNote");
    instructionNote_->setTextFormat(Qt::PlainText);
    instructionNote_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    instructionNote_->setWordWrap(true);
    instructionNote_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    instructionNote_->setMaximumHeight(68);
    inspector->addWidget(instructionNote_);
    auto* editor = new QHBoxLayout;
    location_ = caption({});
    editor->addWidget(location_);
    operands_ = new QComboBox;
    operands_->setObjectName("operands");
    operands_->setMinimumWidth(160);
    editor->addWidget(operands_);
    value_ = new QLineEdit;
    value_->setObjectName("value");
    value_->setPlaceholderText("十进制或 0x…");
    value_->setMaximumWidth(185);
    editor->addWidget(value_);
    connect(operands_, &QComboBox::currentIndexChanged, this, [this] {
        value_->setText(operands_->currentData(Qt::UserRole + 1).toString());
    });
    apply_ = button("提交修改", "apply", [this] { edit(); });
    editor->addWidget(apply_);
    editor->addStretch();
    editor->addWidget(caption("对比基准"));
    compareTo_ = new QComboBox;
    compareTo_->setObjectName("baseline");
    compareTo_->setMaximumWidth(250);
    editor->addWidget(compareTo_);
    auto* replayEdit = button("重放基准修改", "replayEdit", [this] {
        session_.replay(session_.cursor(), static_cast<Id>(compareTo_->currentIndex()));
        dirty_ = true;
        refresh();
    });
    replayEdit->setToolTip("选择一条用户假设作为对比基准，将该次编辑应用到当前版本");
    editor->addWidget(replayEdit);
    inspector->addLayout(editor);
    tabs_ = new QTabWidget;
    inspector->addWidget(tabs_, 1);
    differences_ = table({"地址 / 块", "基准", "当前"}, "differences");
    differences_->setColumnWidth(0, 145);
    differences_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    differences_->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    tabs_->addTab(differences_, "版本对比");
    browser_->setupTabs(tabs_);
    setupStack();
    setupSimulation();
    connect(tabs_, &QTabWidget::currentChanged, this, [this, workspace, sized = false]() mutable {
        if (sized || (tabs_->currentWidget() != stackPage_ && tabs_->currentWidget() != simulationPage_)
            || workspace->height() < 400)
            return;
        const auto sizes = workspace->sizes();
        const int height = sizes[0] + sizes[1];
        const int target = std::min(377, height / 2);
        if (sizes[1] < target)
            workspace->setSizes({height - target, target});
        sized = true;
    });
    setupLayout();
    setupSignatures();
    report_ = new QPlainTextEdit;
    report_->setReadOnly(true);
    report_->setObjectName("report");
    tabs_->addTab(report_, "执行记录与推荐依据");
    definitions_ = table({"定义", "φ 输入（前驱 / 边 → 定义）", "使用位置 / 操作数"}, "ssa");
    definitions_->setColumnWidth(0, 220);
    definitions_->setColumnWidth(1, 440);
    definitions_->setUniformRowHeights(false);
    tabs_->addTab(definitions_, "SSA · 定义与使用");
    replay_ = new Replay;
    tabs_->addTab(replay_, "Trace 回放");
    auto* experiments = table({"固定 u8 样例", "已解释", "原式 / 已知前缀", "候选结果", "行为差异", "证据"}, "experiments");
    experiments->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    for (const auto& r : teachingExperiments()) {
        const auto evidence = !r.unknown.empty() ? r.unknown : !r.firstDifference.empty()
            ? r.firstDifference : "全部输入符合 (x + 7) mod 256";
        auto* item = new QTreeWidgetItem(experiments, {QString::fromStdString(r.sample),
            QString("%1 / %2").arg(r.explained).arg(r.total), QString::fromStdString(r.expression),
            r.simplified.empty() ? "未知" : QString::fromStdString(r.simplified),
            r.compared ? QString("%1 / %2").arg(r.differences).arg(r.compared) : "未比较",
            QString::fromStdString(evidence)});
        item->setForeground(4, QColor(!r.compared ? "#efbc78" : r.differences ? "#efa3ad" : "#69e3cf"));
        item->setToolTip(5, item->text(5));
    }
    tabs_->addTab(experiments, "教学实验 · VM");
    replay_->onImport = [this] {
        attempt([&] {
            const auto path = QFileDialog::getOpenFileName(this, "导入 Trace", {}, "JSON (*.json)");
            if (!path.isEmpty())
                openTrace(path);
        });
    };
    replay_->locate = [this](Address id) {
        if (!refreshing_ && rows_.contains(id))
            code_->setCurrentItem(rows_.at(id));
    };
    connect(definitions_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* item) {
        const auto id = item->data(0, Qt::UserRole).toULongLong();
        if (rows_.contains(id))
            code_->setCurrentItem(rows_.at(id));
    });
    connect(compareTo_, &QComboBox::currentIndexChanged, this, [this] {
        if (!refreshing_) {
            compare();
            tabs_->setCurrentIndex(0);
        }
    });
    body->setSizes({260, 1170});
    views->setSizes({750, 420});
    workspace->setSizes({535, 260});
    detail_ = new QLabel;
    detail_->setTextFormat(Qt::PlainText);
    detail_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    statusBar()->addWidget(detail_, 1);
    setupNavigation();
    setStyleSheet(R"(
        QMainWindow, QWidget { background: #111721; color: #dde6f5; font: 13px 'Microsoft YaHei UI'; }
        QLabel#brand { color: #69e3cf; font: bold 19px 'Segoe UI'; padding: 0 14px 0 3px; }
        QLabel#caption { color: #aabbd2; font-weight: 600; padding: 6px 3px; }
        QLabel#instructionNote { color:#f0d8a6; background:#202936; border-left:3px solid #f4bd6e; padding:6px 10px; }
        QPushButton, QComboBox, QLineEdit { background: #202c40; border: 1px solid #344561;
            padding: 5px 9px; border-radius: 4px; min-height: 17px; }
        QPushButton:hover, QComboBox:hover, QLineEdit:focus { border-color: #62cabc; }
        QPushButton:pressed { background: #33556d; }
        QPushButton#run { color: #0f292c; background: #64dcc5; font-weight: bold; }
        QPushButton#run:hover { background: #94efdc; }
        QPushButton:disabled, QLineEdit:disabled, QComboBox:disabled { color: #8593aa; background: #192232; }
        QPushButton::menu-indicator { width: 0px; }
        QTreeWidget, QListWidget, QTableView, QPlainTextEdit, QGraphicsView { border: 1px solid #2b394e;
            background: #151e2c; alternate-background-color: #182332; }
        QTreeWidget#code, QTreeWidget#differences, QPlainTextEdit { font: 14px 'Consolas'; }
        QHeaderView::section { background: #202d41; border: none; color: #9db2cf;
            padding: 6px 9px; font: 12px 'Microsoft YaHei UI'; }
        QTreeWidget::item, QListWidget::item { padding: 5px 7px; }
        QListWidget::item { padding: 4px 6px; }
        QTreeWidget::item:selected, QListWidget::item:selected, QTableView::item:selected, QMenu::item:selected {
            background: #25465d; color: #f2f8ff; }
        QSplitter::handle { background: #111721; width: 9px; height: 9px; }
        QSplitter::handle:hover { background: #30495c; }
        QTabWidget::pane { border: none; }
        QTabBar::tab { padding: 7px 15px; color: #98acc8; }
        QTabBar::tab:selected { border-bottom: 2px solid #63dac6; color: #63dac6; }
        QMenu::item { padding: 7px 20px; }
        QToolTip { color: #182338; background: #e5efff; padding: 5px; }
        QScrollBar { background: #131d2b; border: none; }
        QScrollBar:horizontal { height: 10px; }
        QScrollBar:vertical { width: 10px; }
        QScrollBar::handle { background: #41516b; border-radius: 4px; min-width: 22px; min-height: 22px; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0px; height: 0px; }
        QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
        QStatusBar { color: #9cb1ce; border-top: 1px solid #2b394e; }
    )");
}
