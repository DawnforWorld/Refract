#include "studio.hpp"
#include "window.hpp"
#include "browser.hpp"
#include "graph.hpp"
#include "replay.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTreeWidget>

QAction* Studio::command(QMenu* menu, const char* name, const QString& title, const QKeySequence& shortcut,
                         Action action, bool needsPage, bool needsModule)
{
    auto* entry = menu->addAction(title);
    entry->setObjectName(name);
    entry->setShortcut(shortcut);
    if (needsPage)
        (needsModule ? modules_ : documents_).append(entry);
    connect(entry, &QAction::triggered, this, [this, action, needsPage, needsModule] {
        if (needsPage && (!current() || (needsModule && !current()->workspace_.module())))
            return;
        attempt(action);
    });
    return entry;
}

void Studio::sync()
{
    titles();
    const auto* page = current();
    for (int i = 0; i < pages_->count(); ++i)
        if (auto* document = dynamic_cast<Window*>(pages_->widget(i)))
            document->browser_->setForeground(document == page);
    for (auto* action : documents_)
        action->setEnabled(page != nullptr);
    for (auto* action : modules_)
        action->setEnabled(page && page->workspace_.module());
}

void Studio::panel(QWidget* widget)
{
    auto* page = current();
    page->findChild<QWidget*>("inspectorPane")->show();
    page->tabs_->setCurrentWidget(widget);
}

