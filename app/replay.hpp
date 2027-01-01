#pragma once

#include <refract/trace.hpp>

#include <QWidget>

#include <functional>

class QComboBox;
class QLineEdit;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

class Replay final : public QWidget {
public:
    explicit Replay(QWidget* parent = nullptr);
    void setTrace(refract::Trace trace);
    const refract::Trace& trace() const { return trace_; }
    void seek(refract::EventId id);
    std::function<void()> onImport;
    std::function<void(refract::Address)> locate;

private:
    void filter(bool selectFirst = true);
    void jump();
    void showEvent();
    void moveBy(int delta);
    refract::Trace trace_;
    QComboBox* threads_;
    QLineEdit* sequence_;
    QLabel* title_;
    QTreeWidget* events_;
    std::vector<QTreeWidgetItem*> rows_;
};
