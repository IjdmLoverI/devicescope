#include "engine/database.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>

namespace ds {

namespace {

constexpr int kSchemaVersion = 1;

constexpr std::array kTables{
    "CREATE TABLE IF NOT EXISTS sessions (id INTEGER PRIMARY KEY, started_ms INTEGER NOT NULL,"
    " source TEXT NOT NULL, format_name TEXT NOT NULL, format_json BLOB NOT NULL,"
    " length_us INTEGER NOT NULL DEFAULT 0, bytes INTEGER NOT NULL DEFAULT 0,"
    " closed INTEGER NOT NULL DEFAULT 0)",
    "CREATE TABLE IF NOT EXISTS records (id INTEGER PRIMARY KEY, session INTEGER NOT NULL"
    " REFERENCES sessions(id), at_us INTEGER NOT NULL, kind INTEGER NOT NULL,"
    " data BLOB NOT NULL)",
    "CREATE INDEX IF NOT EXISTS records_by_session ON records (session, id)",
    "CREATE TABLE IF NOT EXISTS events (id INTEGER PRIMARY KEY, session INTEGER NOT NULL"
    " REFERENCES sessions(id), at_us INTEGER NOT NULL, wall_ms INTEGER NOT NULL,"
    " kind TEXT NOT NULL, text TEXT NOT NULL)",
    "CREATE INDEX IF NOT EXISTS events_by_session ON events (session, id)",
};

constexpr const char* kSessionColumns =
    "SELECT id, started_ms, source, format_name, format_json, length_us, bytes, closed"
    " FROM sessions ";

SessionInfo sessionFrom(const QSqlQuery& row) {
    return {.id = row.value(0).toLongLong(),
            .startedMs = row.value(1).toLongLong(),
            .source = row.value(2).toString(),
            .formatName = row.value(3).toString(),
            .formatJson = row.value(4).toByteArray(),
            .length = Micros(row.value(5).toLongLong()),
            .bytes = row.value(6).toLongLong(),
            .closed = row.value(7).toBool()};
}

qint64 numberOf(Micros time) {
    return time.count();
}

} // namespace

/// A query that keeps its error text in the owner.
class Database::Statement {
public:
    Statement(Database& owner, const char* text) : Statement(owner, QString::fromLatin1(text)) {}
    Statement(Database& owner, const QString& text) : m_owner(owner), m_query(owner.m_database) {
        m_query.setForwardOnly(true);
        m_ok = m_query.prepare(text);
        keepError();
    }
    Statement& bind(const QVariant& value) {
        m_query.addBindValue(value);
        return *this;
    }
    bool run() {
        m_ok = m_ok && m_query.exec();
        keepError();
        return m_ok;
    }
    QSqlQuery& query() { return m_query; }
    /// False at the end of the rows and also after an error: ask failed().
    bool next() {
        const bool more = m_query.next();
        m_ok = more || !m_query.lastError().isValid();
        keepError();
        return more;
    }
    [[nodiscard]] bool failed() const { return !m_ok; }

private:
    void keepError() {
        if (!m_ok) {
            m_owner.m_error = m_query.lastError().text();
        }
    }
    Database& m_owner;
    QSqlQuery m_query;
    bool m_ok = false;
};

Database::Database(QString file)
    : m_name(QUuid::createUuid().toString(QUuid::WithoutBraces)), m_file(std::move(file)),
      m_database(QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_name)) {}

Database::~Database() {
    m_database.close();
    m_database = QSqlDatabase(); // removeDatabase() wants that nobody uses the connection
    QSqlDatabase::removeDatabase(m_name);
}

bool Database::run(const QString& statement) {
    return Statement(*this, statement).run();
}

bool Database::open() {
    QDir().mkpath(QFileInfo(m_file).absolutePath());
    m_database.setDatabaseName(m_file);
    m_database.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));
    if (!m_database.open()) {
        m_error = m_database.lastError().text();
        return false;
    }
    int version = 0;
    {
        Statement read(*this, "PRAGMA user_version");
        if (!read.run() || !read.query().next()) {
            return false;
        }
        version = read.query().value(0).toInt();
    }
    if (version > kSchemaVersion) {
        m_error = QStringLiteral("The file was made by a newer version of the program");
        return false;
    }
    // FULL: a saved portion is really on the disk and survives a power loss. There are only a few
    // portions a second, so this costs little.
    if (!run(QStringLiteral("PRAGMA journal_mode=WAL")) ||
        !run(QStringLiteral("PRAGMA synchronous=FULL")) ||
        !run(QStringLiteral("PRAGMA foreign_keys=ON"))) {
        return false;
    }
    if (version == kSchemaVersion) {
        return true;
    }
    if (!begin()) {
        return false;
    }
    for (const char* const table : kTables) {
        if (!run(QString::fromLatin1(table))) {
            rollback();
            return false;
        }
    }
    return run(QStringLiteral("PRAGMA user_version=%1").arg(kSchemaVersion)) && commit();
}

