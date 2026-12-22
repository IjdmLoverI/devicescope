#include "gui/graph_widget.h"

#include "gui/text.h"
#include "gui/theme.h"

#include <QDateTime>
#include <QKeyEvent>
#include <QPainter>
#include <QWheelEvent>

#include <cmath>
#include <numeric>

namespace ds {

namespace {

/// Large numbers get more, see marginFor().
constexpr double kLeastLeft = 62;
constexpr double kMarkGap = 8;
constexpr double kRight = 14;
constexpr double kTop = 8;
constexpr double kBottom = 26;
constexpr double kLaneGap = 8;
constexpr double kLegendHeight = 18;
constexpr double kSmallestLane = 40;
/// A longer hole in the data is a hole in the line.
constexpr Micros kLargestGap = std::chrono::seconds(2);

double secondsOf(Micros time) {
    return std::chrono::duration<double>(time).count();
}

/// A round step (1, 2 or 5 with zeros) that gives at most `count` marks.
double roundStep(double range, int count) {
    const double rough = range / std::max(count, 1);
    const double power = std::pow(10.0, std::floor(std::log10(rough)));
    for (const double factor : {1.0, 2.0, 5.0}) {
        if (rough <= factor * power) {
            return factor * power;
        }
    }
    return 10 * power;
}

/// The step of the value scale: two marks or more when there is room for them.
double valueStep(double range, double height) {
    double step = roundStep(range, static_cast<int>(height / 28));
    while (range / step < 2.2 && height * step / range > 34) {
        step = roundStep(step * 0.39, 1); // 10, 5, 2, 1, 0.5...
    }
    return step;
}

/// Steps that are round for a clock.
double timeStep(double range, int count) {
    static constexpr std::array kSteps{0.05, 0.1, 0.2, 0.5,  1.0,  2.0,  5.0,  10.0,
                                       15.0, 30., 60., 120., 300., 600., 900., 1800.};
    for (const double step : kSteps) {
        if (range / step <= count) {
            return step;
        }
    }
    return 3600;
}

int decimalsFor(double step) {
    return std::clamp(static_cast<int>(std::ceil(-std::log10(step) - 1e-9)), 0, 9);
}

struct Mark {
    double value;
    QString text;
};

std::vector<Mark> marksOf(double low, double high, double step) {
    std::vector<Mark> result;
    const int decimals = decimalsFor(step);
    const double first = std::ceil(low / step);
    // The scale has some ten marks. The limit is for numbers so large that "+ 1" changes nothing.
    const auto count =
        static_cast<int>(std::clamp(std::floor(high / step) - first + 1, 0.0, 100.0));
    for (int i = 0; i < count; ++i) {
        const double value = (first + i) * step;
        result.push_back({value, QString::number(value, 'f', decimals)});
    }
    return result;
}

} // namespace

double GraphWidget::Lane::y(double value) const {
    return area.bottom() - (value - low) / (high - low) * area.height();
}

GraphWidget::GraphWidget(QWidget* parent) : QWidget(parent), m_left(kLeastLeft) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
}

QSize GraphWidget::minimumSizeHint() const {
    return {260, static_cast<int>(kTop + kBottom + kSmallestLane + kLegendHeight)};
}

void GraphWidget::setStore(std::shared_ptr<const LiveStore> store) {
    m_store = std::move(store);
    m_fields.clear();
    m_following = true;
    m_dragFrom.reset();
    update();
    emit viewChanged();
}

void GraphWidget::setFieldShown(std::size_t field, bool shown) {
    if (shown) {
        m_fields.insert(field);
    } else {
        m_fields.erase(field);
    }
    update();
}

void GraphWidget::setFollowing(bool on) {
    if (on == m_following) {
        return;
    }
    if (!on) {
        m_right = rightEdge();
    }
    m_following = on;
    update();
    emit viewChanged();
}

void GraphWidget::setSpan(Micros span) {
    m_span = std::clamp(span, kShortest, kLongest);
    update();
    emit viewChanged();
}

void GraphWidget::move(double part) {
    if (!m_store) {
        return;
    }
    const Micros now = m_store->now();
    const Micros wanted =
        rightEdge() + Micros(static_cast<Micros::rep>(part * static_cast<double>(m_span.count())));
    if (wanted >= now) {
        setFollowing(true); // back at the newest data
        return;
    }
    setFollowing(false);
    m_right = std::max(wanted, m_span / 10);
    update();
    emit viewChanged();
}

