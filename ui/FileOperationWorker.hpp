#pragma once

#include "operations/FileOperations.hpp"
#include "operations/Trash.hpp"

#include <QMetaType>
#include <QObject>
#include <QString>

#include <atomic>
#include <filesystem>
#include <memory>
#include <vector>

namespace fm {

/// One unit of work for the worker thread.
struct OperationRequest {
    enum class Kind { Copy, Move, Trash, Delete };

    Kind kind = Kind::Copy;
    std::vector<std::filesystem::path> sources;
    std::filesystem::path destination; ///< target folder; unused by Trash and Delete
    ConflictPolicy conflict = ConflictPolicy::Fail;
};

/// Runs long file operations away from the GUI thread.
///
/// The object is moved to a worker thread; run() is invoked through a queued
/// connection and reports back with signals, which Qt delivers on the GUI
/// thread. Only cancel() may be called directly from another thread.
class FileOperationWorker : public QObject {
    Q_OBJECT

public:
    /// Minimum time between two progress signals, so that a fast copy does
    /// not flood the GUI event loop.
    static constexpr int kProgressIntervalMs = 50;

    FileOperationWorker(std::shared_ptr<IFileOperations> operations, std::shared_ptr<Trash> trash,
                        QObject* parent = nullptr);

    /// Asks the running operation to stop at its next checkpoint.
    /// Thread-safe; has no effect when nothing is running.
    void cancel();

public slots:
    void run(const fm::OperationRequest& request);

signals:
    void progress(quint64 bytesDone, quint64 bytesTotal, int itemsDone, int itemsTotal,
                  const QString& currentItem);
    void finished(const fm::OperationRequest& request, const fm::OperationReport& report);

private:
    std::shared_ptr<IFileOperations> operations_;
    std::shared_ptr<Trash> trash_;
    std::atomic<bool> cancel_{false};
};

} // namespace fm

Q_DECLARE_METATYPE(fm::OperationRequest)
Q_DECLARE_METATYPE(fm::OperationReport)
