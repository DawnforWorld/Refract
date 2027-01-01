#include "studio.hpp"
#include "window.hpp"
#include "browser.hpp"

#include <QCheckBox>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSplitter>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <memory>

namespace {
QString absolute(const QString& path)
{
    const QFileInfo info(path);
    const auto canonical = info.canonicalFilePath();
    return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

QString cleanTitle(const QString& text)
{
    return QString(text).replace("&", "&&");
}
} // namespace

Studio::Studio(const QString& settingsFile)
    : settings_(settingsFile.isEmpty() ? QSettings(QSettings::IniFormat, QSettings::UserScope,
          "Refract", "Desktop").fileName() : settingsFile, QSettings::IniFormat)
{
    resize(1460, 920);
    setAcceptDrops(true);
    pages_ = new QTabWidget;
    pages_->setObjectName("documents");
    pages_->tabBar()->setObjectName("documentBar");
    pages_->setDocumentMode(true);
    pages_->setTabsClosable(true);
    pages_->setMovable(true);
    pages_->setElideMode(Qt::ElideMiddle);
    pages_->setUsesScrollButtons(true);
    setCentralWidget(pages_);
    auto* plus = new QToolButton;
    plus->setObjectName("newDocument");
    plus->setText("+");
    plus->setToolTip("新标签页   Ctrl+T");
    connect(plus, &QToolButton::clicked, this, &Studio::home);
    pages_->setCornerWidget(plus);
    connect(pages_, &QTabWidget::tabCloseRequested, this, &Studio::closePage);
    connect(pages_, &QTabWidget::currentChanged, this, [this] { sync(); });
    paths_ = settings_.value("recent").toStringList().mid(0, 9);
    setStyleSheet(R"(
        QMainWindow, QWidget#landing { background:#111721; color:#d6e1f1; }
        QMenuBar, QMenu { background:#192333; color:#e1ebf8; font:13px 'Microsoft YaHei UI'; }
        QMenuBar::item { padding:5px 12px; }
        QMenuBar::item:selected, QMenu::item:selected { background:#2d4a64; }
        QMenu { border:1px solid #3b4f67; padding:5px; }
        QMenu::item { padding:5px 28px; }
        QMenu::item:disabled { color:#73859a; }
        QMenu::separator { height:1px; background:#344258; margin:5px 6px; }
        QTabWidget#documents::pane { border:none; }
        QTabBar#documentBar { background:#151f2d; }
        QTabBar#documentBar::tab { color:#9cafc8; padding:7px 15px; min-width:110px;
            background:#182332; border-right:1px solid #101721; border-top:2px solid transparent; }
        QTabBar#documentBar::tab:selected { color:#edf5ff; background:#111721; border-top:2px solid #60d9c9; }
        QToolButton#newDocument { color:#a9bed5; background:#182332; border:none; padding:2px 16px; font:20px 'Segoe UI'; }
        QToolButton#newDocument:hover { color:#66e3d2; }
        QWidget#landing QLabel { color:#9aafc9; font:14px 'Microsoft YaHei UI'; }
        QWidget#landing QLabel#wordmark { color:#68e1d2; font:bold 27px 'Segoe UI'; }
        QWidget#landing QLabel#recentTitle { color:#e1eafa; font:bold 17px 'Microsoft YaHei UI'; }
        QWidget#landing QPushButton { text-align:left; color:#dbe7f8; font:14px 'Microsoft YaHei UI';
            padding:10px 14px; border-radius:4px; border:1px solid #30445a; background:#192639; }
        QWidget#landing QPushButton#openFile { background:#63dbcb; color:#102431; font-weight:bold; }
        QWidget#landing QPushButton:hover { border-color:#7de8d9; }
        QWidget#landing QListWidget { background:#141e2d; border:1px solid #2a3b52; border-radius:5px;
            color:#d6e5f8; font:14px 'Microsoft YaHei UI'; outline:none; }
        QWidget#landing QListWidget::item { padding:12px; border-bottom:1px solid #253449; }
        QWidget#landing QListWidget::item:selected { background:#25465d; color:#ecf8ff; }
    )");
    menus();
    recents();
    home();
}

void Studio::attempt(const Action& action)
{
    try {
        action();
    } catch (const std::exception& error) {
        QMessageBox::warning(this, "操作未完成", QString::fromUtf8(error.what()));
    }
}

Window* Studio::current() const
{
    return dynamic_cast<Window*>(pages_->currentWidget());
}

QString Studio::file(const Window* page) const
{
    return page->projectFile_.isEmpty() ? page->sourceFile_ : page->projectFile_;
}

Window* Studio::owner(const QString& path) const
{
    const auto target = absolute(path);
    for (int i = 0; i < pages_->count(); ++i) {
        const auto page = dynamic_cast<Window*>(pages_->widget(i));
        if (page && !file(page).isEmpty() && absolute(file(page)).compare(target, Qt::CaseInsensitive) == 0)
            return page;
    }
    return nullptr;
}

void Studio::home()
{
    auto* start = new QWidget;
    start->setObjectName("landing");
    auto* canvas = new QVBoxLayout(start);
    canvas->setContentsMargins(56, 32, 56, 32);
    canvas->addStretch(1);
    auto* content = new QWidget;
    content->setMaximumWidth(1150);
    content->setMinimumWidth(860);
    content->setMinimumHeight(390);
    content->setMaximumHeight(620);
    auto* row = new QHBoxLayout(content);
    row->setSpacing(40);
    auto* actions = new QVBoxLayout;
    actions->setSpacing(12);
    auto* title = new QLabel("◩  REFRACT");
    title->setObjectName("wordmark");
    actions->addWidget(title);
    actions->addWidget(new QLabel("Windows   /   x86 · x64"));
    actions->addSpacing(20);
    const auto addButton = [&](const char* id, const QString& caption, Action action) {
        auto* button = new QPushButton(caption);
        button->setObjectName(id);
        button->setMinimumWidth(234);
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QPushButton::clicked, this, [this, action] { attempt(action); });
        actions->addWidget(button);
    };
    addButton("openFile", "打开文件或项目     Ctrl+O", [this] { choose(false); });
    addButton("openAt", "指定入口 RVA 打开…", [this] { choose(true); });
    actions->addSpacing(18);
    actions->addWidget(new QLabel("内置示例"));
    addButton("example64", "PE32+  ·  分支与汇合", [this] { sample(2); });
    addButton("example32", "PE32  ·  分支与汇合", [this] { sample(1); });
    addButton("integer", "整数表达式  ·  步骤顺序", [this] { sample(0); });
    actions->addStretch(1);
    row->addLayout(actions);
    auto* pane = new QVBoxLayout;
    pane->setSpacing(10);
    auto* label = new QLabel("最近打开");
    label->setObjectName("recentTitle");
    pane->addWidget(label);
    pane->addSpacing(2);
    auto* list = new QListWidget;
    list->setObjectName("recentFiles");
    list->setTextElideMode(Qt::ElideMiddle);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    fillList(list);
    connect(list, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        const auto path = item->data(Qt::UserRole).toString();
        if (!path.isEmpty())
            attempt([&] { openFile(path); });
    });
    pane->addWidget(list, 1);
    pane->addWidget(new QLabel("支持拖入 EXE、DLL 和 .refract 项目。分析时不会执行输入文件。"));
    row->addLayout(pane, 1);
    canvas->addWidget(content, 4);
    canvas->setAlignment(content, Qt::AlignHCenter);
    canvas->addStretch(1);
    pages_->setCurrentIndex(pages_->addTab(start, "新标签页"));
}

void Studio::fillList(QListWidget* list)
{
    list->clear();
    if (paths_.isEmpty()) {
        auto* empty = new QListWidgetItem("暂无记录。打开本地文件或从左侧示例开始。", list);
        empty->setFlags(Qt::NoItemFlags);
    }
    int n = 0;
    for (const auto& path : paths_) {
        const auto filename = QFileInfo(path).fileName();
        auto* item = new QListWidgetItem(filename + "     ·     Ctrl+" + QString::number(++n)
            + "\n" + QDir::toNativeSeparators(path), list);
        item->setData(Qt::UserRole, path);
        item->setToolTip(path);
    }
}

void Studio::recents()
{
    recent_->clear();
    int n = 0;
    for (const auto& path : paths_) {
        auto* action = recent_->addAction(cleanTitle(QDir::toNativeSeparators(path)));
        action->setShortcut(QKeySequence("Ctrl+" + QString::number(++n)));
        connect(action, &QAction::triggered, this, [this, path] { attempt([&] { openFile(path); }); });
    }
    if (!paths_.isEmpty())
        recent_->addSeparator();
    auto* clear = recent_->addAction("清空最近记录");
    clear->setEnabled(!paths_.isEmpty());
    connect(clear, &QAction::triggered, this, [this] {
        paths_.clear();
        settings_.remove("recent");
        recents();
    });
    for (auto* list : pages_->findChildren<QListWidget*>("recentFiles"))
        fillList(list);
}

void Studio::remember(const QString& path)
{
    const auto key = absolute(path);
    paths_.removeIf([&](const QString& p) { return key.compare(p, Qt::CaseInsensitive) == 0; });
    paths_.prepend(key);
    paths_ = paths_.mid(0, 9);
    settings_.setValue("recent", paths_);
    recents();
}

void Studio::choose(bool withRva)
{
    const auto paths = withRva
        ? QStringList{QFileDialog::getOpenFileName(this, "指定入口打开", {}, "PE (*.exe *.dll *.sys)")}
        : QFileDialog::getOpenFileNames(this, "打开文件", {}, "PE 或项目 (*.exe *.dll *.sys *.refract);;全部文件 (*)");
    if (paths.isEmpty() || paths.first().isEmpty())
        return;
    std::optional<std::uint32_t> rva;
    if (withRva) {
        bool ok = false;
        auto text = QInputDialog::getText(this, "指定入口", "入口 RVA（十六进制）", QLineEdit::Normal, "1000", &ok);
        if (!ok)
            return;
        const auto value = text.trimmed().toUInt(&ok, 16);
        if (!ok)
            throw std::invalid_argument("无效的十六进制 RVA");
        rva = value;
    }
    for (const auto& path : paths)
        attempt([&] { openFile(path, rva); });
}

void Studio::add(Window* page)
{
    auto* start = current() ? nullptr : pages_->currentWidget();
    const int index = start ? pages_->currentIndex() : pages_->count();
    page->setWindowFlags(Qt::Widget);
    page->installEventFilter(this);
    page->onSaved_ = [this](const QString& path) { remember(path); titles(); };
    page->pathInUse_ = [this, page](const QString& path) {
        const auto* other = owner(path);
        return other && other != page;
    };
    for (const auto name : {"open", "save", "samples"})
        page->findChild<QPushButton*>(name)->hide();
    page->findChild<QLabel*>("brand")->hide();
    for (const auto name : {"open","save","back","forward","rva","step","run"})
        page->findChild<QPushButton*>(name)->setShortcut({});
    pages_->insertTab(index, page, "Refract");
    pages_->setCurrentWidget(page);
    if (start) {
        pages_->removeTab(pages_->indexOf(start));
        start->deleteLater();
    }
    titles();
}

void Studio::openFile(const QString& path, std::optional<std::uint32_t> rva)
{
    if (auto* existing = owner(path)) {
        if (rva) {
            const auto* module = existing->workspace_.module();
            if (!module || *rva >= module->image().imageSize)
                throw std::invalid_argument("RVA 超出映像");
            const auto address = module->image().base + *rva;
            existing->navigate(address, address);
        }
        pages_->setCurrentWidget(existing);
    } else {
        auto page = std::make_unique<Window>();
        page->open(absolute(path), rva);
        add(page.release());
    }
    remember(path);
}

void Studio::sample(int index)
{
    auto page = std::make_unique<Window>();
    if (index)
        page->loadSample(index);
    add(page.release());
}

void Studio::titles()
{
    for (int i = 0; i < pages_->count(); ++i) {
        if (const auto* page = dynamic_cast<Window*>(pages_->widget(i))) {
            const auto path = file(page);
            const auto name = path.isEmpty() ? QString::fromStdString(page->session().name()) : QFileInfo(path).fileName();
            pages_->setTabText(i, cleanTitle(name + (page->dirty_ ? "  ●" : "")));
            pages_->setTabToolTip(i, QDir::toNativeSeparators(path));
        }
    }
    setWindowTitle((current() ? pages_->tabText(pages_->currentIndex()).replace("&&", "&") + "  ·  " : "") + "Refract");
}

bool Studio::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::ModifiedChange || event->type() == QEvent::WindowTitleChange)
        titles();
    return QMainWindow::eventFilter(watched, event);
}

void Studio::closePage(int index)
{
    auto* page = pages_->widget(index);
    if (!page)
        return;
    attempt([&] {
        if (auto* editor = dynamic_cast<Window*>(page)) {
            if (editor->dirty_)
                pages_->setCurrentWidget(page);
            if (!editor->allowReplace())
                return;
        }
        pages_->removeTab(index);
        page->deleteLater();
        if (!pages_->count())
            home();
    });
}

void Studio::closeEvent(QCloseEvent* event)
{
    event->ignore();
    attempt([&] {
        for (int i = 0; i < pages_->count(); ++i) {
            auto* page = dynamic_cast<Window*>(pages_->widget(i));
            if (page && page->dirty_) {
                pages_->setCurrentIndex(i);
                if (!page->allowReplace())
                    return;
            }
        }
        event->accept();
    });
}

void Studio::dragEnterEvent(QDragEnterEvent* event)
{
    for (const auto& url : event->mimeData()->urls())
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile()) {
            event->acceptProposedAction();
            break;
        }
}

void Studio::dropEvent(QDropEvent* event)
{
    for (const auto& url : event->mimeData()->urls())
        if (url.isLocalFile() && QFileInfo(url.toLocalFile()).isFile())
            attempt([&] { openFile(url.toLocalFile()); });
    event->acceptProposedAction();
}
