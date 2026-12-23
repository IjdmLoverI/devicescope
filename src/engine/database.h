#pragma once

#include "core/decoder.h"

#include <QSqlDatabase>
#include <QString>

#include <optional>
#include <vector>

namespace ds {

/// Kinds of rows in the table of records. The numbers are stored in files: do not change them.
enum class RecordKind { Received = 0, Sent = 1, Restart = 2 };

struct SessionInfo {
    qint64 id = 0;
    /// Milliseconds since 1970.
    qint64 startedMs = 0;
    QString source{};
    QString formatName{};
    QByteArray formatJson{};
    Micros length{0};
    qint64 bytes = 0;
    /// False when the program did not finish the recording: it is running now or it was killed.
    bool closed = false;
};

struct Record {
    qint64 id = 0;
    Micros at{0};
    RecordKind kind = RecordKind::Received;
    QByteArray bytes{};
};

struct StoredEvent {
    Micros at{0};
    qint64 wallMs = 0;
    QString kind{};
    QString text{};
};

/// One connection to a file with sessions. Use it only in the thread that made it.
///
/// The file works in the write-ahead mode of SQLite: after a crash or a power loss it opens and
/// holds everything up to the last saved portion.
class Database {
public:
    explicit Database(QString file);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    Database(Database&&) = delete;
    Database& operator=(Database&&) = delete;

    /// Opens the file and creates the tables when needed.
    [[nodiscard]] bool open();
    /// The last error, in English.
    [[nodiscard]] QString error() const { return m_error; }

    // Nothing or false means that the file could not be read, see error(). An empty list is a good
    // answer; the two must never be mixed up, or a damaged recording would look like a short one.
    [[nodiscard]] std::optional<std::vector<SessionInfo>> sessions();
    [[nodiscard]] std::optional<SessionInfo> session(qint64 id);
    /// Puts the next records after the record `after` into `page`, at most `limit`. After an error
    /// the page holds what was read before it.
    [[nodiscard]] bool records(qint64 session, qint64 after, int limit, std::vector<Record>& page);
    [[nodiscard]] std::optional<std::vector<StoredEvent>> events(qint64 session);

    // For the recorder. Every function returns false on an error.
    [[nodiscard]] bool begin();
    [[nodiscard]] bool commit();
    void rollback();
    [[nodiscard]] std::optional<qint64> addSession(const SessionInfo& info);
    [[nodiscard]] bool addRecord(qint64 session, Micros at, RecordKind kind,
                                 const QByteArray& bytes);
    [[nodiscard]] bool addEvent(qint64 session, const StoredEvent& event);
    [[nodiscard]] bool updateSession(qint64 session, Micros length, qint64 bytes, bool closed);

    /// Any statement without a result; the tests use it to make trouble.
    [[nodiscard]] bool run(const QString& statement);

private:
    class Statement;

    QString m_name;
    QString m_file;
    QSqlDatabase m_database;
    QString m_error;
};

} // namespace ds
