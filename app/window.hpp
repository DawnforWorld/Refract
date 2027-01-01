#pragma once

#include <refract/workspace.hpp>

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
class ModuleBrowser;

class Window final : public QMainWindow {
public:
    explicit Window(QWidget* parent = nullptr);
    void open(const QString& path, std::optional<std::uint32_t> rva = {});
    void openTrace(const QString& path);
    void openSignatures(const QString& path);
    void openLayout(const QString& path);
    void saveAs(const QString& path);
    void navigate(refract::Address address, std::optional<refract::Address> function = {});
    const refract::Session& session() const { return session_; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    friend class Studio;
    std::function<void(const QString&)> onSaved_;
    std::function<bool(const QString&)> pathInUse_;
    using Id = refract::SnapshotId;
    using Address = refract::Address;
    using Action = std::function<void()>;

    void setup();
    void attempt(const Action& action);
    QPushButton* button(const QString& title, const char* name, Action action);
    void replace(refract::Workspace next);
    void showPage();
    void rememberPage();
    void jumpDialog();
    void moveHistory(bool forward);
    void follow();
    void annotate(Address address, bool comment);
    void updateSymbols();
    void setupNavigation();
    void setupStack();
    void refreshStack();
    void selectStack();
    void setupSimulation();
    void runSimulation();
    void resetSimulation();
    void setupSignatures();
    void addSignature();
    void updateSignatures();
    void signaturesChanged();
    void setupLayout();
    void editLayout();
    void layoutChanged();
    void refreshFields();
    void showReferences(Address target);
    void toggleBookmark();
    void findInstruction();
    void markDirty();
    void loadSample(int index);
    bool allowReplace();
    bool saveProject(bool forceDialog = false);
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

    refract::Workspace workspace_{refract::Session(refract::integerExample(), "整数表达式")};
    refract::Session& session_ = workspace_.page().session;
    std::vector<refract::Profile> choices_ = refract::examples();
    refract::Profile draft_ = choices_.front();
    std::vector<QTreeWidgetItem*> nodes_;
    std::map<Address, QTreeWidgetItem*> rows_;
    bool dirty_ = false;
    bool refreshing_ = false;
    QString sourceFile_;
    QString projectFile_;
    QString lastSearch_;
    ModuleBrowser* browser_{};
    QPushButton* back_{};
    QPushButton* forward_{};
    QPushButton* go_{};
    std::map<Address, refract::Reference> refs_;

    QComboBox* profiles_{};
    QCheckBox* autoRun_{};
    QListWidget* steps_{};
    QTreeWidget* history_{};
    QTreeWidget* code_{};
    GraphView* graph_{};
    QComboBox* graphMode_{};
    Replay* replay_{};
    QLabel* summary_{};
    QLabel* instructionNote_{};
    QLabel* detail_{};
    QTabWidget* tabs_{};
    QPlainTextEdit* report_{};
    QComboBox* compareTo_{};
    QTreeWidget* differences_{};
    QTreeWidget* definitions_{};
    QWidget* stackPage_{};
    QTreeWidget* stackList_{};
    QCheckBox* useCallers_{};
    QCheckBox* windowsAbi_{};
    QLabel* stackInfo_{};
    std::multimap<refract::Location, QTreeWidgetItem*> stackRows_;
    QWidget* simulationPage_{};
    QTreeWidget* simulationSteps_{};
    QLineEdit* simulationInput_{};
    QCheckBox* simulateCalls_{};
    QLabel* simulationInfo_{};
    std::weak_ptr<const refract::Function> simulated_;
    Id simulationVersion_{};
    QWidget* signaturePage_{};
    QLabel* signatureInfo_{};
    QTreeWidget* candidates_{};
    QWidget* layoutPage_{};
    QTreeWidget* accesses_{};
    QLabel* layoutInfo_{};
    std::map<Address, QString> fieldLabels_;
    QComboBox* operands_{};
    QLineEdit* value_{};
    QPushButton* apply_{};
    QLabel* location_{};
};
