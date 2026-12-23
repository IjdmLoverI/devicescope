#include "engine/exporter.h"

#include "engine/database.h"
#include "engine/source.h"
#include "engine/xlsx_checked_rewind.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <xlsxwriter.h>

#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>

namespace ds {

namespace {

constexpr int kPage = 500;

struct Column {
    QString title;
    const Field* field = nullptr;
};

/// The value as the program holds it, not the digits that the screen shows. A value is a `double`,
/// so a 64-bit whole number above 2^53 is already rounded; the recording keeps its exact bytes.
QByteArray exactNumber(const Field& field, double value) {
    std::array<char, 64> buffer{};
    char* const end = buffer.data() + buffer.size();
    std::to_chars_result result{};
    const bool plain = field.scale == 1.0 && field.offset == 0.0;
    if (plain && field.type == FieldType::F32) {
        result = std::to_chars(buffer.data(), end, static_cast<float>(value));
    } else if (plain) {
        result = field.type == FieldType::F64
                     ? std::to_chars(buffer.data(), end, value)
                     : std::to_chars(buffer.data(), end, value, std::chars_format::fixed, 0);
    } else {
        // 2976 * 0.01 is 29.760000000000002 in binary; 15 digits give the 29.76 that was meant.
        result = std::to_chars(buffer.data(), end, value, std::chars_format::general, 15);
    }
    return {buffer.data(), static_cast<qsizetype>(result.ptr - buffer.data())};
}

/// One kind of a file. Every function returns false on an error.
class TableWriter {
public:
    TableWriter() = default;
    TableWriter(const TableWriter&) = delete;
    TableWriter& operator=(const TableWriter&) = delete;
    TableWriter(TableWriter&&) = delete;
    TableWriter& operator=(TableWriter&&) = delete;
    virtual ~TableWriter() = default;

    virtual bool begin(const std::vector<Column>& columns) = 0;
    virtual bool addRow(qint64 wallMs, double seconds, std::span<const double> values) = 0;
    /// `damage` says why the rest of the recording is missing; empty when nothing is.
    virtual bool finish(const SessionInfo& info, const Counters& counters,
                        const std::vector<StoredEvent>& events, const QString& damage) = 0;
    [[nodiscard]] virtual QString error() const = 0;
};

class CsvWriter final : public TableWriter {
public:
    explicit CsvWriter(const QString& path) : m_file(path) {}

    bool begin(const std::vector<Column>& columns) override {
        if (!m_file.open(QIODevice::WriteOnly)) {
            return false;
        }
        m_columns = columns;
        // Without this mark Excel shows wrong letters for "°C" and for Ukrainian names.
        QByteArray line("\xEF\xBB\xBFtime,seconds");
        for (const Column& column : columns) {
            line += ',' + quoted(column.title.toUtf8());
        }
        return write(line);
    }

    bool addRow(qint64 wallMs, double seconds, std::span<const double> values) override {
        QByteArray line = QDateTime::fromMSecsSinceEpoch(wallMs)
                              .toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzz"))
                              .toLatin1();
        line += ',' + QByteArray::number(seconds, 'f', 6);
        for (std::size_t i = 0; i < values.size(); ++i) {
            line += ',';
            if (std::isfinite(values[i])) {
                line += exactNumber(*m_columns[i].field, values[i]);
            }
        }
        return write(line);
    }

    bool finish(const SessionInfo& /*info*/, const Counters& /*counters*/,
                const std::vector<StoredEvent>& /*events*/, const QString& /*damage*/) override {
        const bool ok = m_file.flush();
        m_file.close();
        return ok;
    }

    [[nodiscard]] QString error() const override { return m_file.errorString(); }

private:
    /// Names come from a description file that people pass around. A spreadsheet takes a text that
    /// begins like a formula for a formula, so it gets an apostrophe.
    static QByteArray quoted(QByteArray text) {
        if (!text.isEmpty() && QByteArray("=+-@\t\r").contains(text.front())) {
            text.prepend('\'');
        }
        if (text.contains(',') || text.contains('"') || text.contains('\n') ||
            text.contains('\r')) {
            text.replace('"', "\"\"");
            return '"' + text + '"';
        }
        return text;
    }
    bool write(QByteArray& line) {
        line += "\r\n";
        return m_file.write(line) == line.size();
    }

