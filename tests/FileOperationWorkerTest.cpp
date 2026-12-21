#include "FileOperationWorker.hpp"

#include "QtPrinters.hpp"
#include "TempDir.hpp"
#include "operations/FileOperations.hpp"
#include "operations/Trash.hpp"

#include <gtest/gtest.h>

#include <QSignalSpy>
#include <QThread>

#include <memory>
#include <string>

namespace fs = std::filesystem;
using fm::FileOperationWorker;
using fm::OperationRequest;
using fm::test::TempDir;

namespace {

/// Runs a worker on its own thread, as the window does.
struct WorkerFixture {
    TempDir tmp;
    QThread thread;
    FileOperationWorker* worker;

    WorkerFixture() {
        worker = new FileOperationWorker(std::make_shared<fm::FileOperations>(),
                                         std::make_shared<fm::Trash>(tmp / "Trash"));
        worker->moveToThread(&thread);
        QObject::connect(&thread, &QThread::finished, worker, &QObject::deleteLater);
        thread.start();
    }
    ~WorkerFixture() {
        thread.quit();
        thread.wait();
    }

    fm::OperationReport run(const OperationRequest& request) {
        QSignalSpy finished(worker, &FileOperationWorker::finished);
        QMetaObject::invokeMethod(worker, "run", Qt::QueuedConnection,
                                  Q_ARG(fm::OperationRequest, request));
        EXPECT_TRUE(finished.wait(10000));
        if (finished.isEmpty()) return {};
        return finished.first().at(1).value<fm::OperationReport>();
    }
};

} // namespace

TEST(FileOperationWorkerTest, CopiesOffTheCallingThread) {
    WorkerFixture f;
    f.tmp.writeFile("src/a.txt", "payload");
    f.tmp.mkdir("dst");

    const auto report = f.run({OperationRequest::Kind::Copy, {f.tmp / "src/a.txt"}, f.tmp / "dst",
                               fm::ConflictPolicy::Fail});
    EXPECT_TRUE(report.ok());
    EXPECT_EQ(report.succeeded, 1u);
    EXPECT_EQ(TempDir::readFile(f.tmp / "dst/a.txt"), "payload");
}

TEST(FileOperationWorkerTest, MovesAndDeletes) {
    WorkerFixture f;
    f.tmp.writeFile("src/a.txt", "payload");
    f.tmp.mkdir("dst");

    EXPECT_TRUE(f.run({OperationRequest::Kind::Move, {f.tmp / "src/a.txt"}, f.tmp / "dst",
                       fm::ConflictPolicy::Fail})
                    .ok());
    EXPECT_FALSE(fs::exists(f.tmp / "src/a.txt"));
    EXPECT_TRUE(fs::exists(f.tmp / "dst/a.txt"));

    EXPECT_TRUE(f.run({OperationRequest::Kind::Delete, {f.tmp / "dst/a.txt"}, {},
                       fm::ConflictPolicy::Fail})
                    .ok());
    EXPECT_FALSE(fs::exists(f.tmp / "dst/a.txt"));
}

TEST(FileOperationWorkerTest, TrashesIntoTheInjectedTrash) {
    WorkerFixture f;
    const auto file = f.tmp.writeFile("work/old.txt", "bye");

    const auto report =
        f.run({OperationRequest::Kind::Trash, {file}, {}, fm::ConflictPolicy::Fail});
    EXPECT_TRUE(report.ok());
    EXPECT_FALSE(fs::exists(file));
    EXPECT_EQ(TempDir::readFile(f.tmp / "Trash/files/old.txt"), "bye");
}

TEST(FileOperationWorkerTest, ReportsErrorsInTheReport) {
    WorkerFixture f;
    f.tmp.mkdir("dst");
    const auto report = f.run({OperationRequest::Kind::Copy, {f.tmp / "ghost"}, f.tmp / "dst",
                               fm::ConflictPolicy::Fail});
    ASSERT_EQ(report.errors.size(), 1u);
    EXPECT_EQ(report.errors[0].code, fm::ErrorCode::NotFound);
}

TEST(FileOperationWorkerTest, EmitsFinalProgress) {
    WorkerFixture f;
    f.tmp.writeFile("src/big", std::string(3 * 1024 * 1024, 'x'));
    f.tmp.mkdir("dst");

    QSignalSpy progress(f.worker, &FileOperationWorker::progress);
    f.run({OperationRequest::Kind::Copy, {f.tmp / "src/big"}, f.tmp / "dst",
           fm::ConflictPolicy::Fail});
    ASSERT_FALSE(progress.isEmpty());
    const auto last = progress.last();
    EXPECT_EQ(last.at(0).toULongLong(), 3ull * 1024 * 1024);
    EXPECT_EQ(last.at(1).toULongLong(), 3ull * 1024 * 1024);
    EXPECT_EQ(last.at(2).toInt(), 1);
    EXPECT_EQ(last.at(3).toInt(), 1);
}

TEST(FileOperationWorkerTest, CancelStopsARunningCopy) {
    WorkerFixture f;
    f.tmp.writeFile("src/big", std::string(8 * 1024 * 1024, 'x'));
    f.tmp.mkdir("dst");

    // Cancel from inside the worker thread as soon as the first chunk is
    // reported, which makes the test deterministic.
    QObject::connect(f.worker, &FileOperationWorker::progress, f.worker,
                     [&] { f.worker->cancel(); }, Qt::DirectConnection);

    const auto report = f.run({OperationRequest::Kind::Copy, {f.tmp / "src/big"}, f.tmp / "dst",
                               fm::ConflictPolicy::Fail});
    EXPECT_TRUE(report.cancelled);
    EXPECT_TRUE(fs::is_empty(f.tmp / "dst"));
}

TEST(FileOperationWorkerTest, CancelDoesNotLeakIntoTheNextRequest) {
    WorkerFixture f;
    f.tmp.writeFile("src/a", "a");
    f.tmp.mkdir("dst");
    f.worker->cancel();

    const auto report = f.run({OperationRequest::Kind::Copy, {f.tmp / "src/a"}, f.tmp / "dst",
                               fm::ConflictPolicy::Fail});
    EXPECT_TRUE(report.ok()) << "a cancel issued while idle must not cancel later work";
}
