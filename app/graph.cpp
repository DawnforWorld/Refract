#include "graph.hpp"

#include <QGraphicsItem>
#include <QMouseEvent>
#include <QWheelEvent>

#include <algorithm>
#include <deque>

using namespace refract;

namespace {
constexpr int cardWidth = 206;
constexpr int cardHeight = 76;
constexpr int column = cardWidth + 36;
constexpr int row = cardHeight + 68;

QString str(const std::string& text) { return QString::fromStdString(text); }

std::map<Address, int> levels(const Function& f)
{
    std::map<Address, int> result{{f.entry, 0}};
    std::deque<Address> todo{f.entry};
    int last = 0;
    while (!todo.empty()) {
        const auto id = todo.front();
        todo.pop_front();
        for (const auto& e : f.blocks.at(id).back().exits) {
            if (!e.target || result.contains(*e.target))
                continue;
            last = result[id] + 1;
            result[*e.target] = last;
            todo.push_back(*e.target);
        }
    }
    for (const auto& [id, _] : f.blocks)
        if (!result.contains(id))
            result[id] = ++last;
    return result;
}

QColor color(const Edge& edge)
{
    if (!edge.target)
        return QColor("#f7bb62");
    if (edge.kind == EdgeKind::taken)
        return QColor("#4ed8b1");
    if (edge.kind == EdgeKind::fallthrough)
        return QColor("#f18ea7");
    return QColor("#829bd6");
}
} // namespace

GraphView::GraphView(QWidget* parent) : QGraphicsView(parent)
{
    setObjectName("graph");
    setScene(new QGraphicsScene(this));
    setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    setDragMode(ScrollHandDrag);
    setTransformationAnchor(AnchorUnderMouse);
    setBackgroundBrush(QColor("#101620"));
    setToolTip("点击块定位指令 · 拖动平移 · Ctrl + 滚轮缩放");
}

