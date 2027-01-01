#include "studio.hpp"
#include "window.hpp"

#include <QAction>
#include <QApplication>
#include <QMessageBox>
#include <QScreen>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("Refract");
    Studio window;
    if (app.arguments().contains("--check")) {
        auto* sample = window.findChild<QAction*>("sample64");
        if (!sample)
            return 1;
        sample->trigger();
        return !window.current() || window.current()->session().current().analysis->reachable.empty();
    }
    const auto available = window.screen()->availableGeometry().size();
    if (window.width() > available.width() || window.height() + 48 > available.height())
        window.showMaximized();
    else
        window.show();
    for (const auto& path : app.arguments().mid(1)) {
        try {
            window.openFile(path);
        } catch (const std::exception& e) {
            QMessageBox::warning(&window, "打开失败", QString::fromUtf8(e.what()));
        }
    }
    return app.exec();
}
