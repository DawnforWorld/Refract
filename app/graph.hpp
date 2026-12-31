#pragma once

#include <refract/model.hpp>

#include <QGraphicsView>

#include <functional>

class GraphView final : public QGraphicsView {
public:
    explicit GraphView(QWidget* parent = nullptr);
    void display(const refract::Function& function, const refract::Analysis& analysis);
    void highlight(refract::Address block);
    void fit();
    std::function<void(refract::Address)> onSelect;

protected:
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    std::map<refract::Address, QGraphicsRectItem*> cards_;
    bool manualZoom_ = false;
};
