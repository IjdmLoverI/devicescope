#pragma once

#include "engine/database.h"
#include "engine/source_settings.h"

#include <QTimer>

#include <deque>

namespace ds {

/// Plays a recorded session. The data goes through the same parser as the live data, with the
/// times of the recording.
class ReplaySource final : public Source {
    Q_OBJECT

public:
    explicit ReplaySource(ReplaySettings settings);
    void open() override;
    void close() override;

private:
    using Clock = std::chrono::steady_clock;

    bool writeBytes(const QByteArray& bytes) override;
    void step();
    [[nodiscard]] bool loadMore();
    void finish(const Message& reason);
    void play(const Record& record);

    ReplaySettings m_settings;
    Database m_database;
    QTimer m_timer{this};
    std::deque<Record> m_ahead;
    qint64 m_lastId = 0;
    bool m_allLoaded = false;
    /// The file could not be read further.
    bool m_damaged = false;
    bool m_playing = false;
    Clock::time_point m_last;
    Micros m_position{0};
};

} // namespace ds
