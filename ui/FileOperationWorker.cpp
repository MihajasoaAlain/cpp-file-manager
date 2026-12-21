#include "FileOperationWorker.hpp"

#include "QtPath.hpp"

#include <QElapsedTimer>

namespace fm {

FileOperationWorker::FileOperationWorker(std::shared_ptr<IFileOperations> operations,
                                         std::shared_ptr<Trash> trash, QObject* parent)
    : QObject(parent), operations_(std::move(operations)), trash_(std::move(trash)) {
    // Needed to carry these types through queued (cross-thread) connections.
    qRegisterMetaType<fm::OperationRequest>("fm::OperationRequest");
    qRegisterMetaType<fm::OperationReport>("fm::OperationReport");
}

void FileOperationWorker::cancel() { cancel_.store(true, std::memory_order_relaxed); }

void FileOperationWorker::run(const OperationRequest& request) {
    cancel_.store(false, std::memory_order_relaxed);

    QElapsedTimer sinceLastSignal;
    sinceLastSignal.start();
    bool first = true;

    OperationContext ctx;
    ctx.cancel = &cancel_;
    ctx.conflict = request.conflict;
    ctx.onProgress = [&](const Progress& p) {
        const bool complete = p.itemsDone >= p.itemsTotal && p.bytesDone >= p.bytesTotal;
        if (!first && !complete && sinceLastSignal.elapsed() < kProgressIntervalMs) return;
        first = false;
        sinceLastSignal.restart();
        emit progress(p.bytesDone, p.bytesTotal, static_cast<int>(p.itemsDone),
                      static_cast<int>(p.itemsTotal), toQString(p.current.filename()));
    };

    OperationReport report;
    switch (request.kind) {
    case OperationRequest::Kind::Copy:
        report = operations_->copy(request.sources, request.destination, ctx);
        break;
    case OperationRequest::Kind::Move:
        report = operations_->move(request.sources, request.destination, ctx);
        break;
    case OperationRequest::Kind::Trash:
        report = trash_->moveToTrash(request.sources, ctx);
        break;
    case OperationRequest::Kind::Delete:
        report = operations_->remove(request.sources, ctx);
        break;
    }
    emit finished(request, report);
}

} // namespace fm
