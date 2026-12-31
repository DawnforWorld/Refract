#pragma once

#include <refract/session.hpp>

#include <QMainWindow>

#include <functional>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;
class GraphView;
class Replay;

class Window final : public QMainWindow {
public:
    explicit Window(QWidget* parent = nullptr);
    void open(const QString& path, std::optional<std::uint32_t> rva = {});
    void openTrace(const QString& path);
    const refract::Session& session() const { return session_; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    using Id = refract::SnapshotId;
    using Address = refract::Address;
    using Action = std::function<void()>;

    void setup();
    void attempt(const Action& action);
    QPushButton* button(const QString& title, const char* name, Action action);
    void replace(refract::Session next);
    void loadSample(int index);
    bool allowReplace();
    bool saveProject();
    void importPlan();
    void savePlan();
    void activate(int index);
    void recommend();
    void changeOrder(int delta);
    void addPass(const std::string& pass);
    void refreshSteps(int row = -1);
    void run(bool one, bool restart = false, bool cache = true);
    void refresh();
    void refreshHistory();
    void refreshCode();
    void inspect();
    void edit();
    void compare();
    void refreshSsa();
    const refract::Instruction& selected() const;

    refract::Session session_{refract::integerExample(), "整数表达式"};
    std::vector<refract::Profile> choices_ = refract::examples();
    refract::Profile draft_ = choices_.front();
    std::vector<QTreeWidgetItem*> nodes_;
    std::map<Address, QTreeWidgetItem*> rows_;
    bool dirty_ = false;
    bool refreshing_ = false;
    QString sourceFile_;
    QString projectFile_;

    QComboBox* profiles_{};
    QCheckBox* autoRun_{};
    QListWidget* steps_{};
    QTreeWidget* history_{};
    QTreeWidget* code_{};
    GraphView* graph_{};
    Replay* replay_{};
    QLabel* summary_{};
    QLabel* detail_{};
    QTabWidget* tabs_{};
    QPlainTextEdit* report_{};
    QComboBox* compareTo_{};
    QTreeWidget* differences_{};
    QTreeWidget* definitions_{};
    QComboBox* operands_{};
    QLineEdit* value_{};
    QPushButton* apply_{};
    QLabel* location_{};
};
