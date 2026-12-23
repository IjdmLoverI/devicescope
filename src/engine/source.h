#pragma once

#include "core/decoder.h"
#include "core/message.h"

#include <QByteArray>
#include <QObject>

#include <deque>
#include <vector>

namespace ds {

[[nodiscard]] inline ByteView viewOf(const QByteArray& bytes) {
    return {reinterpret_cast<const std::uint8_t*>(bytes.constData()),
            static_cast<std::size_t>(bytes.size())};
}

/// One connection to a device. An object is used for a single attempt: after failed() or
/// close() it is thrown away and the next attempt gets a new one.
class Source : public QObject {
    Q_OBJECT

public:
    /// Starts connecting; the answer is opened() or failed(). Some drivers block inside, so this
    /// must never run in the window thread.
    virtual void open() = 0;
    /// Drops the connection at once. No signals come after it.
    virtual void close() = 0;

    /// The answer is sent() when the system has taken all bytes, or notSent(). Without an answer
    /// until the connection ends the bytes are in unsent().
    void send(quint64 id, const QByteArray& bytes);
    /// Ids that were accepted by send() but not reported by sent().
    [[nodiscard]] std::vector<quint64> unsent() const;

signals:
    void opened();
    void failed(const ds::Message& reason);
    void received(const QByteArray& bytes);
    void sent(quint64 id);
    void notSent(quint64 id);

    // Only a recorded session gives these.
    void recordedTime(ds::Micros at);
    void recordedSent(const QByteArray& bytes);
    void recordedRestart();
    /// The end of the recording, or the reason why it cannot be played further.
    void ended(const ds::Message& reason);

protected:
    using QObject::QObject;

    /// Returns false when the bytes were not taken at all.
    [[nodiscard]] virtual bool writeBytes(const QByteArray& bytes) = 0;
    /// Call when the system has taken `count` more bytes.
    void bytesWritten(qint64 count);
    /// Reports the end of the connection only once.
    void fail(const Message& reason);

private:
    struct Pending {
        quint64 id;
        qint64 left;
    };
    std::deque<Pending> m_pending;
    bool m_failed = false;
};

/// A text from the operating system or from Qt, shown as it is.
[[nodiscard]] Message systemMessage(const QString& text);

} // namespace ds
