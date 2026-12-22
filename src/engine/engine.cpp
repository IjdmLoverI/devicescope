#include "engine/engine.h"

#include <QDateTime>
#include <QDeadlineTimer>

namespace ds {

namespace {

constexpr std::chrono::milliseconds kIdleStep{50};
/// How long the program waits at the exit for drivers that hang.
constexpr std::chrono::milliseconds kExitPatience{2000};

/// Deleting a running thread is not allowed, so a stuck one stays here until the process ends. The
/// list itself is never destroyed for the same reason.
std::vector<std::unique_ptr<QThread>>& leftThreads() {
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
    static auto& list = *new std::vector<std::unique_ptr<QThread>>;
    return list;
}

QByteArray copyOf(ByteView bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size())};
}

} // namespace

Worker::Worker(SourceFactory factory, LinkPolicy policy, std::shared_ptr<LiveStore> store)
    : m_store(std::move(store)), m_link(std::move(factory), policy), m_decoder(m_store->format()) {
    m_link.setParent(this);
    connect(&m_link, &Link::stateChanged, this, &Worker::onState);
    connect(&m_link, &Link::received, this, &Worker::onReceived);
    connect(&m_link, &Link::interrupted, this, &Worker::onInterrupted);
    connect(&m_link, &Link::sent, this, &Worker::onSent);
    connect(&m_link, &Link::notSent, this, &Worker::onNotSent);
    connect(&m_link, &Link::recordedTime, this, [this](Micros at) {
        m_recordedTime = at;
        m_store->setRecordedTime(at);
    });
    connect(&m_link, &Link::recordedSent, this, [this](const QByteArray& bytes) {
        m_decoder.sent(now(), viewOf(bytes), m_batch);
        publish();
    });
    m_idleTimer.setInterval(kIdleStep);
    connect(&m_idleTimer, &QTimer::timeout, this, &Worker::onIdle);
}

Micros Worker::now() const {
    return m_recordedTime ? *m_recordedTime : m_store->now();
}

void Worker::start() {
    if (!m_cancelled) {
        m_idleTimer.start();
        m_link.start();
    }
}

void Worker::stop() {
    m_idleTimer.stop();
    m_link.stop();
    m_recorder.reset();
}

void Worker::send(const Command& command, quint64 id) {
    const Micros at = now();
    m_commands.add(command, id, m_store->wallMsAt(at), at);
    m_link.setPatient(m_commands.expectsReply());
}

void Worker::transmit(std::uint64_t id, const Bytes& bytes) {
    const QByteArray copy = copyOf(bytes);
    m_outgoing.emplace_back(id, copy);
    m_link.send(id, copy);
}

void Worker::changed(const CommandRecord& record) {
    if (!m_cancelled) {
        m_store->setCommand(record);
    }
}

void Worker::lateReply(const std::string& commandName, const std::string& reply, std::size_t size) {
    const Message text =
        size <= CommandQueue::kLateShown
            ? Message(QT_TRANSLATE_NOOP("Command", "A late answer to \"%1\" was not used: %2"),
                      {commandName, reply})
            : Message(QT_TRANSLATE_NOOP("Command", "A late answer to \"%1\" was not used. It has "
                                                   "%3 bytes and begins with: %2"),
                      {commandName, reply, std::to_string(size)});
    addEvent(EventKind::Command, text, now());
}

void Worker::stuck() {
    m_link.reconnect(Message(QT_TRANSLATE_NOOP("Link", "The system does not take the bytes")));
}

void Worker::setRecorder(std::shared_ptr<Recorder> recorder) {
    m_recorder = std::move(recorder);
}

void Worker::onState(LinkState state, const Message& detail, int attempt,
                     std::chrono::milliseconds untilRetry) {
    if (m_cancelled && state != LinkState::Stopped) {
        return; // the user has already stopped this session
    }
    m_store->setState(state, detail, attempt, untilRetry);
    if (state == LinkState::Connected) {
        m_lastReason.clear();
        addEvent(EventKind::Link, Message(QT_TRANSLATE_NOOP("Link", "Connected")), now());
    } else if (!detail.empty() && detail.english() != m_lastReason) {
        m_lastReason = detail.english();
        addEvent(EventKind::Link, detail, now());
    }
}

