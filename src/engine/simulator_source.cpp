#include "engine/simulator_source.h"

namespace ds {

namespace {
constexpr auto kStep = std::chrono::milliseconds(20);
/// After the computer slept, do not send everything that was "missed".
constexpr std::chrono::microseconds kLongestStep = std::chrono::milliseconds(500);
} // namespace

SimulatorSource::SimulatorSource(const PacketFormat& format, SimulatorSettings settings)
    : m_settings(settings), m_device(format, settings.device) {
    m_timer.setTimerType(Qt::PreciseTimer);
    m_timer.setInterval(kStep);
    connect(&m_timer, &QTimer::timeout, this, &SimulatorSource::step);
}

void SimulatorSource::open() {
    m_openedAt = m_last = Clock::now();
    m_timer.start();
    emit opened();
}

void SimulatorSource::close() {
    m_timer.stop();
}

bool SimulatorSource::writeBytes(const QByteArray& bytes) {
    m_device.write(viewOf(bytes));
    // Later, like a real port: send() must return before the answer comes.
    QMetaObject::invokeMethod(
        this, [this, count = bytes.size()] { bytesWritten(count); }, Qt::QueuedConnection);
    return true;
}

void SimulatorSource::step() {
    const auto now = Clock::now();
    const auto open = now - m_openedAt;
    if (m_settings.disconnectAfter.count() > 0 && open >= m_settings.disconnectAfter) {
        m_timer.stop();
        fail(Message(QT_TRANSLATE_NOOP("Link", "The simulator dropped the connection")));
        return;
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - m_last);
    m_last = now;
    const std::vector<Bytes> pieces = m_device.advance(std::min(elapsed, kLongestStep));
    if (m_settings.silentAfter.count() > 0 && open >= m_settings.silentAfter) {
        return;
    }
    for (const Bytes& piece : pieces) {
        emit received(QByteArray(reinterpret_cast<const char*>(piece.data()),
                                 static_cast<qsizetype>(piece.size())));
    }
}

} // namespace ds