void Studio::menus()
{
    auto* files = menuBar()->addMenu("文件(&F)");
    command(files, "newTab", "新建标签页", QKeySequence("Ctrl+T"), [this] { home(); }, false);
    command(files, "openFiles", "打开…", QKeySequence::Open, [this] { choose(false); }, false);
    command(files, "withEntry", "指定入口 RVA 打开…", QKeySequence("Ctrl+Shift+O"), [this] { choose(true); }, false);
    recent_ = files->addMenu("最近打开");
    recent_->setObjectName("recentMenu");
    auto* examples = files->addMenu("内置示例");
    command(examples, "sample64", "PE32+ 分支与汇合", {}, [this] { sample(2); }, false);
    command(examples, "sample32", "PE32 分支与汇合", {}, [this] { sample(1); }, false);
    command(examples, "sampleInt", "整数表达式", {}, [this] { sample(0); }, false);
    files->addSeparator();
    command(files, "saveCurrent", "保存项目", QKeySequence::Save, [this] { current()->saveProject(); });
    command(files, "saveAs", "项目另存为…", QKeySequence("Ctrl+Shift+S"), [this] { current()->saveProject(true); });
    command(files, "saveAll", "保存所有改动", {}, [this] {
        const int original = pages_->currentIndex();
        for (int i = 0; i < pages_->count(); ++i) {
            auto* page = dynamic_cast<Window*>(pages_->widget(i));
            if (page && page->dirty_) {
                pages_->setCurrentIndex(i);
                if (!page->saveProject())
                    return;
            }
        }
        pages_->setCurrentIndex(original);
    }, false);
    files->addSeparator();
    auto* closeTab = command(files, "closeTab", "关闭当前标签页", QKeySequence("Ctrl+W"),
                            [this] { closePage(pages_->currentIndex()); }, false);
    closeTab->setShortcuts({QKeySequence("Ctrl+W"), QKeySequence("Ctrl+F4")});
    command(files, "quit", "退出", QKeySequence("Alt+F4"), [this] { close(); }, false);

    auto* edit = menuBar()->addMenu("编辑(&E)");
    auto* view = menuBar()->addMenu("视图(&V)");
    auto* go = menuBar()->addMenu("转到(&G)");
    auto* analysis = menuBar()->addMenu("分析(&A)");
    auto* windows = menuBar()->addMenu("窗口(&W)");
    auto* help = menuBar()->addMenu("帮助(&H)");
    const auto click = [this](const char* id) {
        return [this, id] { current()->findChild<QPushButton*>(id)->click(); };
    };
    const auto showTab = [this](const char* id) {
        return [this, id] { panel(current()->findChild<QWidget*>(id)); };
    };
    command(edit, "previousSnapshot", "回到父版本", QKeySequence("Alt+Up"), click("undo"));
    command(edit, "replaySnapshot", "重放基准编辑", {}, click("replayEdit"));
    edit->addSeparator();
    command(edit, "copyLine", "复制地址与汇编\tCtrl+C", {}, [this] {
        current()->code_->findChild<QAction*>("copyInstruction")->trigger();
    });
    command(edit, "findLine", "查找当前函数…\tCtrl+F", {}, [this] { current()->findInstruction(); });
    command(edit, "changeName", "重命名或恢复原名…\tF2", {}, [this] {
        current()->annotate(current()->selected().address, false);
    }, true, true);
    command(edit, "changeComment", "编辑注释…\t;", {}, [this] {
        current()->annotate(current()->selected().address, true);
    }, true, true);
    command(edit, "toggleBookmark", "切换书签\tCtrl+B", {}, [this] { current()->toggleBookmark(); }, true, true);

    auto* side = command(view, "showNavigator", "左侧导航与流程", QKeySequence("Ctrl+Alt+1"), [this] {
        auto* pane = current()->findChild<QWidget*>("navigatorPane");
        pane->setVisible(pane->isHidden());
    });
    auto* graph = command(view, "showFlow", "控制流图\tSpace", {}, [this] {
        current()->findChild<QCheckBox*>("showGraph")->click();
    });
    auto* inspector = command(view, "showInspector", "底部检查器", QKeySequence("Ctrl+Alt+3"), [this] {
        auto* pane = current()->findChild<QWidget*>("inspectorPane");
        pane->setVisible(pane->isHidden());
    });
    auto* raw = command(view, "showBytes", "原始字节", QKeySequence("Ctrl+Alt+B"), [this] {
        current()->findChild<QCheckBox*>("rawBytes")->click();
    });
    for (auto* item : {side, graph, inspector, raw})
        item->setCheckable(true);
    connect(view, &QMenu::aboutToShow, this, [this, side, graph, inspector, raw] {
        auto* page = current();
        side->setChecked(page && !page->findChild<QWidget*>("navigatorPane")->isHidden());
        graph->setChecked(page && page->findChild<QCheckBox*>("showGraph")->isChecked());
        inspector->setChecked(page && !page->findChild<QWidget*>("inspectorPane")->isHidden());
        raw->setChecked(page && page->findChild<QCheckBox*>("rawBytes")->isChecked());
    });
    view->addSeparator();
    auto* representation = view->addMenu("代码表示");
    command(representation, "both", "汇编和低层 IR", {}, [this] { current()->findChild<QComboBox*>("listingMode")->setCurrentIndex(0); });
    command(representation, "asm", "仅汇编", {}, [this] { current()->findChild<QComboBox*>("listingMode")->setCurrentIndex(1); });
    command(representation, "ir", "仅低层 IR", {}, [this] { current()->findChild<QComboBox*>("listingMode")->setCurrentIndex(2); });
    command(view, "compareVersions", "版本对比", {}, showTab("differences"));
    command(view, "showPE", "PE 结构", {}, showTab("fields"), true, true);
    command(view, "showSSA", "SSA 定义与使用", {}, showTab("ssa"));
    command(view, "showFields", "字段访问", {}, [this] { panel(current()->layoutPage_); }, true, true);
    command(view, "showLibrary", "静态库签名", {}, [this] { panel(current()->signaturePage_); }, true, true);
    command(view, "showTrace", "Trace 回放", {}, [this] { panel(current()->replay_); });
    command(view, "showReport", "执行记录与推荐依据", {}, showTab("report"));

    command(go, "goBack", "后退", QKeySequence("Alt+Left"), click("back"));
    command(go, "goForward", "前进", QKeySequence("Alt+Right"), click("forward"));
    command(go, "goAddress", "跳转到地址…", QKeySequence("Ctrl+G"), click("rva"), true, true);
    command(go, "functionStart", "当前函数入口", QKeySequence("Ctrl+Home"), [this] {
        auto* page = current();
        page->navigate(page->workspace_.location().function);
    });
    command(go, "followTarget", "跟随调用或跳转\tEnter", {}, [this] { current()->follow(); }, true, true);
    command(go, "goRefs", "交叉引用\tX", {}, [this] {
        current()->showReferences(current()->selected().address);
    }, true, true);
    go->addSeparator();
    const auto symbols = [this](int kind) {
        return [this, kind] {
            auto* page = current();
            page->findChild<QWidget*>("navigatorPane")->show();
            page->findChild<QComboBox*>("symbolKind")->setCurrentIndex(kind);
            auto* search = page->findChild<QLineEdit*>("symbolSearch");
            search->setFocus();
            search->selectAll();
        };
    };
    command(go, "functions", "查找函数", QKeySequence("Ctrl+P"), symbols(0), true, true);
    command(go, "imports", "导入表", {}, symbols(1), true, true);
    command(go, "bookmarks", "书签", {}, symbols(2), true, true);
    command(go, "comments", "注释", {}, symbols(3), true, true);
    command(go, "libraryMatches", "库候选", {}, symbols(5), true, true);

    command(analysis, "runStep", "单步", QKeySequence(Qt::Key_F10), click("step"));
    command(analysis, "runAll", "运行剩余步骤", QKeySequence(Qt::Key_F5), click("run"));
    command(analysis, "recommendProfile", "推荐分析方案", {}, click("recommend"));
    command(analysis, "branchHere", "从当前版本分支", {}, click("branch"));
    command(analysis, "withoutCache", "无缓存重跑", {}, click("fresh"));
    command(analysis, "showStack", "栈变量与参数", QKeySequence("Ctrl+Alt+S"), [this] {
        panel(current()->stackPage_);
    }, true, true);
    command(analysis, "showSimulation", "IR 模拟", QKeySequence("Ctrl+Alt+M"), [this] {
        panel(current()->simulationPage_);
    }, true, true);
    analysis->addSeparator();
    command(analysis, "loadPlan", "导入方案…", {}, click("import"));
    command(analysis, "savePlanAs", "另存为方案…", {}, click("savePlan"));
    command(analysis, "loadTrace", "导入 Trace…", {}, [this] {
        panel(current()->replay_);
        current()->replay_->onImport();
    });
    analysis->addSeparator();
    auto* pause = command(analysis, "pauseIndex", "暂停模块索引", {}, [this] {
        auto* browser = current()->browser_;
        browser->setPaused(!browser->paused());
    }, true, true);
    pause->setCheckable(true);
    connect(analysis, &QMenu::aboutToShow, this, [this, pause] {
        pause->setChecked(current() && current()->browser_->paused());
    });

    command(windows, "nextDocument", "下一标签页", QKeySequence("Ctrl+Tab"), [this] {
        pages_->setCurrentIndex((pages_->currentIndex() + 1) % pages_->count());
    }, false);
    command(windows, "previousDocument", "上一标签页", QKeySequence("Ctrl+Shift+Tab"), [this] {
        pages_->setCurrentIndex((pages_->currentIndex() + pages_->count() - 1) % pages_->count());
    }, false);
    auto* separator = windows->addSeparator();
    connect(windows, &QMenu::aboutToShow, this, [this, windows, separator] {
        const auto items = windows->actions();
        for (auto* item : items.mid(items.indexOf(separator) + 1))
            delete item;
        for (int i = 0; i < pages_->count(); ++i) {
            auto* tab = windows->addAction(pages_->tabText(i));
            tab->setCheckable(true);
            tab->setChecked(i == pages_->currentIndex());
            connect(tab, &QAction::triggered, this, [this, i] { pages_->setCurrentIndex(i); });
        }
    });

    command(help, "guide", "操作速查", QKeySequence(Qt::Key_F1), [this] {
        QMessageBox::information(this, "Refract 操作速查",
            "Ctrl+O 打开文件或项目，Ctrl+T 新标签，Ctrl+W 关闭。\n"
            "Ctrl+P 搜索函数，Ctrl+G 按 VA、RVA 或文件偏移定位。\n"
            "在指令表按 Enter 跟随，X 查看引用，Alt+← 返回。\n"
            "F2 命名，分号注释，Ctrl+B 添加书签，空格切换图。\n"
            "F10 执行一步，F5 完成流程，Alt+↑ 回到父版本。\n\n"
            "项目内嵌原始 PE 和已导入的分析数据，请留意分享范围。");
    }, false);
    command(help, "about", "关于 Refract", {}, [this] {
        QMessageBox::about(this, "Refract", "Refract 0.1.0\nWindows x86 / x64 静态分析与实验工作区\nQt · Capstone · Boost.Graph");
    }, false);
}
