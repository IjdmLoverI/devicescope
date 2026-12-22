#include "engine/link.h"

namespace ds {

using std::chrono::milliseconds;

Link::Link(SourceFactory factory, LinkPolicy policy)
    : m_factory(std::move(factory)), m_policy(policy),
      m_backoff(policy.firstPause, policy.longestPause) {
    m_connectTimer.setSingleShot(true);
    m_connectTimer.setInterval(m_policy.connectTimeout);
    m_retryTimer.setSingleShot(true);
    m_silenceTimer.setInterval(
        std::clamp(m_policy.silenceLimit / 4, milliseconds(10), milliseconds(250)));
    connect(&m_connectTimer, &QTimer::timeout, this, [this] {
        retryLater(Message(QT_TRANSLATE_NOOP("Link", "No answer to the connection request")));
    });
    connect(&m_retryTimer, &QTimer::timeout, this, &Link::connectNow);
    connect(&m_silenceTimer, &QTimer::timeout, this, &Link::checkSilence);
}

Link::~Link() {
    drop();
}

void Link::start() {
    if (m_state == LinkState::Stopped || m_state == LinkState::Ended) {
        m_backoff.reset();
        connectNow();
    }
}

void Link::stop() {
    if (m_state != LinkState::Stopped) {
        drop();
        setState(LinkState::Stopped);
    }
}

void Link::connectNow() {
    drop();
    m_source = m_factory ? m_factory() : nullptr;
    if (!m_source) {
        setState(LinkState::Stopped,
                 Message(QT_TRANSLATE_NOOP("Link", "This program was built without this source")));
        return;
    }
    Source* const source = m_source.get();
    connect(source, &Source::opened, this, &Link::onOpened);
    connect(source, &Source::failed, this, &Link::retryLater);
    connect(source, &Source::received, this, &Link::onReceived);
    connect(source, &Source::sent, this, &Link::sent);
    connect(source, &Source::notSent, this, &Link::notSent);
    connect(source, &Source::recordedTime, this, &Link::recordedTime);
    connect(source, &Source::recordedSent, this, &Link::recordedSent);
    connect(source, &Source::recordedRestart, this, &Link::interrupted);
    connect(source, &Source::ended, this, [this](Message reason) { // a copy, see retryLater()
        drop();
        setState(LinkState::Ended, reason);
    });
    setState(LinkState::Connecting);
    m_connectTimer.start();
    source->open();
}

/// Ends the current connection or attempt. The source may be the one that is calling us now, so
/// it is deleted later, from the event loop.
void Link::drop() {
    m_connectTimer.stop();
    m_retryTimer.stop();
    m_silenceTimer.stop();
    if (!m_source) {
        return;
    }
    Source* const source = m_source.release();
    source->disconnect(this);
    source->close();
    source->deleteLater();
    for (const quint64 id : source->unsent()) {
        emit notSent(id);
    }
    emit interrupted();
}

// By value: the original may belong to the source that goes away in drop().
// NOLINTNEXTLINE(performance-unnecessary-value-param)
void Link::retryLater(Message reason) {
    drop();
    const milliseconds pause = m_backoff.next();
    m_retryTimer.start(pause);
    setState(LinkState::Waiting, reason, pause);
}

void Link::onOpened() {
    m_connectTimer.stop();
    m_lastData = Clock::now();
    if (m_policy.silenceLimit.count() > 0) {
        m_silenceTimer.start();
    }
    setState(LinkState::Connected);
}

void Link::onReceived(const QByteArray& bytes) {
    m_lastData = Clock::now();
    m_backoff.reset();
    if (m_state == LinkState::Silent) {
        setState(LinkState::Connected);
    }
    emit received(bytes);
}

void Link::reconnect(const Message& reason) {
    if (m_source) {
        retryLater(reason);
    }
}

void Link::setPatient(bool on) {
    if (m_patient && !on) {
        m_lastData = Clock::now();
    }
    m_patient = on;
}

void Link::checkSilence() {
    if (m_patient) {
        return;
    }
    if (m_state != LinkState::Connected || Clock::now() - m_lastData < m_policy.silenceLimit) {
        return;
    }
    const double seconds = static_cast<double>(m_policy.silenceLimit.count()) / 1000;
    const Message reason(QT_TRANSLATE_NOOP("Link", "No data for %1 s"),
                         {QString::number(seconds).toStdString()});
    if (m_policy.reopenWhenSilent) {
        retryLater(reason);
    } else {
        setState(LinkState::Silent, reason);
    }
}

void Link::send(quint64 id, const QByteArray& bytes) {
    if (m_source && (m_state == LinkState::Connected || m_state == LinkState::Silent)) {
        m_source->send(id, bytes);
    } else {
        emit notSent(id);
    }
}

void Link::setState(LinkState state, const Message& detail, milliseconds untilRetry) {
    m_state = state;
    emit stateChanged(state, detail, m_backoff.attempts(), untilRetry);
}

} // namespace ds