std::optional<std::vector<SessionInfo>> Database::sessions() {
    std::vector<SessionInfo> result;
    Statement read(*this,
                   QString::fromLatin1(kSessionColumns) + QStringLiteral("ORDER BY id DESC"));
    if (!read.run()) {
        return std::nullopt;
    }
    while (read.next()) {
        result.push_back(sessionFrom(read.query()));
    }
    return read.failed() ? std::nullopt : std::optional(std::move(result));
}

std::optional<SessionInfo> Database::session(qint64 id) {
    Statement read(*this, QString::fromLatin1(kSessionColumns) + QStringLiteral("WHERE id = ?"));
    if (!read.bind(id).run() || !read.next()) {
        if (!read.failed()) {
            m_error = QStringLiteral("The recorded session was not found");
        }
        return std::nullopt;
    }
    return sessionFrom(read.query());
}

bool Database::records(qint64 session, qint64 after, int limit, std::vector<Record>& page) {
    page.clear();
    Statement read(*this, "SELECT id, at_us, kind, data FROM records"
                          " WHERE session = ? AND id > ? ORDER BY id LIMIT ?");
    if (!read.bind(session).bind(after).bind(limit).run()) {
        return false;
    }
    while (read.next()) {
        const QSqlQuery& row = read.query();
        page.push_back({.id = row.value(0).toLongLong(),
                        .at = Micros(row.value(1).toLongLong()),
                        .kind = static_cast<RecordKind>(row.value(2).toInt()),
                        .bytes = row.value(3).toByteArray()});
    }
    return !read.failed();
}

std::optional<std::vector<StoredEvent>> Database::events(qint64 session) {
    std::vector<StoredEvent> result;
    Statement read(*this, "SELECT at_us, wall_ms, kind, text FROM events"
                          " WHERE session = ? ORDER BY id");
    if (!read.bind(session).run()) {
        return std::nullopt;
    }
    while (read.next()) {
        const QSqlQuery& row = read.query();
        result.push_back({.at = Micros(row.value(0).toLongLong()),
                          .wallMs = row.value(1).toLongLong(),
                          .kind = row.value(2).toString(),
                          .text = row.value(3).toString()});
    }
    return read.failed() ? std::nullopt : std::optional(std::move(result));
}

bool Database::begin() {
    const bool ok = m_database.transaction();
    if (!ok) {
        m_error = m_database.lastError().text();
    }
    return ok;
}

bool Database::commit() {
    const bool ok = m_database.commit();
    if (!ok) {
        m_error = m_database.lastError().text();
    }
    return ok;
}

void Database::rollback() {
    m_database.rollback();
}

std::optional<qint64> Database::addSession(const SessionInfo& info) {
    Statement add(*this, "INSERT INTO sessions (started_ms, source, format_name, format_json)"
                         " VALUES (?, ?, ?, ?)");
    add.bind(info.startedMs).bind(info.source).bind(info.formatName).bind(info.formatJson);
    if (!add.run()) {
        return std::nullopt;
    }
    return add.query().lastInsertId().toLongLong();
}

bool Database::addRecord(qint64 session, Micros at, RecordKind kind, const QByteArray& bytes) {
    Statement add(*this, "INSERT INTO records (session, at_us, kind, data) VALUES (?, ?, ?, ?)");
    // A null array would become NULL in the database.
    return add.bind(session)
        .bind(numberOf(at))
        .bind(static_cast<int>(kind))
        .bind(bytes.isNull() ? QByteArray("") : bytes)
        .run();
}

bool Database::addEvent(qint64 session, const StoredEvent& event) {
    Statement add(*this, "INSERT INTO events (session, at_us, wall_ms, kind, text)"
                         " VALUES (?, ?, ?, ?, ?)");
    return add.bind(session)
        .bind(numberOf(event.at))
        .bind(event.wallMs)
        .bind(event.kind)
        .bind(event.text)
        .run();
}

bool Database::updateSession(qint64 session, Micros length, qint64 bytes, bool closed) {
    Statement update(*this,
                     "UPDATE sessions SET length_us = ?, bytes = ?, closed = ? WHERE id = ?");
    return update.bind(numberOf(length)).bind(bytes).bind(closed).bind(session).run();
}

} // namespace ds