void GraphWidget::zoom(double factor, double around) {
    const Micros before = m_span;
    const Micros span =
        std::clamp(Micros(static_cast<Micros::rep>(static_cast<double>(m_span.count()) * factor)),
                   kShortest, kLongest);
    if (!m_following) {
        // The point under the mouse stays under the mouse.
        const auto shift = static_cast<double>((span - before).count()) * (1 - around);
        m_right = std::max(m_right + Micros(static_cast<Micros::rep>(shift)), Micros(0));
    }
    setSpan(span);
}

Micros GraphWidget::rightEdge() const {
    if (!m_store) {
        return Micros(0);
    }
    return m_following ? m_store->now() : m_right;
}

QRectF GraphWidget::plotArea() const {
    return QRectF(rect()).adjusted(m_left, kTop, -kRight, -kBottom);
}

double GraphWidget::stepOf(const Lane& lane) {
    return lane.onOff ? 1 : valueStep(lane.high - lane.low, lane.area.height());
}

double GraphWidget::marginFor(const std::vector<Lane>& lanes) const {
    const QFontMetricsF metrics(font());
    double widest = 0;
    for (const Lane& lane : lanes) {
        for (const Mark& mark : marksOf(lane.low, lane.high, stepOf(lane))) {
            widest = std::max(widest, metrics.horizontalAdvance(mark.text));
        }
    }
    // In steps of 8 pixels, so that the picture does not tremble with every new digit.
    const double wanted = std::ceil((widest + kMarkGap + 4) / 8) * 8;
    return std::clamp(wanted, kLeastLeft, std::max(kLeastLeft, width() / 3.0));
}

double GraphWidget::x(Micros at, Micros right, const QRectF& plot) const {
    return plot.right() - static_cast<double>((right - at).count()) /
                              static_cast<double>(m_span.count()) * plot.width();
}

std::vector<GraphWidget::Lane> GraphWidget::buildLanes(Micros right, const QRectF& plot,
                                                       int& hidden) const {
    std::vector<Lane> lanes;
    const PacketFormat& format = m_store->format();
    // The pen is two pixels wide, so more points could not be told apart.
    const auto columns = static_cast<std::size_t>(std::max(plot.width() / 2, 1.0));
    for (const std::size_t index : m_fields) {
        const Field& field = format.fields[index];
        // Fields without a unit have nothing in common, so each gets its own lane.
        const QString unit = unitText(field);
        const auto same = std::ranges::find_if(
            lanes, [&unit](const Lane& lane) { return !unit.isEmpty() && lane.unit == unit; });
        Lane& lane = same != lanes.end() ? *same : lanes.emplace_back();
        lane.unit = unit;
        lane.lines.push_back({index, m_store->history(index, right - m_span, right, columns)});
    }
    if (lanes.empty()) {
        return lanes;
    }
    // When the window is low, only as many lanes are drawn as can be read.
    const double least = kSmallestLane + kLegendHeight + kLaneGap;
    const auto fitting =
        static_cast<std::size_t>(std::max(1.0, (plot.height() + kLaneGap) / least));
    if (lanes.size() > fitting) {
        hidden = static_cast<int>(lanes.size() - fitting);
        lanes.resize(fitting);
    }
    const auto count = static_cast<double>(lanes.size());
    const double height = (plot.height() - kLaneGap * (count - 1)) / count;
    for (std::size_t i = 0; i < lanes.size(); ++i) {
        const double top = plot.top() + static_cast<double>(i) * (height + kLaneGap);
        lanes[i].area =
            QRectF(plot.left(), top + kLegendHeight, plot.width(), height - kLegendHeight);
        chooseScale(lanes[i], format);
    }
    return lanes;
}

void GraphWidget::chooseScale(Lane& lane, const PacketFormat& format) {
    double low = std::numeric_limits<double>::infinity();
    double high = -low;
    for (const Line& line : lane.lines) {
        for (const HistoryPoint& point : line.points) {
            low = std::fmin(low, point.low);
            high = std::fmax(high, point.high);
        }
    }
    if (!std::isfinite(low) || !std::isfinite(high)) {
        low = 0;
        high = 1;
    }
    lane.onOff = std::ranges::all_of(
        lane.lines, [&format](const Line& line) { return isYesNo(format.fields[line.field]); });
    if (lane.onOff) {
        lane.low = -0.15;
        lane.high = 1.15;
        return;
    }
    const double range = high - low;
    // A constant value gets a small range around it instead of a division by zero.
    const double margin = range > 0 ? range * 0.08 : std::max(std::abs(high) * 0.05, 0.5);
    lane.low = low - margin;
    lane.high = high + margin;
}

