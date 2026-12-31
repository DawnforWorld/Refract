#include "test.hpp"
#include "window.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QGraphicsItem>
#include <QGraphicsView>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>

using namespace refract;

namespace {
void desktop()
{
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
    CHECK(ssa->topLevelItemCount() == 4);
    code->setCurrentItem(code->topLevelItem(4));
    CHECK(value->text() == "12");
    bool clicked = false;
    for (auto* item : graph->scene()->items()) {
        if (item->data(0).toULongLong() == entry) {
            QTest::mouseClick(graph->viewport(), Qt::LeftButton, Qt::NoModifier,
                              graph->mapFromScene(item->sceneBoundingRect().center()));
            clicked = true;
            break;
        }
    }
    CHECK(clicked && code->currentItem() == code->topLevelItem(0));
    code->setCurrentItem(code->topLevelItem(1));
    CHECK(value->text() == "0x14000100B");
    value->setText("0x140001004");
    click("apply");
    CHECK(session.current().analysis->reachable.size() == 3 && diff->topLevelItemCount() > 3);
    CHECK(ssa->topLevelItemCount() == 2);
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
}
} // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    return runTests(desktop);
}
