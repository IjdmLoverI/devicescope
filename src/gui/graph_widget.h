#pragma once

#include "core/live_store.h"

#include <QWidget>

#include <memory>
#include <set>

namespace ds {

/// The live graph, drawn with QPainter.
///
/// Fields with the same unit share a lane with one scale; fields with different units get lanes of
/// their own. So there are never two scales on one picture, and a small value is not flattened by
/// a large one. All lanes share the time axis.
class GraphWidget final : public QWidget {
    Q_OBJECT

public:
    static constexpr Micros kShortest = std::chrono::milliseconds(200);
    static constexpr Micros kLongest = std::chrono::hours(1);

    explicit GraphWidget(QWidget* parent = nullptr);

    void setStore(std::shared_ptr<const LiveStore> store);
    [[nodiscard]] const std::set<std::size_t>& fields() const { return m_fields; }
    void setFieldShown(std::size_t field, bool shown);

    /// While it follows, the right edge is always "now". Pause keeps the picture still; the data
    /// goes on in the background.
    [[nodiscard]] bool following() const { return m_following; }
    void setFollowing(bool on);
    /// Width of the picture in time.
    [[nodiscard]] Micros span() const { return m_span; }
    void setSpan(Micros span);
    /// Moves the picture by a part of its width; positive is towards now.
    void move(double part);
    /// Zooms around a place from 0 (left edge) to 1 (right edge). Below 1 shows more detail.
    void zoom(double factor, double around);

    /// Graphs of chosen fields that did not fit into the last picture.
    [[nodiscard]] int hiddenGraphs() const { return m_hiddenLanes; }

    [[nodiscard]] QSize sizeHint() const override { return {640, 320}; }
    [[nodiscard]] QSize minimumSizeHint() const override;

signals:
    void viewChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;

private:
    /// Large numbers get more, see marginFor().
    static constexpr double kLeastLeft = 62;

    struct Line {
        std::size_t field = 0;
        std::vector<HistoryPoint> points;
    };
    struct Lane {
        QString unit;
        std::vector<Line> lines;
        QRectF area;
        double low = 0;
        double high = 1;
        /// All fields are "yes" or "no".
        bool onOff = false;

        [[nodiscard]] double y(double value) const;
    };

    [[nodiscard]] Micros rightEdge() const;
    [[nodiscard]] QRectF plotArea() const;
    /// The place that the numbers of the scales need.
    [[nodiscard]] double marginFor(const std::vector<Lane>& lanes) const;
    /// The distance of the marks on the scale.
    [[nodiscard]] static double stepOf(const Lane& lane);
    [[nodiscard]] double x(Micros at, Micros right, const QRectF& plot) const;
    /// `hidden` gets the number of lanes that did not fit.
    [[nodiscard]] std::vector<Lane> buildLanes(Micros right, const QRectF& plot, int& hidden) const;
    static void chooseScale(Lane& lane, const PacketFormat& format);
    void drawTimeAxis(QPainter& painter, Micros right, const QRectF& plot) const;
    void drawLane(QPainter& painter, const Lane& lane, Micros right, const QRectF& plot) const;
    void drawLine(QPainter& painter, const Lane& lane, const Line& line, Micros right,
                  const QRectF& plot) const;
    void drawLegend(QPainter& painter, const Lane& lane) const;
    void drawCursor(QPainter& painter, const std::vector<Lane>& lanes, Micros right,
                    const QRectF& plot) const;

    std::shared_ptr<const LiveStore> m_store;
    std::set<std::size_t> m_fields;
    Micros m_span = std::chrono::seconds(30);
    bool m_following = true;
    /// The right edge while the picture is still.
    Micros m_right{0};
    std::optional<QPointF> m_cursor;
    std::optional<double> m_dragFrom;
    /// The frame of the focus is only for those who work with the keyboard.
    bool m_showFocus = false;
    int m_hiddenLanes = 0;
    /// The left margin of the last picture; the mouse uses the same one.
    double m_left = kLeastLeft;
};

} // namespace ds