void GraphWidget::paintEvent(QPaintEvent* /*event*/) {
    const Theme& theme = Theme::current();
    QPainter painter(this);
    painter.fillRect(rect(), theme.panel);
    painter.setRenderHint(QPainter::Antialiasing);
    if (!m_store) {
        return;
    }
    QRectF plot = plotArea();
    const Micros right = rightEdge();
    m_hiddenLanes = 0;
    std::vector<Lane> lanes = buildLanes(right, plot, m_hiddenLanes);
    if (const double left = marginFor(lanes); left != m_left) {
        m_left = left;
        plot = plotArea();
        lanes = buildLanes(right, plot, m_hiddenLanes);
    }
    if (lanes.empty()) {
        painter.setPen(theme.muted);
        painter.drawText(rect().adjusted(20, 20, -20, -20), Qt::AlignCenter | Qt::TextWordWrap,
                         tr("Choose at least one field in the table"));
        return;
    }
    drawTimeAxis(painter, right, plot);
    for (const Lane& lane : lanes) {
        drawLane(painter, lane, right, plot);
    }
    drawCursor(painter, lanes, right, plot);
    if (hasFocus() && m_showFocus) {
        painter.setPen(QPen(theme.accent, 1));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));
    }
}

void GraphWidget::drawTimeAxis(QPainter& painter, Micros right, const QRectF& plot) const {
    const Theme& theme = Theme::current();
    const double span = secondsOf(m_span);
    const double step = timeStep(span, std::max(2, static_cast<int>(plot.width() / 95)));
    const QString pattern = step < 1 ? QStringLiteral("HH:mm:ss.zzz") : QStringLiteral("HH:mm:ss");
    // The marks stand on round times of the wall clock.
    const auto edgeMs = static_cast<double>(m_store->wallMsAt(right));
    const double stepMs = step * 1000;
    const auto newest = static_cast<qint64>(std::floor(edgeMs / stepMs));
    const auto oldest = static_cast<qint64>(std::ceil((edgeMs - span * 1000) / stepMs));
    for (qint64 index = newest; index >= oldest; --index) {
        const double mark = static_cast<double>(index) * stepMs;
        const double at = plot.right() - (edgeMs - mark) / (span * 1000) * plot.width();
        painter.setPen(QPen(theme.grid, 1));
        painter.drawLine(QPointF(at, plot.top()), QPointF(at, plot.bottom()));
        const QString text =
            QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(mark)).toString(pattern);
        const double width = painter.fontMetrics().horizontalAdvance(text);
        if (at - width / 2 > plot.left() - 30 && at + width / 2 < plot.right() + kRight) {
            painter.setPen(theme.muted);
            painter.drawText(QPointF(at - width / 2, plot.bottom() + 17), text);
        }
    }
}

void GraphWidget::drawLane(QPainter& painter, const Lane& lane, Micros right,
                           const QRectF& plot) const {
    const Theme& theme = Theme::current();
    const PacketFormat& format = m_store->format();
    const QRectF& area = lane.area;
    for (const Mark& mark : marksOf(lane.low, lane.high, stepOf(lane))) {
        const double at = lane.y(mark.value);
        painter.setPen(QPen(theme.grid, 1));
        painter.drawLine(QPointF(area.left(), at), QPointF(area.right(), at));
        painter.setPen(theme.muted);
        painter.drawText(QRectF(0, at - 9, area.left() - kMarkGap, 18),
                         Qt::AlignRight | Qt::AlignVCenter, mark.text);
    }
    painter.setPen(QPen(theme.border, 1));
    painter.drawLine(area.bottomLeft(), area.bottomRight());

    painter.save();
    painter.setClipRect(area.adjusted(0, -1, 0, 1));
    for (const Line& line : lane.lines) {
        const Field& field = format.fields[line.field];
        for (const std::optional<double>& limit : {field.min, field.max}) {
            if (limit && *limit > lane.low && *limit < lane.high) {
                painter.setPen(QPen(theme.bad, 1, Qt::DashLine));
                painter.drawLine(QPointF(area.left(), lane.y(*limit)),
                                 QPointF(area.right(), lane.y(*limit)));
            }
        }
    }
    for (const Line& line : lane.lines) {
        drawLine(painter, lane, line, right, plot);
    }
    painter.restore();
    drawLegend(painter, lane);
}

