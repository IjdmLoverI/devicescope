#pragma once

#include <QString>

#include <functional>

namespace ds {

struct ExportResult {
    bool ok = false;
    bool cancelled = false;
    /// The recording is damaged: the file holds only the packets before the damage. Its name says
    /// so too, see `file`.
    bool partial = false;
    /// Packets written.
    qint64 rows = 0;
    /// The file that was made. A partial one is called "name (partial).csv".
    QString file;
    /// In English; empty when `ok` or `cancelled`.
    QString error;
};

/// Gets the finished part from 0 to 1 and returns false to cancel.
using ExportProgress = std::function<bool(double part)>;

/// Decodes a recorded session and writes its values to `target`: an .xlsx workbook with the
/// values, the events and the session data, or a .csv table with the values only.
///
/// The file appears under its name only when it is complete. Call it outside the window thread:
/// a long session takes a while.
[[nodiscard]] ExportResult exportSession(const QString& database, qint64 session,
                                         const QString& target, bool ukrainianLabels,
                                         const ExportProgress& progress);

} // namespace ds