    QFile m_file;
    std::vector<Column> m_columns;
};

class XlsxWriter final : public TableWriter {
public:
    explicit XlsxWriter(const QString& path) {
        [[maybe_unused]] const int old = ds_take_rewind_failure();
        lxw_workbook_options options{};
        options.constant_memory = LXW_TRUE; // rows go to the disk, not to the memory
        m_workbook.reset(workbook_new_opt(path.toUtf8().constData(), &options));
    }

    bool begin(const std::vector<Column>& columns) override {
        if (!m_workbook) {
            return false;
        }
        m_columns = columns;
        m_bold = workbook_add_format(m_workbook.get());
        format_set_bold(m_bold);
        m_time = workbook_add_format(m_workbook.get());
        format_set_num_format(m_time, "yyyy-mm-dd hh:mm:ss.000");
        for (const Column& column : columns) {
            lxw_format* const format = workbook_add_format(m_workbook.get());
            const std::string zeros(static_cast<std::size_t>(column.field->decimals), '0');
            format_set_num_format(format,
                                  column.field->decimals > 0 ? ("0." + zeros).c_str() : "0");
            m_formats.push_back(format);
        }
        return addDataSheet();
    }

    bool addRow(qint64 wallMs, double seconds, std::span<const double> values) override {
        if (m_row >= LXW_ROW_MAX && !addDataSheet()) {
            return false;
        }
        keep(worksheet_write_number(m_sheet, m_row, 0, serialTime(wallMs), m_time));
        keep(worksheet_write_number(m_sheet, m_row, 1, seconds, nullptr));
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (std::isfinite(values[i])) {
                keep(worksheet_write_number(m_sheet, m_row, static_cast<lxw_col_t>(i + 2),
                                            values[i], m_formats[i]));
            }
        }
        ++m_row;
        return m_error == LXW_NO_ERROR;
    }

    bool finish(const SessionInfo& info, const Counters& counters,
                const std::vector<StoredEvent>& events, const QString& damage) override {
        addEvents(events);
        addSummary(info, counters, damage);
        keep(workbook_close(m_workbook.release()));
        m_temporaryFailed = ds_take_rewind_failure() != 0;
        return m_error == LXW_NO_ERROR && !m_temporaryFailed;
    }

    [[nodiscard]] QString error() const override {
        if (m_temporaryFailed) {
            return QStringLiteral("The temporary folder is full or cannot be written: ") +
                   QDir::toNativeSeparators(QDir::tempPath());
        }
        return m_error == LXW_NO_ERROR ? QStringLiteral("Cannot create the file")
                                       : QString::fromUtf8(lxw_strerror(m_error));
    }

private:
    /// For a workbook that is not written to the end. The library closes the temporary file of a
    /// sheet only when it puts the workbook together.
    struct Closer {
        void operator()(lxw_workbook* workbook) const {
            lxw_worksheet* sheet = nullptr;
            STAILQ_FOREACH(sheet, workbook->worksheets, list_pointers) {
                if (sheet->optimize_tmpfile != nullptr) {
                    // The library opened it. NOLINTNEXTLINE(cppcoreguidelines-owning-memory)
                    std::fclose(sheet->optimize_tmpfile);
                    sheet->optimize_tmpfile = nullptr;
                }
            }
            lxw_workbook_free(workbook);
        }
    };

    void keep(lxw_error error) {
        if (m_error == LXW_NO_ERROR) {
            m_error = error;
        }
    }

    /// A cell of Excel holds 32,767 characters, and one longer text would spoil the whole file.
    void writeText(lxw_worksheet* sheet, lxw_row_t row, lxw_col_t column, const QString& text) {
        constexpr qsizetype kLongest = 32'000;
        const QString kept =
            text.size() > kLongest ? text.left(kLongest) + QStringLiteral(" (cut)") : text;
        keep(worksheet_write_string(sheet, row, column, kept.toUtf8().constData(), nullptr));
    }

    /// Excel counts days from the end of 1899 and knows no time zones: local time is written.
    static double serialTime(qint64 wallMs) {
        const int offset = QDateTime::fromMSecsSinceEpoch(wallMs).offsetFromUtc();
        return static_cast<double>(wallMs + qint64{offset} * 1000) / 86'400'000.0 + 25569.0;
    }

