#pragma once

#include <refract/model.hpp>

#include <QGraphicsView>

#include <functional>

class GraphView final : public QGraphicsView {
public:
    enum Mode { assembly, ir, overview };
    explicit GraphView(QWidget* parent = nullptr);
    void display(const refract::Function& function, const refract::Analysis& analysis, Mode mode);
    void annotate(refract::Address address, const QString& text);
    void highlight(refract::Address block, refract::Address instruction);
    void fit();
    std::function<void(refract::Address)> onSelect;

protected:
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    std::map<refract::Address, QGraphicsRectItem*> cards_;
    std::map<refract::Address, QGraphicsSimpleTextItem*> lines_;
    QGraphicsSimpleTextItem* current_{};
    refract::Address active_{};
    void autoFit(bool all);
    bool manualZoom_ = false;
};
