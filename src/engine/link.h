#pragma once

#include "core/backoff.h"
#include "core/live_store.h"
#include "engine/source_settings.h"

#include <QTimer>

namespace ds {

struct LinkPolicy {
    std::chrono::milliseconds connectTimeout{5000};
    /// A connection without a single byte for this long is taken for dead. Zero: no limit.
    std::chrono::milliseconds silenceLimit{5000};
    /// Close and connect again after the limit of silence, or only show it.
    bool reopenWhenSilent = true;
    std::chrono::milliseconds firstPause{500};
    std::chrono::milliseconds longestPause{15'000};
};

/// Keeps one connection alive: connects, notices silence and errors, waits with growing pauses and
/// connects again until it is stopped. There is never more than one attempt at a time.
class Link : public QObject {
    Q_OBJECT

public:
    Link(SourceFactory factory, LinkPolicy policy);
    ~Link() override;

    void start();
    void stop();
    void send(quint64 id, const QByteArray& bytes);
    /// Drops the connection, with everything that has not left yet, and connects again.
    void reconnect(const Message& reason);
    /// While something is on its way to the device or an answer is expected, silence is normal.
    /// The limit starts anew when it is over.
    void setPatient(bool on);

signals:
    void stateChanged(ds::LinkState state, const ds::Message& detail, int attempt,
                      std::chrono::milliseconds untilRetry);
    void received(const QByteArray& bytes);
    void sent(quint64 id);
    /// The bytes did not leave, or it is not known that they did.
    void notSent(quint64 id);
    /// The connection is over: the data after this does not continue the data before.
    void interrupted();
    void recordedTime(ds::Micros at);
    void recordedSent(const QByteArray& bytes);

private:
    using Clock = std::chrono::steady_clock;

    void connectNow();
    void drop();
    void retryLater(Message reason);
    void onOpened();
    void onReceived(const QByteArray& bytes);
    void checkSilence();
    void setState(LinkState state, const Message& detail = {},
                  std::chrono::milliseconds untilRetry = std::chrono::milliseconds(0));

    SourceFactory m_factory;
    LinkPolicy m_policy;
    Backoff m_backoff;
    std::unique_ptr<Source> m_source;
    // Children of this object, so that they move to another thread together with it.
    QTimer m_connectTimer{this};
    QTimer m_retryTimer{this};
    QTimer m_silenceTimer{this};
    Clock::time_point m_lastData;
    bool m_patient = false;
    LinkState m_state = LinkState::Stopped;
};

} // namespace ds