    /// A sheet has a limit of 1,048,576 rows; a longer session goes on in the next sheet.
    bool addDataSheet() {
        ++m_dataSheets;
        const std::string name =
            m_dataSheets == 1 ? "Data" : "Data " + std::to_string(m_dataSheets);
        m_sheet = workbook_add_worksheet(m_workbook.get(), name.c_str());
        if (m_sheet == nullptr) {
            return false;
        }
        worksheet_set_column(m_sheet, 0, 0, 24, nullptr);
        worksheet_set_column(m_sheet, 1, static_cast<lxw_col_t>(m_columns.size() + 1), 16, nullptr);
        worksheet_freeze_panes(m_sheet, 1, 0);
        keep(worksheet_write_string(m_sheet, 0, 0, "Time", m_bold));
        keep(worksheet_write_string(m_sheet, 0, 1, "Seconds", m_bold));
        for (std::size_t i = 0; i < m_columns.size(); ++i) {
            keep(worksheet_write_string(m_sheet, 0, static_cast<lxw_col_t>(i + 2),
                                        m_columns[i].title.toUtf8().constData(), m_bold));
        }
        m_row = 1;
        return m_error == LXW_NO_ERROR;
    }

    void addEvents(const std::vector<StoredEvent>& events) {
        lxw_worksheet* const sheet = workbook_add_worksheet(m_workbook.get(), "Events");
        worksheet_set_column(sheet, 0, 0, 24, nullptr);
        worksheet_set_column(sheet, 2, 2, 70, nullptr);
        keep(worksheet_write_string(sheet, 0, 0, "Time", m_bold));
        keep(worksheet_write_string(sheet, 0, 1, "Kind", m_bold));
        keep(worksheet_write_string(sheet, 0, 2, "Text", m_bold));
        lxw_row_t row = 1;
        for (const StoredEvent& event : events) {
            if (row >= LXW_ROW_MAX) {
                break;
            }
            keep(worksheet_write_number(sheet, row, 0, serialTime(event.wallMs), m_time));
            writeText(sheet, row, 1, event.kind);
            writeText(sheet, row, 2, event.text);
            ++row;
        }
    }

    void addSummary(const SessionInfo& info, const Counters& counters, const QString& damage) {
        lxw_worksheet* const sheet = workbook_add_worksheet(m_workbook.get(), "Session");
        worksheet_set_column(sheet, 0, 1, 32, nullptr);
        lxw_row_t row = 0;
        const auto text = [&](const char* name, const QString& value) {
            keep(worksheet_write_string(sheet, row, 0, name, m_bold));
            writeText(sheet, row++, 1, value);
        };
        const auto number = [&](const char* name, auto value) {
            keep(worksheet_write_string(sheet, row, 0, name, m_bold));
            keep(worksheet_write_number(sheet, row++, 1, static_cast<double>(value), nullptr));
        };
        keep(worksheet_write_string(sheet, row, 0, "Started", m_bold));
        keep(worksheet_write_number(sheet, row++, 1, serialTime(info.startedMs), m_time));
        text("Source", info.source);
        text("Packet format", info.formatName);
        number("Length, s", std::chrono::duration<double>(info.length).count());
        number("Bytes received", counters.bytesIn);
        number("Good packets", counters.good);
        number("Broken packets", counters.broken);
        number("Lost packets", counters.lost);
        text("Recording finished", info.closed ? QStringLiteral("yes") : QStringLiteral("no"));
        if (!damage.isEmpty()) {
            text("Partial export", QStringLiteral("The recording is damaged, the data after this "
                                                  "place is missing: ") +
                                       damage);
        }
    }

    std::unique_ptr<lxw_workbook, Closer> m_workbook;
    // These belong to the workbook.
    lxw_worksheet* m_sheet = nullptr;
    lxw_format* m_bold = nullptr;
    lxw_format* m_time = nullptr;
    std::vector<lxw_format*> m_formats;
    std::vector<Column> m_columns;
    lxw_row_t m_row = 0;
    int m_dataSheets = 0;
    lxw_error m_error = LXW_NO_ERROR;
    bool m_temporaryFailed = false;
};

class Export {
public:
    Export(Database& database, SessionInfo info, const PacketFormat& format)
        : m_database(database), m_info(std::move(info)), m_format(format), m_decoder(format) {}

