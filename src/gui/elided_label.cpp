#include "gui/elided_label.h"

#include "gui/text.h"

namespace ds {

ElidedLabel::ElidedLabel(QWidget* parent) : QLabel(parent) {
    setTextFormat(Qt::PlainText);
}

void ElidedLabel::setFullText(const QString& text) {
    if (text != m_text) {
        m_text = text;
        setToolTip(toolTipText(text));
        setAccessibleName(text);
        updateGeometry();
        elide();
    }
}

QSize ElidedLabel::minimumSizeHint() const {
    return {std::min(60, sizeHint().width()), QLabel::minimumSizeHint().height()};
}

QSize ElidedLabel::sizeHint() const {
    return {fontMetrics().horizontalAdvance(m_text) + 2, QLabel::sizeHint().height()};
}

void ElidedLabel::resizeEvent(QResizeEvent* event) {
    QLabel::resizeEvent(event);
    elide();
}

void ElidedLabel::elide() {
    setText(fontMetrics().elidedText(m_text, Qt::ElideRight, width()));
}

} // namespace ds
