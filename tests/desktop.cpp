#include "test.hpp"
#include "window.hpp"
#include "studio.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QGraphicsItem>
#include <QGraphicsView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableView>
#include <QTabWidget>
#include <QTimer>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

using namespace refract;

namespace {
void studio()
{
    QTemporaryDir temp;
    const auto settings = temp.filePath("state.ini");
    Studio studio(settings);
    studio.setAttribute(Qt::WA_DontShowOnScreen);
    studio.show();
    QApplication::processEvents();
    auto* pages = studio.findChild<QTabWidget*>("documents");
    CHECK(pages && pages->count() == 1 && !studio.current());
    CHECK(studio.menuBar()->actions().size() == 7);
    const auto action = [&](const char* name) {
        auto* result = studio.findChild<QAction*>(name);
        CHECK(result);
        return result;
    };
    const auto trigger = [&](const char* name) {
        auto* item = action(name);
        CHECK(item->isEnabled());
        item->trigger();
        QApplication::processEvents();
    };
    const auto capture = [&](const QString& suffix) {
        if (qEnvironmentVariableIsSet("REFRACT_SCREENSHOT"))
            CHECK(studio.grab().save(qEnvironmentVariable("REFRACT_SCREENSHOT") + suffix));
    };
    CHECK(!action("runAll")->isEnabled() && !action("showPE")->isEnabled());
    capture(".start.png");
    trigger("sampleInt");
    auto* first = studio.current();
    CHECK(first && pages->count() == 1 && !action("pauseIndex")->isEnabled());
    trigger("runStep");
    CHECK(first->session().current().next == 1 && pages->tabText(0).contains("●"));
    const auto sample = temp.filePath("demo.refract");
    first->saveAs(sample);
    CHECK(!pages->tabText(0).contains("●"));
    trigger("newTab");
    CHECK(pages->count() == 2 && !studio.current());
    CHECK(pages->currentWidget()->findChild<QListWidget*>("recentFiles")->count() == 1);
    const auto dll = QApplication::applicationDirPath() + "/module_fixture.dll";
    studio.openFile(dll);
    auto* second = studio.current();
    CHECK(first != second && pages->count() == 2);
    CHECK(action("pauseIndex")->isEnabled());
    trigger("pauseIndex");
    CHECK(action("pauseIndex")->isChecked());
    trigger("pauseIndex");
    trigger("showInspector");
    CHECK(second->findChild<QWidget*>("inspectorPane")->isHidden());
    trigger("showPE");
    CHECK(second->findChild<QTreeWidget*>("fields")->isVisible());
    trigger("showNavigator");
    CHECK(second->findChild<QWidget*>("navigatorPane")->isHidden());
    trigger("bookmarks");
    CHECK(second->findChild<QWidget*>("navigatorPane")->isVisible());
    CHECK(second->findChild<QComboBox*>("symbolKind")->currentIndex() == 2);
    trigger("functions");
    auto* search = second->findChild<QLineEdit*>("symbolSearch");
    search->setText("shipping_cost");
    QTest::keyClick(search, Qt::Key_Return);
    const auto location = second->session().current().function->entry;
    trigger("showStack");
    auto* events = second->findChild<QTreeWidget*>("stackEvents");
    auto* abi = second->findChild<QCheckBox*>("windowsAbi");
    CHECK(events && events->isVisible() && abi && !abi->isChecked());
    const auto count = events->topLevelItemCount();
    CHECK(count > 0);
    abi->click();
    CHECK(events->topLevelItemCount() > count);
    abi->click();
    trigger("showSimulation");
    auto* inputs = second->findChild<QLineEdit*>("simulationInput");
    auto* steps = second->findChild<QTreeWidget*>("simulationSteps");
    CHECK(inputs && steps && inputs->isVisible());
    inputs->setText("rsp=0x100000 rcx=7 rdx=4 rdi=0");
    second->findChild<QPushButton*>("simulate")->click();
    CHECK(steps->topLevelItemCount() >= 2);
    CHECK(second->findChild<QLabel*>("simulationInfo")->text().contains("call"));
    second->findChild<QPushButton*>("simNext")->click();
    CHECK(steps->currentItem() == steps->topLevelItem(1));
    second->findChild<QPushButton*>("simPrev")->click();
    CHECK(steps->currentItem() == steps->topLevelItem(0));
    second->findChild<QCheckBox*>("simulateCalls")->click();
    second->findChild<QPushButton*>("simulate")->click();
    CHECK(second->findChild<QLabel*>("simulationInfo")->text().contains("rax=0xE2"));
    capture(".simulate.png");
    inputs->clear();
    CHECK(!steps->topLevelItemCount());
    trigger("goRefs");
    trigger("showBytes");
    CHECK(!second->findChild<QTreeWidget*>("code")->isColumnHidden(1));
    trigger("showBytes");
    rejects([&] { second->saveAs(sample); });
    rejects([&] { studio.openFile(temp.filePath("missing.exe")); });
    CHECK(studio.current() == second && pages->count() == 2);
    trigger("newTab");
    capture(".recent.png");
    auto* recent = studio.findChild<QMenu*>("recentMenu");
    CHECK(recent->actions().front()->shortcut() == QKeySequence("Ctrl+1"));
    recent->actions().front()->trigger();
    CHECK(studio.current() == second && pages->count() == 3);
    CHECK(second->session().current().function->entry == location);
    trigger("previousDocument");
    CHECK(studio.current() == first);
    trigger("nextDocument");
    CHECK(studio.current() == second);
    capture(".studio.png");
    studio.openFile(sample);
    CHECK(studio.current() == first && first->session().current().next == 1);
    trigger("runAll");
    CHECK(first->session().current().next == 3 && second->session().cursor() == 0);
    QTimer::singleShot(0, [] {
        if (auto* prompt = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
            prompt->button(QMessageBox::Cancel)->click();
    });
    trigger("closeTab");
    CHECK(studio.current() == first && pages->count() == 3);
    trigger("saveCurrent");
    trigger("closeTab");
    CHECK(pages->count() == 2);
    studio.openFile(sample);
    CHECK(studio.current()->session().current().next == 3);
    recent->actions().back()->trigger();
    CHECK(recent->actions().size() == 1 && !recent->actions().front()->isEnabled());
    Studio blank(settings);
    CHECK(!blank.findChild<QMenu*>("recentMenu")->actions().front()->isEnabled());
    for (const auto& path : qEnvironmentVariable("REFRACT_TEST_PROJECTS").split(';', Qt::SkipEmptyParts)) {
        studio.openFile(path);
        trigger("pauseIndex");
        trigger("bookmarks");
        trigger("goRefs");
        CHECK(studio.current()->session().current().function->blocks.size() > 0);
        capture(".project.png");
        trigger("showStack");
        capture(".stack.png");
    }
}

void desktop()
{
    {
        QTemporaryDir temp;
        auto file = examplePe(Architecture::x64);
        const Bytes code{0x53,0xe8,1,0,0,0,0xc3,0x48,0x8b,0x44,0x24,8,0xc3};
        std::copy(code.begin(), code.end(), file.begin()+0x200);
        auto ws = Workspace::open(file, "stack");
        auto base = ws.location().function;
        ws.focus(base+1);
        ws.navigate(base+7);
        QFile project(temp.filePath("stack.refract"));
        CHECK(project.open(QIODevice::WriteOnly));
        project.write(QByteArray::fromStdString(ws.save()));
        project.close();
        Window page;
        page.setAttribute(Qt::WA_DontShowOnScreen);
        page.open(project.fileName());
        page.show();
        auto* list = page.findChild<QTreeWidget*>("stackEvents");
        auto* toggle = page.findChild<QCheckBox*>("useCallers");
        auto* tabs = page.findChild<QTabWidget*>();
        tabs->setCurrentWidget(toggle->parentWidget());
        QApplication::processEvents();
        CHECK(list->selectedItems().size() == 1);
        CHECK(list->selectedItems().first()->text(7) == "rbx");
        toggle->click();
        CHECK(list->selectedItems().first()->text(7) == "?");
        toggle->click();
        auto* source = list->selectedItems().first()->child(0);
        CHECK(source);
        list->itemActivated(source, 0);
        CHECK(page.session().current().function->entry == base);
        CHECK(list->selectedItems().first()->text(7) == "rbx");
        page.findChild<QPushButton*>("back")->click();
        CHECK(page.session().current().function->entry == base+7);
        CHECK(list->selectedItems().first()->text(7) == "rbx");
        QFile trace(temp.filePath("observed.json"));
        CHECK(trace.open(QIODevice::WriteOnly));
        trace.write(QString(R"({"traceVersion":1,"staticEntry":%1,"runtimeEntry":1024,
            "run":"fixture","module":"sample","codeVersion":"1","events":[
            {"thread":9,"seq":4,"pc":1024,"sp":512,"bytes":[72,139,68,36,8],
             "reads":[{"memory":520,"size":8,"value":19}],"writes":[]}]})")
                        .arg(base+7).toUtf8());
        trace.close();
        page.openTrace(trace.fileName());
        tabs->setCurrentWidget(toggle->parentWidget());
        auto* observed = list->selectedItems().first()->child(0);
        CHECK(observed && observed->text(0).contains("0x13"));
        CHECK(list->selectedItems().first()->text(7) == "rbx");
        list->itemActivated(observed, 0);
        CHECK(page.findChild<QComboBox*>("threads")->currentData().toUInt() == 9);
        CHECK(page.findChild<QLineEdit*>("sequence")->text() == "4");
    }
    Window window;
    window.setAttribute(Qt::WA_DontShowOnScreen);
    window.show();
    QApplication::processEvents();
    auto* code = window.findChild<QTreeWidget*>("code");
    auto* history = window.findChild<QTreeWidget*>("history");
    auto* plans = window.findChild<QComboBox*>("profiles");
    auto* value = window.findChild<QLineEdit*>("value");
    auto* steps = window.findChild<QListWidget*>("steps");
    auto* graph = window.findChild<QGraphicsView*>("graph");
    auto* diff = window.findChild<QTreeWidget*>("differences");
    const auto click = [&](const char* name) {
        auto* button = window.findChild<QPushButton*>(name);
        CHECK(button && button->isEnabled());
        button->click();
        QApplication::processEvents();
    };
    const auto& session = window.session();
    auto* examples = window.findChild<QTreeWidget*>("experiments");
    CHECK(examples->topLevelItemCount() == 5);
    CHECK(examples->topLevelItem(3)->text(4) == "未比较");
    CHECK(examples->topLevelItem(4)->text(4) == "256 / 256");
    CHECK(code->topLevelItemCount() == 2);
    click("step");
    CHECK(session.current().next == 1);
    click("run");
    CHECK(code->topLevelItem(1)->text(3) == "return 30");
    plans->activated(1);
    click("run");
    CHECK(code->topLevelItem(1)->text(3) == "return 10 + 20");
    window.findChild<QAction*>("core.ir.constant-folding")->trigger();
    click("run");
    CHECK(code->topLevelItem(1)->text(3) == "return 30");
    CHECK(steps->count() == 4);
    steps->setCurrentRow(3);
    click("up");
    CHECK(steps->currentRow() == 2);
    click("down");
    click("remove");
    CHECK(steps->count() == 3);
    history->setCurrentItem(history->topLevelItem(0));
    CHECK(session.cursor() == 0);
    code->setCurrentItem(code->topLevelItem(0));
    value->setText("13");
    click("apply");
    CHECK(diff->topLevelItem(0)->text(2).contains("13"));
    const auto original = session.cursor();
    click("undo");
    CHECK(session.cursor() == 0);
    window.findChild<QComboBox*>("baseline")->setCurrentIndex(static_cast<int>(original));
    click("replayEdit");
    CHECK(session.cursor() != original && value->text() == "13");
    window.findChild<QComboBox*>("baseline")->setCurrentIndex(0);
    window.findChild<QCheckBox*>("autoRun")->setChecked(true);
    click("recommend");
    CHECK(code->topLevelItem(1)->text(3) == "return 30");
    CHECK(window.findChild<QPlainTextEdit*>("report")->isVisible());

    QTemporaryDir dir;
    const auto path = dir.filePath("菱形.exe");
    QFile file(path);
    const auto bytes = examplePe(Architecture::x64);
    CHECK(file.open(QIODevice::WriteOnly));
    CHECK(file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size()) == 1024);
    file.close();
    window.open(path);
    QApplication::processEvents();
    const auto entry = session.current().function->entry;
    CHECK(code->topLevelItemCount() == 7);
    auto* ssa = window.findChild<QTreeWidget*>("ssa");
    CHECK(ssa->findItems("φ(rax)", Qt::MatchContains, 0).size() == 1);
    code->setCurrentItem(code->topLevelItem(4));
    CHECK(value->text() == "12");
    bool clicked = false;
    for (auto* item : graph->scene()->items()) {
        if (item->data(0).toULongLong() == entry) {
            QTest::mouseClick(graph->viewport(), Qt::LeftButton, Qt::NoModifier,
                              graph->mapFromScene(item->sceneBoundingRect().topLeft() + QPointF(30, 14)));
            clicked = true;
            break;
        }
    }
    CHECK(clicked && code->currentItem() == code->topLevelItem(0));
    auto* graphMode = window.findChild<QComboBox*>("graphMode");
    graphMode->setCurrentIndex(1);
    for (auto* item : graph->scene()->items()) {
        if (item->data(1).toULongLong() == entry + 2) {
            QTest::mouseClick(graph->viewport(), Qt::LeftButton, Qt::NoModifier,
                              graph->mapFromScene(item->sceneBoundingRect().center()));
            break;
        }
    }
    CHECK(code->currentItem() == code->topLevelItem(1));
    graphMode->setCurrentIndex(2);
    graphMode->setCurrentIndex(0);
    auto* listing = window.findChild<QComboBox*>("listingMode");
    listing->setCurrentIndex(1);
    CHECK(code->isColumnHidden(3));
    listing->setCurrentIndex(2);
    CHECK(code->isColumnHidden(2) && !code->isColumnHidden(3));
    listing->setCurrentIndex(0);
    auto* raw = window.findChild<QCheckBox*>("rawBytes");
    raw->click();
    CHECK(!code->isColumnHidden(1));
    raw->click();
    window.findChild<QCheckBox*>("showGraph")->click();
    CHECK(!graph->isVisible());
    window.findChild<QCheckBox*>("showGraph")->click();
    code->setCurrentItem(code->topLevelItem(1));
    CHECK(value->text() == "0x14000100B");
    value->setText("0x140001004");
    click("apply");
    CHECK(session.current().analysis->reachable.size() == 3 && diff->topLevelItemCount() > 3);
    CHECK(ssa->findItems("φ(rax)", Qt::MatchContains, 0).isEmpty());
    click("branch");
    CHECK(session.current().analysis->reachable.size() == 3);
    if (qEnvironmentVariableIsSet("REFRACT_SCREENSHOT"))
        CHECK(window.grab().save(qEnvironmentVariable("REFRACT_SCREENSHOT")));
    click("fresh");
    CHECK(!session.current().cached);
    CHECK(file.open(QIODevice::ReadOnly));
    CHECK(file.readAll() == QByteArray(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    QFile project(dir.filePath("项目.refract"));
    CHECK(project.open(QIODevice::WriteOnly));
    project.write(QByteArray::fromStdString(session.save()));
    project.close();
    const auto id = session.cursor();
    window.open(project.fileName());
    CHECK(session.cursor() == id && session.current().analysis->reachable.size() == 3);
    rejects([&] { window.openTrace("data/diamond.trace.json"); });
    window.findChild<QAction*>("sample1")->trigger();
    window.openTrace("data/diamond.trace.json");
    auto* events = window.findChild<QTreeWidget*>("events");
    CHECK(events->topLevelItemCount() == 11 && events->currentItem() == events->topLevelItem(0));
    window.findChild<QComboBox*>("threads")->setCurrentIndex(1);
    auto* seq = window.findChild<QLineEdit*>("sequence");
    seq->setText("3");
    click("seek");
    CHECK(events->currentItem() == events->topLevelItem(3));
    CHECK(code->currentItem()->text(0) == "0x401004");
    seq->setText("4");
    click("seek");
    CHECK(events->currentItem() == events->topLevelItem(3));
    click("nextEvent");
    CHECK(events->currentItem() == events->topLevelItem(5));
    CHECK(code->currentItem()->text(0) == "0x401010");
    const auto stored = dir.filePath("完整工作区.refract");
    window.saveAs(stored);
    window.open(stored);
    CHECK(events->topLevelItemCount() == 11);
    CHECK(code->currentItem()->text(0) == "0x401010");

    const auto dll = QApplication::applicationDirPath() + "/module_fixture.dll";
    window.open(dll);
    QApplication::processEvents();
    auto* symbols = window.findChild<QTableView*>("symbols");
    auto* search = window.findChild<QLineEdit*>("symbolSearch");
    auto* references = window.findChild<QTreeWidget*>("references");
    CHECK(window.findChild<QTreeWidget*>("fields")->topLevelItemCount() > 12);
    search->setText("check_result");
    CHECK(symbols->model()->rowCount() == 1);
    QTest::keyClick(search, Qt::Key_Return);
    const auto caller = session.current().function->entry;
    CHECK(plans->currentText().startsWith("PE") && steps->count() == nativeProfile().steps.size());
    click("run");
    CHECK(session.current().plan == nativeProfile() && session.current().next == nativeProfile().steps.size());
    const auto calls = code->findItems("local_helper", Qt::MatchContains, 4);
    CHECK(calls.size() == 1);
    code->setCurrentItem(calls.front());
    const auto callSite = code->currentItem()->text(0);
    const auto action = [&](const QString& title) {
        for (auto* a : code->actions())
            if (a->text().contains(title)) {
                a->trigger();
                return;
            }
        CHECK(false);
    };
    action("书签");
    CHECK(code->currentItem()->text(4).contains("★"));
    action("跟随");
    const auto callee = session.current().function->entry;
    CHECK(callee != caller);
    CHECK(!references->findItems("check_result", Qt::MatchContains, 2).isEmpty());
    QTimer::singleShot(0, [] {
        auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
        if (dialog) {
            dialog->setTextValue("本地辅助函数");
            dialog->accept();
        }
    });
    action("重命名");
    click("step");
    const auto stepId = session.cursor();
    click("back");
    CHECK(session.current().function->entry == caller && code->currentItem()->text(0) == callSite);
    CHECK(code->currentItem()->text(4).contains("本地辅助函数"));
    click("forward");
    CHECK(session.current().function->entry == callee && session.cursor() == stepId);
    click("back");
    window.saveAs(stored);
    window.open(stored);
    CHECK(code->currentItem()->text(0) == callSite && code->currentItem()->text(4).contains("★"));
    action("跟随");
    CHECK(session.current().function->entry == callee && session.cursor() == stepId);
    if (qEnvironmentVariableIsSet("REFRACT_SCREENSHOT")) {
        action("查看交叉引用");
        QApplication::processEvents();
        CHECK(window.grab().save(qEnvironmentVariable("REFRACT_SCREENSHOT") + ".module.png"));
    }
    window.open(QApplication::applicationDirPath() + "/sample_catalog.dll");
    search->setText("weighted_total");
    QTest::keyClick(search, Qt::Key_Return);
    QTimer::singleShot(0, [] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog && dialog->findChild<QLineEdit*>("signatureName")) {
            dialog->findChild<QLineEdit*>("signatureLibrary")->setText("SampleMath");
            dialog->findChild<QLineEdit*>("signatureVersion")->setText("1");
            dialog->findChild<QLineEdit*>("signatureBuild")->setText("msvc");
            dialog->findChild<QLineEdit*>("signaturePrototype")->setText("unsigned weighted_total(unsigned, unsigned)");
            dialog->accept();
        }
    });
    click("addSignature");
    auto* matches = window.findChild<QTreeWidget*>("candidates");
    CHECK(matches->topLevelItemCount() == 1);
    window.saveAs(stored);
    QFile archive(stored);
    CHECK(archive.open(QIODevice::ReadOnly));
    const auto reference = Workspace::load(archive.readAll().toStdString());
    archive.close();
    QFile catalog(dir.filePath("library.json"));
    CHECK(catalog.open(QIODevice::WriteOnly));
    catalog.write(QByteArray::fromStdString(reference.module()->exportSignatures()));
    catalog.close();
    window.open(dll);
    window.openSignatures(catalog.fileName());
    search->setText("shipping_cost");
    QTest::keyClick(search, Qt::Key_Return);
    CHECK(QTest::qWaitFor([&] { return !code->findItems("weighted_total", Qt::MatchContains, 4).isEmpty(); }, 3000));
    code->setCurrentItem(code->findItems("weighted_total", Qt::MatchContains, 4).front());
    CHECK(matches->topLevelItemCount() == 1 && matches->topLevelItem(0)->text(0).contains("目标"));
    CHECK(matches->topLevelItem(0)->text(4).startsWith("unsigned"));
    if (qEnvironmentVariableIsSet("REFRACT_SCREENSHOT"))
        CHECK(window.grab().save(qEnvironmentVariable("REFRACT_SCREENSHOT") + ".library.png"));
    matches->itemActivated(matches->topLevelItem(0), 1);
    CHECK(matches->topLevelItem(0)->text(3).contains("手工名"));
    action("跟随");
    CHECK(matches->topLevelItem(0)->text(0).contains("当前"));
    auto* kind = window.findChild<QComboBox*>("symbolKind");
    kind->setCurrentText("库候选");
    CHECK(symbols->model()->rowCount() == 1);

