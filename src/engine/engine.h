#pragma once

#include "core/command_queue.h"
#include "engine/link.h"
#include "engine/recorder.h"

#include <QThread>

#include <atomic>

namespace ds {

/// The receiving side of one session. It lives in its own thread; other threads talk to it only
/// through its event loop and read the results from the LiveStore.
class Worker : public QObject, private CommandQueue::Owner {
    Q_OBJECT

public:
    Worker(SourceFactory factory, LinkPolicy policy, std::shared_ptr<LiveStore> store);

    /// May be called from any thread: from now on this worker changes nothing in the store.
    void cancel() { m_cancelled = true; }

    // Only in the thread of the worker.
    void start();
    void stop();
    void send(const Command& command, quint64 id);
    void setRecorder(std::shared_ptr<Recorder> recorder);

private:
    void transmit(std::uint64_t id, const Bytes& bytes) override;
    void changed(const CommandRecord& record) override;
    void lateReply(const std::string& commandName, const std::string& reply,
                   std::size_t size) override;
    void stuck() override;

    void onState(LinkState state, const Message& detail, int attempt,
                 std::chrono::milliseconds untilRetry);
    void onReceived(const QByteArray& bytes);
    void onInterrupted();
    void onSent(quint64 id);
    void onNotSent(quint64 id);
    void onIdle();
    [[nodiscard]] Micros now() const;
    void publish();
    void addEvent(EventKind kind, Message message, Micros at);

    std::shared_ptr<LiveStore> m_store;
    Link m_link;
    Decoder m_decoder;
    CommandQueue m_commands{*this};
    DecodedBatch m_batch;
    QTimer m_idleTimer{this};
    std::shared_ptr<Recorder> m_recorder;
    /// Given to the connection, not yet reported as sent.
    std::deque<std::pair<quint64, QByteArray>> m_outgoing;
    std::optional<Micros> m_recordedTime;
    /// The last reason that was written as an event; the same reason is not repeated.
    std::string m_lastReason;
    bool m_dataSinceRestart = false;
    std::atomic<bool> m_cancelled = false;
};

/// What the window works with: starts and stops sessions and recordings. No call here waits for
/// a device or a disk, except the destructor, which saves the recording.
class Engine : public QObject {
    Q_OBJECT

public:
    explicit Engine(QObject* parent = nullptr);
    ~Engine() override;

    void start(const SourceSettings& settings, const PacketFormat& format, LinkPolicy policy);
    /// For tests: any source.
    void start(SourceFactory factory, const PacketFormat& format, LinkPolicy policy,
               const QString& sourceName, qint64 wallStartMs);
    /// Returns at once also when the driver hangs. Its thread is left to finish on its own.
    void stop();
    [[nodiscard]] bool running() const { return m_worker != nullptr; }
    /// Data of the current or of the last session; null before the first one.
    [[nodiscard]] std::shared_ptr<const LiveStore> store() const { return m_store; }

    /// The result appears in LiveStore::commands().
    void send(const Command& command);

    void startRecording(const QString& file);
    void stopRecording();
    /// State of the current or of the last recording.
    [[nodiscard]] std::optional<RecorderStatus> recording() const;

    /// Threads that did not end because a driver never returned. When there are any, the program
    /// must leave with std::_Exit(): normal cleaning would wait for them forever.
    [[nodiscard]] static int stuckThreads();
    /// Waits for them once more. True when all have ended after all.
    static bool joinStuckThreads(std::chrono::milliseconds patience);

private:
    template <typename Function> void inWorker(Function function);

    std::shared_ptr<LiveStore> m_store;
    std::shared_ptr<Recorder> m_recorder;
    QString m_sourceName;
    /// Belongs to its thread and is deleted there.
    Worker* m_worker = nullptr;
    std::vector<std::unique_ptr<QThread>> m_threads;
    quint64 m_lastId = 0;
};

} // namespace ds