    ExportResult run(TableWriter& writer, bool ukrainian, const ExportProgress& progress) {
        std::vector<Column> columns;
        for (const Field& field : m_format.fields) {
            QString title = QString::fromStdString(ukrainian ? field.labelUk : field.label);
            const std::string& unit = ukrainian ? field.unitUk : field.unit;
            if (!unit.empty()) {
                title += QStringLiteral(", ") + QString::fromStdString(unit);
            }
            columns.push_back({title, &field});
        }
        ExportResult result;
        bool ok = writer.begin(columns);
        qint64 lastId = 0;
        QString damage;
        std::vector<Record> page;
        for (bool more = true; ok && more;) {
            if (!m_database.records(m_info.id, lastId, kPage, page)) {
                damage = m_database.error();
            }
            more = damage.isEmpty() && page.size() == static_cast<std::size_t>(kPage);
            for (const Record& record : page) {
                decode(record);
                lastId = record.id;
            }
            if (!more) { // what is still waiting in the parser
                m_decoder.restart(damage.isEmpty() || page.empty() ? m_info.length : page.back().at,
                                  m_batch);
            }
            ok = writeRows(writer, result.rows);
            if (ok && !page.empty() && m_info.length.count() > 0 &&
                !progress(std::min(1.0, static_cast<double>(page.back().at.count()) /
                                            static_cast<double>(m_info.length.count())))) {
                result.cancelled = true;
                return result;
            }
        }
        const std::optional<std::vector<StoredEvent>> events = m_database.events(m_info.id);
        if (!events && damage.isEmpty()) {
            damage = m_database.error();
        }
        ok = ok && writer.finish(m_info, m_decoder.counters(),
                                 events.value_or(std::vector<StoredEvent>{}), damage);
        result.ok = ok && damage.isEmpty();
        result.partial = ok && !damage.isEmpty();
        result.error = ok ? damage : writer.error();
        return result;
    }

private:
    void decode(const Record& record) {
        switch (record.kind) {
        case RecordKind::Received:
            m_decoder.feed(record.at, viewOf(record.bytes), m_batch);
            break;
        case RecordKind::Restart:
            m_decoder.restart(record.at, m_batch);
            break;
        case RecordKind::Sent:
            break;
        }
    }

    bool writeRows(TableWriter& writer, qint64& rows) {
        const std::size_t width = m_format.fields.size();
        bool ok = true;
        for (std::size_t i = 0; ok && i < m_batch.times.size(); ++i) {
            const Micros at = m_batch.times[i];
            ok =
                writer.addRow(m_info.startedMs +
                                  std::chrono::duration_cast<std::chrono::milliseconds>(at).count(),
                              std::chrono::duration<double>(at).count(),
                              std::span(m_batch.values).subspan(i * width, width));
            rows += ok ? 1 : 0;
        }
        m_batch.clear();
        return ok;
    }

    Database& m_database;
    SessionInfo m_info;
    const PacketFormat& m_format;
    Decoder m_decoder;
    DecodedBatch m_batch;
};

/// "a/b.csv" -> "a/b (partial).csv", or "a/b (partial 2).csv" if that one exists: nobody was asked
/// whether it may be replaced.
QString partialName(const QString& target) {
    const qsizetype dot = target.lastIndexOf(QLatin1Char('.'));
    QString name = target.left(dot) + QStringLiteral(" (partial)") + target.mid(dot);
    for (int number = 2; QFileInfo::exists(name); ++number) {
        name = target.left(dot) + QStringLiteral(" (partial %1)").arg(number) + target.mid(dot);
    }
    return name;
}

ExportResult failure(const QString& error) {
    ExportResult result;
    result.error = error;
    return result;
}

} // namespace

ExportResult exportSession(const QString& databaseFile, qint64 session, const QString& target,
                           bool ukrainianLabels, const ExportProgress& progress) {
    Database database(databaseFile);
    if (!database.open()) {
        return failure(database.error());
    }
    const std::optional<SessionInfo> info = database.session(session);
    if (!info) {
        return failure(database.error());
    }
    const FormatResult format = parsePacketFormat(info->formatJson.toStdString());
    if (const auto* error = std::get_if<FormatError>(&format)) {
        return failure(QString::fromStdString(error->english()));
    }

    const QString part = target + QStringLiteral(".part");
    ExportResult result;
    {
        std::unique_ptr<TableWriter> writer;
        if (target.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive)) {
            writer = std::make_unique<XlsxWriter>(part);
        } else {
            writer = std::make_unique<CsvWriter>(part);
        }
        result = Export(database, *info, std::get<PacketFormat>(format))
                     .run(*writer, ukrainianLabels, progress);
    }
    if (result.ok || result.partial) {
        result.file = result.partial ? partialName(target) : target;
        std::error_code error;
        std::filesystem::rename(QFileInfo(part).filesystemFilePath(),
                                QFileInfo(result.file).filesystemFilePath(), error);
        if (error) {
            result.ok = false;
            result.partial = false;
            result.file.clear();
            result.error = QString::fromLocal8Bit(error.message());
        }
    }
    if (!result.ok && !result.partial) {
        QFile::remove(part);
    }
    return result;
}

} // namespace ds
