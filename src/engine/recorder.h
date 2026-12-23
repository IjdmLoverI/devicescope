#pragma once

#include "core/live_store.h"
#include "engine/database.h"

#include <condition_variable>
#include <thread>

namespace ds {

struct RecorderStatus {
    enum class State { Starting, Recording, Finished, Failed };
    State state = State::Starting;
    qint64 session = 0;
    Micros length{0};
    qint64 bytes = 0;
    /// Bytes thrown away because the disk could not keep up.
    qint64 dropped = 0;
    /// Why the recording stopped, when it failed.
    QString error;
};

/// Writes a session to the disk in its own thread, so a slow disk never holds the receiver.
///
/// Data is saved in portions, several times a second. What waits for the disk has a size limit;
/// above it new data is not recorded, and the session gets an event that says how much is missing.
class Recorder {
public:
    static constexpr std::chrono::milliseconds kPortion{250};
    static constexpr qint64 kLargestQueue = 32LL * 1024 * 1024;

    /// `base` is the time of the live session that becomes zero in the recording.
    Recorder(QString file, SessionInfo info, Micros base, qint64 largestQueue = kLargestQueue);
    /// Saves what is waiting. May take as long as the disk needs.
    ~Recorder();
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;
    Recorder(Recorder&&) = delete;
    Recorder& operator=(Recorder&&) = delete;

    // These return at once and may be called from any thread.
    void add(Micros at, RecordKind kind, const QByteArray& bytes);
    void addEvent(const Event& event);
    void finish();
    /// Saves what is waiting and returns when it is on the disk or the recording has failed.
    void waitUntilSaved();
    [[nodiscard]] RecorderStatus status() const;
    /// False when nothing more will be written.
    [[nodiscard]] bool active() const;

private:
    struct Item {
        std::optional<Record> record;
        std::optional<StoredEvent> event;
    };

    void noteMissing(Micros at);
    void work();
    void writeAll(Database& database);
    [[nodiscard]] bool save(Database& database, const std::vector<Item>& items);
    void stopWith(RecorderStatus::State state, const QString& error);

    const QString m_file;
    const SessionInfo m_info;
    const Micros m_base;
    const qint64 m_largestQueue;

    mutable std::mutex m_mutex;
    std::condition_variable m_wake;
    std::vector<Item> m_queue;
    /// What waits in the queue and what is being written now; both take memory.
    qint64 m_queuedBytes = 0;
    qint64 m_writingBytes = 0;
    /// Bytes thrown away since the last good one.
    qint64 m_missing = 0;
    Micros m_lastAt{0};
    bool m_finish = false;
    RecorderStatus m_status;

    std::mutex m_joinMutex;
    std::thread m_thread; // the last member: it uses all the others
};

} // namespace ds
