#include "engine/recorder.h"

#include <QDateTime>

namespace ds {

namespace {

/// What a record costs in memory besides its bytes.
constexpr qint64 kItemCost = 128;

QString kindName(EventKind kind) {
    switch (kind) {
    case EventKind::Link:
        return QStringLiteral("link");
    case EventKind::Limit:
        return QStringLiteral("limit");
    case EventKind::LimitEnd:
        return QStringLiteral("limit-end");
    case EventKind::Command:
        return QStringLiteral("command");
    case EventKind::Recording:
        return QStringLiteral("recording");
    }
    return {};
}

} // namespace

Recorder::Recorder(QString file, SessionInfo info, Micros base, qint64 largestQueue)
    : m_file(std::move(file)), m_info(std::move(info)), m_base(base), m_largestQueue(largestQueue),
      m_thread([this] { work(); }) {}

Recorder::~Recorder() {
    waitUntilSaved();
}

void Recorder::waitUntilSaved() {
    finish();
    const std::scoped_lock lock(m_joinMutex);
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

/// Says in the session how much was thrown away. The mark of a restart keeps the parser from
/// gluing the two sides of the hole.
void Recorder::noteMissing(Micros at) {
    if (m_missing == 0) {
        return;
    }
    const Message text(
        QT_TRANSLATE_NOOP("Recorder", "%1 bytes were not recorded: the disk is too slow"),
        {std::to_string(m_missing)});
    m_queue.push_back({.record = Record{.at = at, .kind = RecordKind::Restart},
                       .event = StoredEvent{at, QDateTime::currentMSecsSinceEpoch(),
                                            kindName(EventKind::Recording),
                                            QString::fromStdString(text.english())}});
    m_missing = 0;
}

void Recorder::add(Micros at, RecordKind kind, const QByteArray& bytes) {
    const std::scoped_lock lock(m_mutex);
    if (m_finish || m_status.state == RecorderStatus::State::Failed) {
        return;
    }
    const Micros relative = std::max(at - m_base, Micros(0));
    m_lastAt = relative;
    if (m_queuedBytes + m_writingBytes + bytes.size() + kItemCost > m_largestQueue) {
        m_missing += bytes.size();
        m_status.dropped += bytes.size();
        return;
    }
    noteMissing(relative); // the disk is back
    m_queue.push_back(
        {.record = Record{.at = relative, .kind = kind, .bytes = bytes}, .event = std::nullopt});
    m_queuedBytes += bytes.size() + kItemCost;
}

void Recorder::addEvent(const Event& event) {
    const std::scoped_lock lock(m_mutex);
    if (m_finish || m_status.state == RecorderStatus::State::Failed ||
        m_queuedBytes + m_writingBytes + kItemCost > m_largestQueue) {
        return;
    }
    m_queue.push_back({.record = std::nullopt,
                       .event = StoredEvent{std::max(event.at - m_base, Micros(0)), event.wallMs,
                                            kindName(event.kind),
                                            QString::fromStdString(event.message.english())}});
    m_queuedBytes += kItemCost;
}

void Recorder::finish() {
    const std::scoped_lock lock(m_mutex);
    noteMissing(m_lastAt);
    m_finish = true;
    m_wake.notify_all();
}

RecorderStatus Recorder::status() const {
    const std::scoped_lock lock(m_mutex);
    return m_status;
}

bool Recorder::active() const {
    const std::scoped_lock lock(m_mutex);
    return m_status.state == RecorderStatus::State::Starting ||
           m_status.state == RecorderStatus::State::Recording;
}

void Recorder::stopWith(RecorderStatus::State state, const QString& error) {
    const std::scoped_lock lock(m_mutex);
    m_status.state = state;
    m_status.error = error;
    m_queue.clear();
    m_queuedBytes = 0;
}

void Recorder::work() {
    Database database(m_file);
    if (!database.open()) {
        stopWith(RecorderStatus::State::Failed, database.error());
        return;
    }
    const std::optional<qint64> session = database.addSession(m_info);
    if (!session) {
        stopWith(RecorderStatus::State::Failed, database.error());
        return;
    }
    {
        const std::scoped_lock lock(m_mutex);
        m_status.session = *session;
        m_status.state = RecorderStatus::State::Recording;
    }
    writeAll(database);
}

void Recorder::writeAll(Database& database) {
    std::vector<Item> items;
    bool last = false;
    while (!last) {
        items.clear();
        {
            std::unique_lock lock(m_mutex);
            m_wake.wait_for(lock, kPortion, [this] { return m_finish; });
            items.swap(m_queue);
            m_writingBytes = std::exchange(m_queuedBytes, 0);
            last = m_finish;
        }
        if (!save(database, items)) {
            const QString error = database.error();
            database.rollback();
            stopWith(RecorderStatus::State::Failed, error);
            return;
        }
    }
    const RecorderStatus now = status();
    if (database.updateSession(now.session, now.length, now.bytes, true)) {
        stopWith(RecorderStatus::State::Finished, {});
    } else {
        stopWith(RecorderStatus::State::Failed, database.error());
    }
}

bool Recorder::save(Database& database, const std::vector<Item>& items) {
    if (items.empty()) {
        return true;
    }
    RecorderStatus now = status();
    if (!database.begin()) {
        return false;
    }
    for (const Item& item : items) {
        if (item.event) {
            if (!database.addEvent(now.session, *item.event)) {
                return false;
            }
            now.length = std::max(now.length, item.event->at);
        }
        if (item.record) {
            const Record& record = *item.record;
            if (!database.addRecord(now.session, record.at, record.kind, record.bytes)) {
                return false;
            }
            now.length = std::max(now.length, record.at);
            now.bytes += record.kind == RecordKind::Received ? record.bytes.size() : 0;
        }
    }
    if (!database.updateSession(now.session, now.length, now.bytes, false) || !database.commit()) {
        return false;
    }
    const std::scoped_lock lock(m_mutex);
    m_status.length = now.length;
    m_status.bytes = now.bytes;
    return true;
}

} // namespace ds