void Worker::onReceived(const QByteArray& bytes) {
    if (m_cancelled) {
        return;
    }
    const Micros at = now();
    m_dataSinceRestart = true;
    if (m_recorder) {
        m_recorder->add(at, RecordKind::Received, bytes);
    }
    m_decoder.feed(at, viewOf(bytes), m_batch);
    publish();
}

void Worker::onInterrupted() {
    m_commands.disconnected(now());
    if (!m_dataSinceRestart) {
        return;
    }
    m_dataSinceRestart = false;
    const Micros at = now();
    if (m_recorder) {
        m_recorder->add(at, RecordKind::Restart, {});
    }
    m_decoder.restart(at, m_batch);
    publish();
}

void Worker::onSent(quint64 id) {
    const auto found = std::ranges::find(m_outgoing, id, &std::pair<quint64, QByteArray>::first);
    if (found == m_outgoing.end()) {
        return;
    }
    const Micros at = now();
    if (m_recorder) {
        m_recorder->add(at, RecordKind::Sent, found->second);
    }
    m_decoder.sent(at, viewOf(found->second), m_batch);
    m_outgoing.erase(found);
    publish();
    m_commands.sent(id, at);
}

void Worker::onNotSent(quint64 id) {
    std::erase_if(m_outgoing, [id](const auto& item) { return item.first == id; });
    m_commands.notSent(id, now());
}

void Worker::onIdle() {
    if (!m_recordedTime) { // a recording has its own time, see Decoder::feed()
        m_decoder.idle(now(), m_batch);
        publish();
        m_commands.tick(now());
        m_link.setPatient(m_commands.expectsReply());
    }
    if (m_recorder && !m_recorder->active()) {
        const RecorderStatus status = m_recorder->status();
        m_recorder.reset();
        if (status.state == RecorderStatus::State::Failed) {
            addEvent(EventKind::Recording,
                     Message(QT_TRANSLATE_NOOP("Recorder", "The recording stopped: %1"),
                             {status.error.toStdString()}),
                     now());
        }
    }
}

void Worker::publish() {
    if (m_batch.log.empty() && m_batch.times.empty()) {
        return;
    }
    m_store->apply(m_batch, m_decoder.counters());
    for (const LimitChange& change : m_batch.limits) {
        const Field& field = m_store->format().fields[change.field];
        const std::string value = QString::number(change.value, 'f', field.decimals).toStdString() +
                                  (field.unit.empty() ? "" : " " + field.unit);
        switch (change.state) {
        case LimitState::Above:
            addEvent(EventKind::Limit,
                     Message(QT_TRANSLATE_NOOP("Limit", "%1 is above the limit: %2"),
                             {field.label, value}),
                     change.at);
            break;
        case LimitState::Below:
            addEvent(EventKind::Limit,
                     Message(QT_TRANSLATE_NOOP("Limit", "%1 is below the limit: %2"),
                             {field.label, value}),
                     change.at);
            break;
        case LimitState::Normal:
            addEvent(EventKind::LimitEnd,
                     Message(QT_TRANSLATE_NOOP("Limit", "%1 is back in the range: %2"),
                             {field.label, value}),
                     change.at);
            break;
        }
    }
    if (!m_commands.busy()) {
        m_batch.clear();
        return;
    }
    // An answer may start the next command, and that one writes to the batch again.
    const std::vector<LogEntry> entries = std::exchange(m_batch.log, {});
    m_batch.clear();
    for (const LogEntry& entry : entries) {
        m_commands.received(entry);
    }
}

void Worker::addEvent(EventKind kind, Message message, Micros at) {
    const Event event{at, m_store->wallMsAt(at), kind, std::move(message)};
    if (m_recorder) {
        m_recorder->addEvent(event);
    }
    if (!m_cancelled) {
        m_store->addEvent(event);
    }
}

Engine::Engine(QObject* parent) : QObject(parent) {}

