#pragma once

#include <refract/module.hpp>

#include <QWidget>

#include <functional>

class QLabel;
class QComboBox;
class QLineEdit;
class QTableView;
class QTabWidget;
class QTreeWidget;
class QTimer;
class SymbolModel;

class ModuleBrowser final : public QWidget {
public:
    using Address = refract::Address;
    explicit ModuleBrowser(QWidget* parent = nullptr);
    void setupTabs(QTabWidget* tabs);
    void attach(refract::Module* module);
    void showReferences(Address target, Address function, bool bringToFront);
    void refreshList();
    void setPaused(bool paused);
    void setForeground(bool foreground);
    bool paused() const { return paused_; }
    std::function<void(Address, std::optional<Address>)> onJump;
    std::function<void(Address)> onRename;
    std::function<void(Address)> onReferences;
    std::function<void()> onIndex;

private:
    void advance();
    void refreshFields();
    void showItem(int row);
    refract::Module* module_{};
    SymbolModel* model_;
    QComboBox* kind_;
    QLineEdit* search_;
    QLabel* status_;
    QTableView* symbols_;
    QTimer* timer_;
    QTabWidget* tabs_{};
    QTreeWidget* refs_{};
    QTreeWidget* fields_{};
    std::optional<Address> target_, function_;
    std::size_t lastUpdate_{};
    bool paused_{};
    bool foreground_{true};
};