    auto typed = bytes;
    const Bytes read{0x8b, 0x41, 4, 0x83, 0xf8, 1, 0xc3};
    std::copy(read.begin(), read.end(), typed.begin() + 0x200);
    QFile input(dir.filePath("fields.exe"));
    CHECK(input.open(QIODevice::WriteOnly));
    input.write(reinterpret_cast<const char*>(typed.data()), typed.size());
    input.close();
    window.open(input.fileName());
    QTimer::singleShot(0, [] {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog && dialog->findChild<QPlainTextEdit*>("layoutText")) {
            dialog->findChild<QPlainTextEdit*>("layoutText")->setPlainText(R"({
                "schemaVersion":1,"platform":"windows","arch":"x64","mode":"unknown",
                "source":"Inventory","version":"1","types":{"Item":[
                {"offset":4,"bits":32,"type":"unsigned","name":"quantity"}]},
                "bindings":[{"functionRva":4096,"input":"rcx","structure":"Item","id":"item"}]})");
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
        }
    });
    click("editLayout");
    auto* fields = window.findChild<QTreeWidget*>("accesses");
    CHECK(fields->topLevelItemCount() == 1);
    CHECK(code->topLevelItem(0)->text(4) == "Item.quantity");
    fields->itemActivated(fields->topLevelItem(0), 4);
    CHECK(code->currentItem() == code->topLevelItem(1));
    window.saveAs(stored);
    window.open(stored);
    CHECK(fields->topLevelItemCount() == 1 && fields->topLevelItem(0)->text(5).contains("Inventory"));
    click("clearLayout");
    CHECK(fields->topLevelItemCount() == 0 && code->topLevelItem(0)->text(4).isEmpty());
}
} // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    return runTests([] { desktop(); studio(); });
}