Engine::~Engine() {
    stop();
    if (m_recorder) {
        // Not only reset(): a thread that hangs in a driver may hold the recorder too, and then
        // nobody would wait for the last portion.
        m_recorder->waitUntilSaved();
        m_recorder.reset();
    }
    const QDeadlineTimer deadline(kExitPatience);
    for (std::unique_ptr<QThread>& thread : m_threads) {
        if (!thread->wait(deadline)) {
            leftThreads().push_back(std::move(thread));
        }
    }
}

int Engine::stuckThreads() {
    return static_cast<int>(leftThreads().size());
}

bool Engine::joinStuckThreads(std::chrono::milliseconds patience) {
    const QDeadlineTimer deadline(patience);
    std::erase_if(leftThreads(), [&](const auto& thread) { return thread->wait(deadline); });
    return leftThreads().empty();
}

template <typename Function> void Engine::inWorker(Function function) {
    if (m_worker) {
        QMetaObject::invokeMethod(
            m_worker, [worker = m_worker, function = std::move(function)] { function(*worker); },
            Qt::QueuedConnection);
    }
}

void Engine::start(const SourceSettings& settings, const PacketFormat& format, LinkPolicy policy) {
    qint64 wallStart = QDateTime::currentMSecsSinceEpoch();
    if (const auto* replay = std::get_if<ReplaySettings>(&settings)) {
        policy.silenceLimit = std::chrono::milliseconds(0); // a recording may have long pauses
        wallStart = replay->startedMs;
    }
    start(sourceFactory(settings, format), format, policy, describe(settings), wallStart);
}

void Engine::start(SourceFactory factory, const PacketFormat& format, LinkPolicy policy,
                   const QString& sourceName, qint64 wallStartMs) {
    stop();
    std::erase_if(m_threads, [](const auto& thread) { return thread->isFinished(); });
    m_store = std::make_shared<LiveStore>(format, wallStartMs);
    m_sourceName = sourceName;
    auto thread = std::make_unique<QThread>();
    auto worker = std::make_unique<Worker>(std::move(factory), policy, m_store);
    worker->moveToThread(thread.get());
    m_worker = worker.release();
    // Both run in the thread that ends, in this order.
    connect(thread.get(), &QThread::finished, m_worker, &Worker::stop);
    connect(thread.get(), &QThread::finished, m_worker, &QObject::deleteLater);
    thread->start();
    m_threads.push_back(std::move(thread));
    m_store->setState(LinkState::Connecting);
    inWorker([](Worker& target) { target.start(); });
}

void Engine::stop() {
    if (!m_worker) {
        return;
    }
    stopRecording();
    m_worker->cancel();
    m_store->setState(LinkState::Stopped);
    m_store->closeCommands(Message(QT_TRANSLATE_NOOP("Command", "The session was stopped")));
    // Not by an event that quits from inside: Qt still touches the event loop of the thread for a
    // moment after posting, and the loop could already be gone. The thread sanitizer found this.
    m_threads.back()->quit();
    m_worker = nullptr;
}

void Engine::send(const Command& command) {
    inWorker([id = ++m_lastId, command](Worker& target) { target.send(command, id); });
}

void Engine::startRecording(const QString& file) {
    if (!m_worker || (m_recorder && m_recorder->active())) {
        return;
    }
    const PacketFormat& format = m_store->format();
    const Micros base = m_store->now();
    SessionInfo info;
    info.startedMs = m_store->wallMsAt(base);
    info.source = m_sourceName;
    info.formatName = QString::fromStdString(format.name);
    info.formatJson = copyOf(asBytes(format.sourceText));
    m_recorder = std::make_shared<Recorder>(file, std::move(info), base);
    inWorker([recorder = m_recorder](Worker& target) { target.setRecorder(recorder); });
}

void Engine::stopRecording() {
    if (m_recorder && m_recorder->active()) {
        m_recorder->finish();
        inWorker([](Worker& target) { target.setRecorder(nullptr); });
    }
}

std::optional<RecorderStatus> Engine::recording() const {
    return m_recorder ? std::optional(m_recorder->status()) : std::nullopt;
}

} // namespace ds
