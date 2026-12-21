#pragma once

#include "core/FileEntry.hpp"
#include "search/FileSearch.hpp"

#include <QMetaType>
#include <QObject>
#include <QString>

#include <atomic>
#include <vector>

namespace fm {

using EntryBatch = std::vector<FileEntry>;

/// Turns the text of the search field into a query: words are the name
/// pattern, tokens of the form `ext:cpp,hpp` restrict the extension.
/// The root, recursion and hidden-file settings are left at their defaults
/// for the caller to fill in.
SearchQuery parseSearchText(const QString& text);

/// Runs FileSearch on a worker thread and streams the matches back in
/// batches.
///
/// Every search carries a generation number. The GUI announces the newest
/// one with setCurrentGeneration() (thread-safe), which also interrupts a
/// search that is still running; results of older generations are never
/// reported.
class SearchWorker : public QObject {
    Q_OBJECT

public:
    static constexpr int kBatchIntervalMs = 100;
    static constexpr std::size_t kBatchSize = 200;

    explicit SearchWorker(QObject* parent = nullptr);

    /// Thread-safe. Makes `generation` the only search allowed to run.
    void setCurrentGeneration(quint64 generation);
    /// Thread-safe. Stops the running search and rejects queued ones.
    void cancelAll();

public slots:
    void start(const fm::SearchQuery& query, quint64 generation);

signals:
    void matches(quint64 generation, const fm::EntryBatch& entries);
    void finished(quint64 generation, const fm::SearchStats& stats);
    void failed(quint64 generation, const QString& message);

private:
    std::atomic<quint64> current_{0};
    std::atomic<bool> cancel_{false};
};

} // namespace fm

Q_DECLARE_METATYPE(fm::SearchQuery)
Q_DECLARE_METATYPE(fm::SearchStats)
Q_DECLARE_METATYPE(fm::EntryBatch)