void GraphWidget::drawLine(QPainter& painter, const Lane& lane, const Line& line, Micros right,
                           const QRectF& plot) const {
    if (line.points.empty()) {
        return;
    }
    const bool steps = m_store->format().fields[line.field].type == FieldType::Bool;
    // Usual distance of the points: a slow device may send once a minute, and that is no hole.
    const auto usual = (line.points.back().at - line.points.front().at) /
                       static_cast<Micros::rep>(std::max<std::size_t>(line.points.size() - 1, 1));
    const Micros largestGap = std::max(kLargestGap, 4 * usual);
    // Single short lines and not one path: the painter needs a quarter of the time for them, and
    // the graph is drawn many times a second.
    std::vector<QLineF> pieces;
    pieces.reserve(2 * line.points.size());
    Micros previousAt{0};
    std::optional<QPointF> previous;
    // A packet alone between two holes has no line; without a dot nobody would see it.
    std::vector<QPointF> alone;
    bool drawn = true;
    for (const HistoryPoint& point : line.points) {
        const double at = x(point.at, right, plot);
        const QPointF low(at, lane.y(point.low));
        const QPointF high(at, lane.y(point.high));
        const bool joined = previous && point.at - previousAt <= largestGap;
        if (!joined && !drawn) {
            alone.push_back(*previous);
        }
        drawn = joined || point.low != point.high;
        if (joined) {
            if (steps) {
                const QPointF corner(at, previous->y());
                pieces.emplace_back(*previous, corner);
                previous = corner;
            }
            pieces.emplace_back(*previous, low);
        }
        if (point.low != point.high) {
            pieces.emplace_back(low, high);
        }
        previous = high;
        previousAt = point.at;
    }
    const QColor color = Theme::current().line(line.field);
    painter.setPen(QPen(color, 2, Qt::SolidLine, Qt::RoundCap));
    painter.drawLines(pieces.data(), static_cast<int>(pieces.size()));
    if (!drawn) {
        alone.push_back(*previous);
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    for (const QPointF& point : alone) {
        painter.drawEllipse(point, 3, 3);
    }
}

void GraphWidget::drawLegend(QPainter& painter, const Lane& lane) const {
    const Theme& theme = Theme::current();
    const PacketFormat& format = m_store->format();
    const double middle = lane.area.top() - kLegendHeight / 2 - 1;
    double at = lane.area.left();
    for (const Line& line : lane.lines) {
        const Field& field = format.fields[line.field];
        QString text = fieldLabel(field);
        if (!lane.unit.isEmpty() && &line == &lane.lines.back()) {
            text += QStringLiteral(", ") + lane.unit;
        }
        const double width = painter.fontMetrics().horizontalAdvance(text);
        if (at + 16 + width > lane.area.right()) {
            painter.setPen(theme.muted);
            painter.drawText(QPointF(at, middle + 4), QStringLiteral("…"));
            break;
        }
        painter.setPen(QPen(theme.line(line.field), 3, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(at + 1, middle), QPointF(at + 10, middle));
        painter.setPen(theme.text);
        painter.drawText(QPointF(at + 16, middle + 4), text);
        at += 16 + width + 16;
    }
}

void GraphWidget::drawCursor(QPainter& painter, const std::vector<Lane>& lanes, Micros right,
                             const QRectF& plot) const {
    if (!m_cursor || m_dragFrom || !plot.contains(*m_cursor)) {
        return;
    }
    const Theme& theme = Theme::current();
    const PacketFormat& format = m_store->format();
    const double part = (plot.right() - m_cursor->x()) / plot.width();
    const Micros wanted =
        right - Micros(static_cast<Micros::rep>(part * static_cast<double>(m_span.count())));

    struct Row {
        QColor color;
        QString text;
    };
    std::vector<Row> rows;
    std::optional<Micros> nearest;
    for (const Lane& lane : lanes) {
        for (const Line& line : lane.lines) {
            const auto after = std::ranges::lower_bound(line.points, wanted, {}, &HistoryPoint::at);
            if (line.points.empty()) {
                continue;
            }
            auto found = after == line.points.end() ? std::prev(after) : after;
            if (after != line.points.end() && after != line.points.begin() &&
                wanted - std::prev(after)->at < after->at - wanted) {
                found = std::prev(after);
            }
            const Field& field = format.fields[line.field];
            QString text = fieldLabel(field) + QStringLiteral(": ") + fieldValue(field, found->low);
            if (found->low != found->high) {
                text += QStringLiteral(" … ") + fieldValue(field, found->high);
            }
            if (!field.unit.empty() && !isYesNo(field)) {
                text += QLatin1Char(' ') + unitText(field);
            }
            const QColor color = theme.line(line.field);
            rows.push_back({color, text});
            nearest = nearest.value_or(found->at);
            painter.setPen(QPen(theme.panel, 2));
            painter.setBrush(color);
            painter.drawEllipse(QPointF(x(found->at, right, plot), lane.y(found->high)), 4.5, 4.5);
        }
    }
    if (!nearest) {
        return;
    }
    painter.setPen(QPen(theme.muted, 1));
    painter.drawLine(QPointF(m_cursor->x(), plot.top()), QPointF(m_cursor->x(), plot.bottom()));

    const QString title = clockText(m_store->wallMsAt(*nearest));
    const QFontMetricsF metrics(font());
    double width = metrics.horizontalAdvance(title);
    for (const Row& row : rows) {
        width = std::max(width, metrics.horizontalAdvance(row.text) + 16);
    }
    const double lineHeight = metrics.height() + 3;
    const QSizeF size(width + 20, lineHeight * static_cast<double>(rows.size() + 1) + 14);
    QPointF corner(m_cursor->x() + 12, m_cursor->y() + 12);
    if (corner.x() + size.width() > plot.right()) {
        corner.setX(std::max(0.0, m_cursor->x() - 12 - size.width()));
    }
    corner.setY(std::max(0.0, std::min(corner.y(), height() - size.height() - 2)));
    const QRectF box(corner, size);
    painter.setPen(QPen(theme.border, 1));
    painter.setBrush(theme.panel);
    painter.drawRoundedRect(box, 6, 6);
    painter.setPen(theme.muted);
    double y = box.top() + 7 + metrics.ascent();
    painter.drawText(QPointF(box.left() + 10, y), title);
    for (const Row& row : rows) {
        y += lineHeight;
        painter.setPen(QPen(row.color, 3, Qt::SolidLine, Qt::RoundCap));
        const double middle = y - metrics.ascent() / 2 + 1;
        painter.drawLine(QPointF(box.left() + 11, middle), QPointF(box.left() + 19, middle));
        painter.setPen(theme.text);
        painter.drawText(QPointF(box.left() + 26, y), row.text);
    }
}

void GraphWidget::mouseMoveEvent(QMouseEvent* event) {
    m_cursor = event->position();
    if (m_dragFrom) {
        const double width = std::max(plotArea().width(), 1.0);
        move((*m_dragFrom - m_cursor->x()) / width);
        m_dragFrom = m_cursor->x();
    }
    update();
}

void GraphWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_dragFrom = event->position().x();
        setCursor(Qt::ClosedHandCursor);
    }
}

void GraphWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        m_dragFrom.reset();
        setCursor(Qt::CrossCursor);
        update();
    }
}

void GraphWidget::mouseDoubleClickEvent(QMouseEvent* /*event*/) {
    setFollowing(true);
}

void GraphWidget::leaveEvent(QEvent* /*event*/) {
    m_cursor.reset();
    update();
}

void GraphWidget::wheelEvent(QWheelEvent* event) {
    const QRectF plot = plotArea();
    const double around =
        std::clamp((event->position().x() - plot.left()) / std::max(plot.width(), 1.0), 0.0, 1.0);
    zoom(std::pow(0.8, event->angleDelta().y() / 120.0), around);
    event->accept();
}

void GraphWidget::focusInEvent(QFocusEvent* event) {
    m_showFocus =
        event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason;
    QWidget::focusInEvent(event);
}

void GraphWidget::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
    case Qt::Key_Space:
        setFollowing(!m_following);
        break;
    case Qt::Key_Plus:
    case Qt::Key_Equal:
        zoom(0.8, 0.5);
        break;
    case Qt::Key_Minus:
        zoom(1.25, 0.5);
        break;
    case Qt::Key_Left:
        move(-0.1);
        break;
    case Qt::Key_Right:
        move(0.1);
        break;
    case Qt::Key_End:
        setFollowing(true);
        break;
    default:
        QWidget::keyPressEvent(event);
    }
}

} // namespace ds