void GraphView::display(const Function& function, const Analysis& analysis)
{
    cards_.clear();
    scene()->clear();
    const auto depth = levels(function);
    std::map<int, int> sizes, used;
    for (const auto& [_, level] : depth)
        ++sizes[level];

    auto label = [&](const QString& text, const QColor& ink, QPointF pos, bool bold = false) {
        QFont font("Consolas");
        font.setPixelSize(14);
        font.setBold(bold);
        auto* item = scene()->addSimpleText(text, font);
        item->setBrush(ink);
        item->setPos(pos);
        return item;
    };

    for (const auto& [id, block] : function.blocks) {
        const auto level = depth.at(id);
        const auto x = (used[level]++ - (sizes.at(level) - 1) / 2.0) * column;
        const auto y = level * row;
        const bool live = analysis.reachable.contains(id);
        const auto rect = QRectF(x - cardWidth / 2, y, cardWidth, cardHeight);
        auto* card = scene()->addRect(rect, QPen(QColor("#40516a")), QColor("#1c2738"));
        card->setData(0, QVariant::fromValue<qulonglong>(id));
        card->setZValue(1);
        if (!live)
            card->setOpacity(0.65);
        cards_[id] = card;
        QStringList lines;
        for (const auto& inst : block)
            lines << str(refract::render(inst, function.arch));
        card->setToolTip(lines.mid(0, 20).join("\n"));
        const auto title = str(hex(id)) + (id == function.entry ? "  ENTRY" : "");
        const auto info = !live ? "UNREACHABLE" : analysis.idom.contains(id)
            ? "idom  " + str(hex(analysis.idom.at(id))) : QString("root  /  %1 instr.").arg(block.size());
        const auto& term = block.back();
        const auto last = term.bytes.empty() ? lines.back().left(21)
            : term.op == Operation::branch ? str(term.assembly).section(' ', 0, 0)
                                           : str(term.assembly).left(21);
        label(title, live ? "#a6c4ff" : "#9ba7ba", rect.topLeft() + QPointF(11, 8), true)->setParentItem(card);
        label(last, "#edf2fc", rect.topLeft() + QPointF(11, 29))->setParentItem(card);
        label(info, live ? "#91a3bc" : "#ffbf79", rect.topLeft() + QPointF(11, 50))->setParentItem(card);
    }

    const auto right = scene()->itemsBoundingRect().right();
    int detour = 0;
    for (const auto& [id, block] : function.blocks) {
        const auto rect = cards_.at(id)->rect();
        for (const auto& edge : block.back().exits) {
            const auto ink = color(edge);
            const int offset = edge.kind == EdgeKind::taken ? 35
                : edge.kind == EdgeKind::fallthrough ? -35 : 0;
            QPointF from(rect.center().x() + offset, rect.bottom());
            const auto pen = QPen(ink, 1.8);
            QPainterPath path(from);
            if (!edge.target) {
                path.lineTo(from + QPointF(0, 28));
                auto* unknown = label(str(edgeName(edge.kind)) + " ?", ink, from + QPointF(5, 11), true);
                unknown->setToolTip(str(edge.unresolved));
            } else {
                const auto toRect = cards_.at(*edge.target)->rect();
                QPointF to(toRect.center().x() + offset / 2, toRect.top());
                const auto mid = from.y() + 34;
                path.lineTo(from.x(), mid);
                if (depth.at(*edge.target) != depth.at(id) + 1) {
                    const auto side = right + 28 + 12 * (detour++ % 12);
                    path.lineTo(side, mid);
                    path.lineTo(side, to.y() - 18);
                    path.lineTo(to.x(), to.y() - 18);
                } else {
                    path.lineTo(to.x(), mid);
                }
                path.lineTo(to);
                scene()->addPolygon(QPolygonF{to, to + QPointF(-5, -9), to + QPointF(5, -9)},
                                    Qt::NoPen, ink);
                if (offset)
                    label(str(edgeName(edge.kind)), ink, from + QPointF(6, 6), true);
            }
            scene()->addPath(path, pen);
        }
    }
    setSceneRect(scene()->itemsBoundingRect().adjusted(-22, -22, 22, 22));
    fit();
}

void GraphView::highlight(Address block)
{
    for (const auto& [id, card] : cards_) {
        card->setPen(id == block ? QPen(QColor("#60d9cc"), 2) : QPen(QColor("#40516a")));
        card->setBrush(id == block ? QColor("#18363e") : QColor("#1c2738"));
    }
    if (cards_.contains(block))
        ensureVisible(cards_.at(block), 8, 8);
}

void GraphView::fit()
{
    manualZoom_ = false;
    resetTransform();
    if (cards_.empty())
        return;
    const auto factor = std::clamp(std::min((viewport()->width() - 4) / sceneRect().width(),
                                            (viewport()->height() - 4) / sceneRect().height()), 0.65, 1.2);
    scale(factor, factor);
    centerOn(cards_.begin()->second);
}

void GraphView::resizeEvent(QResizeEvent* event)
{
    QGraphicsView::resizeEvent(event);
    if (!manualZoom_)
        fit();
}

void GraphView::wheelEvent(QWheelEvent* event)
{
    if (!(event->modifiers() & Qt::ControlModifier))
        return QGraphicsView::wheelEvent(event);
    manualZoom_ = true;
    const auto factor = event->angleDelta().y() > 0 ? 1.15 : 1 / 1.15;
    if (transform().m11() * factor >= 0.15 && transform().m11() * factor <= 3)
        scale(factor, factor);
    event->accept();
}

void GraphView::mousePressEvent(QMouseEvent* event)
{
    auto* item = itemAt(event->position().toPoint());
    while (item && item->parentItem())
        item = item->parentItem();
    if (item && item->data(0).isValid() && onSelect)
        onSelect(item->data(0).toULongLong());
    QGraphicsView::mousePressEvent(event);
}
