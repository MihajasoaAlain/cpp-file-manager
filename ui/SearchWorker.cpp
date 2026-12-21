#include "SearchWorker.hpp"

#include "QtPath.hpp"

#include <QElapsedTimer>
#include <QStringList>

#include <limits>

namespace fm {

SearchQuery parseSearchText(const QString& text) {
    SearchQuery query;
    QStringList words;
    for (const QString& token : text.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (token.startsWith(QLatin1String("ext:"), Qt::CaseInsensitive)) {
            for (std::string& ext : FileSearch::parseExtensions(token.mid(4).toStdString())) {
                if (std::find(query.extensions.begin(), query.extensions.end(), ext) ==
                    query.extensions.end()) {
                    query.extensions.push_back(std::move(ext));
                }
            }
        } else {
            words << token;
        }
    }
    query.namePattern = QFile::encodeName(words.join(QLatin1Char(' '))).toStdString();
    return query;
}

SearchWorker::SearchWorker(QObject* parent) : QObject(parent) {
    qRegisterMetaType<fm::SearchQuery>("fm::SearchQuery");
    qRegisterMetaType<fm::SearchStats>("fm::SearchStats");
    qRegisterMetaType<fm::EntryBatch>("fm::EntryBatch");
}

void SearchWorker::setCurrentGeneration(quint64 generation) {
    current_.store(generation);
    cancel_.store(true); // interrupts whatever older search is running
}

void SearchWorker::cancelAll() { setCurrentGeneration(std::numeric_limits<quint64>::max()); }

void SearchWorker::start(const SearchQuery& query, quint64 generation) {
    // Order matters: clear the flag first, then check the generation. A
    // newer generation announced after the check sets the flag again and so
    // still interrupts this search; one announced before fails the check.
    cancel_.store(false);
    if (generation != current_.load()) return;

    EntryBatch batch;
    QElapsedTimer sinceFlush;
    sinceFlush.start();
    auto flush = [&] {
        if (batch.empty()) return;
        emit matches(generation, batch);
        batch.clear();
        sinceFlush.restart();
    };

    const auto result = FileSearch().search(
        query,
        [&](const FileEntry& entry) {
            batch.push_back(entry);
            if (batch.size() >= kBatchSize || sinceFlush.elapsed() >= kBatchIntervalMs) flush();
        },
        &cancel_);

    if (generation != current_.load()) return; // superseded: stay silent
    if (!result.ok()) {
        emit failed(generation, QStringLiteral("%1: %2").arg(toQString(result.error().path),
                                                              QString::fromStdString(
                                                                  result.error().message)));
        return;
    }
    flush();
    emit finished(generation, result.value());
}

} // namespace fm
