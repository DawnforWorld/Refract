#include "window.hpp"

#include <QApplication>
#include <QMessageBox>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("Refract");
    Window window;
    if (app.arguments().contains("--check"))
        return window.session().current().analysis->reachable.empty() ? 1 : 0;
    window.show();
    if (app.arguments().size() > 1) {
        try {
            window.open(app.arguments().at(1));
        } catch (const std::exception& e) {
            QMessageBox::warning(&window, "打开失败", QString::fromUtf8(e.what()));
        }
    }
    return app.exec();
}
