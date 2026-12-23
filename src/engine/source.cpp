#include "engine/source.h"

#include <algorithm>

namespace ds {

void Source::send(quint64 id, const QByteArray& bytes) {
    m_pending.push_back({id, bytes.size()});
    if (!writeBytes(bytes)) {
        m_pending.pop_back();
        emit notSent(id);
    }
}

std::vector<quint64> Source::unsent() const {
    std::vector<quint64> ids;
    ids.reserve(m_pending.size());
    for (const Pending& item : m_pending) {
        ids.push_back(item.id);
    }
    return ids;
}

void Source::bytesWritten(qint64 count) {
    std::vector<quint64> done;
    while (!m_pending.empty()) {
        Pending& first = m_pending.front();
        const qint64 taken = std::min(first.left, count);
        first.left -= taken;
        count -= taken;
        if (first.left > 0) {
            break;
        }
        done.push_back(first.id);
        m_pending.pop_front();
    }
    for (const quint64 id : done) {
        emit sent(id);
    }
}

void Source::fail(const Message& reason) {
    if (!m_failed) {
        m_failed = true;
        emit failed(reason);
    }
}

Message systemMessage(const QString& text) {
    return Message("%1", {text.toStdString()});
}

} // namespace ds
