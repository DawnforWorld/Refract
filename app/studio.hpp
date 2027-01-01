#pragma once

#include <QMainWindow>
#include <QSettings>

#include <cstdint>
#include <functional>
#include <optional>

class QTabWidget;
class QListWidget;
class Window;

class Studio final : public QMainWindow {
public:
    explicit Studio(const QString& settingsFile = {});
    Window* current() const;
    void openFile(const QString& path, std::optional<std::uint32_t> rva = {});

protected:
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    using Action = std::function<void()>;
    void attempt(const Action& action);
    void menus();
    void sync();
    void titles();
    void home();
    void add(Window* window);
    void sample(int index);
    void choose(bool withRva);
    void closePage(int index);
    void remember(const QString& path);
    void recents();
    void fillList(QListWidget* list);
    Window* owner(const QString& path) const;
    QString file(const Window* page) const;
    void panel(QWidget* widget);
    QAction* command(QMenu* menu, const char* name, const QString& title, const QKeySequence& shortcut,
                     Action action, bool needsPage = true, bool needsModule = false);

    QSettings settings_;
    QTabWidget* pages_{};
    QMenu* recent_{};
    QStringList paths_;
    QList<QAction*> documents_, modules_;
};
