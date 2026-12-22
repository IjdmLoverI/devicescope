#include "engine/replay_source.h"

namespace ds {

namespace {
constexpr auto kStep = std::chrono::milliseconds(20);
constexpr int kPage = 500;
/// The most data for one step, so that a stop is noticed also at the full speed.
constexpr qsizetype kStepBytes = qsizetype{256} * 1024;
} // namespace

ReplaySource::ReplaySource(ReplaySettings settings)
    : m_settings(std::move(settings)), m_database(m_settings.database) {
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, &ReplaySource::step);
}

void ReplaySource::open() {
    if (!m_database.open()) {
        finish(systemMessage(m_database.error())); // a second attempt would not help
        return;
    }
    if (!m_database.session(m_settings.session)) {
        finish(Message(QT_TRANSLATE_NOOP("Link", "The recorded session was not found")));
        return;
    }
    m_playing = true;
    m_last = Clock::now();
    m_timer.start(m_settings.speed > 0 ? kStep : std::chrono::milliseconds(0));
    emit recordedTime(Micros(0));
    emit opened();
}

void ReplaySource::finish(const Message& reason) {
    m_timer.stop();
    emit ended(reason);
}

void ReplaySource::close() {
    m_playing = false;
    m_timer.stop();
}

bool ReplaySource::writeBytes(const QByteArray& /*bytes*/) {
    return false; // there is nobody to send to
}

bool ReplaySource::loadMore() {
    if (m_ahead.empty() && !m_allLoaded) {
        std::vector<Record> page;
        m_damaged = !m_database.records(m_settings.session, m_lastId, kPage, page);
        m_allLoaded = m_damaged || page.size() < static_cast<std::size_t>(kPage);
        for (Record& record : page) {
            m_lastId = record.id;
            m_ahead.push_back(std::move(record));
        }
    }
    return !m_ahead.empty();
}

void ReplaySource::step() {
    const auto now = Clock::now();
    const std::chrono::duration<double, std::micro> passed = now - m_last;
    m_last = now;
    const bool timed = m_settings.speed > 0;
    if (timed) {
        m_position += Micros(static_cast<Micros::rep>(passed.count() * m_settings.speed));
    }
    qsizetype given = 0;
    while (given < kStepBytes && loadMore() && (!timed || m_ahead.front().at <= m_position)) {
        const Record record = std::move(m_ahead.front());
        m_ahead.pop_front();
        given += record.bytes.size() + 1;
        if (!timed) {
            m_position = record.at;
        }
        emit recordedTime(record.at);
        play(record);
        if (!m_playing) {
            return; // a receiver of the signal has closed us
        }
    }
    if (!loadMore()) {
        finish(m_damaged
                   ? Message(QT_TRANSLATE_NOOP("Link", "The recording is damaged, the rest was not "
                                                       "played: %1"),
                             {m_database.error().toStdString()})
                   : Message());
    } else if (given < kStepBytes) {
        emit recordedTime(m_position);
    }
}

void ReplaySource::play(const Record& record) {
    switch (record.kind) {
    case RecordKind::Received:
        emit received(record.bytes);
        break;
    case RecordKind::Sent:
        emit recordedSent(record.bytes);
        break;
    case RecordKind::Restart:
        emit recordedRestart();
        break;
    }
}

} // namespace ds
