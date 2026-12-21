#include "PropertiesDialog.hpp"

#include "QtPath.hpp"
#include "core/FileMetadata.hpp"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <chrono>

namespace fs = std::filesystem;

namespace fm {

namespace {

QString formatTime(std::chrono::system_clock::time_point time) {
    const auto seconds =
        std::chrono::duration_cast<std::chrono::seconds>(time.time_since_epoch()).count();
    return QLocale().toString(QDateTime::fromSecsSinceEpoch(seconds), QLocale::LongFormat);
}

QString formatBytes(quint64 bytes) {
    return QStringLiteral("%1 (%2 bytes)")
        .arg(QString::fromStdString(FileMetadata::formatSize(bytes)))
        .arg(bytes);
}

} // namespace

PropertiesDialog::PropertiesDialog(std::vector<fs::path> paths, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Properties"));
    setMinimumWidth(420);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 20, 20, 16);
    form_ = new QFormLayout;
    form_->setLabelAlignment(Qt::AlignRight);
    form_->setHorizontalSpacing(16);
    form_->setVerticalSpacing(8);
    layout->addLayout(form_);
    layout->addStretch(1);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(&watcher_, &QFutureWatcher<SizeResult>::finished, this, [this] {
        const SizeResult result = watcher_.result();
        if (!result.complete) return; // cancelled
        setValue(tr("Size"), formatBytes(result.bytes));
        emit sizeComputed();
    });

    if (paths.size() == 1) {
        showSingle(paths.front());
    } else {
        showSeveral(paths);
    }
}

PropertiesDialog::~PropertiesDialog() {
    // The task checks the flag for every entry it visits, so this returns
    // promptly; waiting guarantees it never outlives the dialog's state.
    cancel_->store(true);
    watcher_.waitForFinished();
}

QString PropertiesDialog::value(const QString& field) const {
    const QLabel* label = values_.value(field, nullptr);
    return label != nullptr ? label->text() : QString();
}

void PropertiesDialog::addRow(const QString& field, const QString& value) {
    auto* name = new QLabel(field + QLatin1Char(':'), this);
    name->setProperty("role", "muted");
    auto* text = new QLabel(value, this);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    text->setWordWrap(true);
    text->setTextFormat(Qt::PlainText); // file names are data, never markup
    form_->addRow(name, text);
    values_.insert(field, text);
}

void PropertiesDialog::setValue(const QString& field, const QString& value) {
    if (QLabel* label = values_.value(field, nullptr)) label->setText(value);
}

void PropertiesDialog::showSingle(const fs::path& path) {
    const auto read = FileMetadata::read(path);
    if (!read.ok()) {
        addRow(tr("Name"), toQString(path.filename()));
        addRow(tr("Location"), toQString(path.parent_path()));
        addRow(tr("Error"), QString::fromStdString(read.error().message));
        return;
    }
    const FileProperties& p = read.value();
    setWindowTitle(tr("%1 — Properties").arg(QString::fromStdString(p.name)));

    addRow(tr("Name"), toQString(fs::path(p.name)));
    addRow(tr("Location"), toQString(p.path.parent_path()));
    addRow(tr("Type"), QString::fromStdString(p.typeDescription));
    if (p.isSymlink) addRow(tr("Link target"), toQString(p.symlinkTarget));

    const bool realDirectory = p.type == FileType::Directory && !p.isSymlink;
    addRow(tr("Size"), realDirectory ? tr("Calculating…") : formatBytes(p.size));

    addRow(tr("Modified"), formatTime(p.modified));
    addRow(tr("Accessed"), formatTime(p.accessed));
    if (p.created) addRow(tr("Created"), formatTime(*p.created));
    addRow(tr("Permissions"), QStringLiteral("%1 (%2)")
                                  .arg(QString::fromStdString(p.permissions))
                                  .arg(p.mode, 0, 8));
    addRow(tr("Owner"), QString::fromStdString(p.owner));
    addRow(tr("Group"), QString::fromStdString(p.group));

    if (realDirectory) computeSize({p.path});
}

void PropertiesDialog::showSeveral(const std::vector<fs::path>& paths) {
    addRow(tr("Name"), tr("%1 items").arg(paths.size()));
    if (!paths.empty()) addRow(tr("Location"), toQString(paths.front().parent_path()));
    addRow(tr("Size"), tr("Calculating…"));
    computeSize(paths);
}

void PropertiesDialog::computeSize(std::vector<fs::path> paths) {
    // The task owns copies of everything it touches: the paths and a shared
    // handle on the cancellation flag. It never refers to the dialog.
    watcher_.setFuture(QtConcurrent::run([paths = std::move(paths), cancel = cancel_] {
        SizeResult result;
        for (const fs::path& path : paths) {
            const auto props = FileMetadata::read(path);
            if (!props.ok()) continue;
            if (props.value().type == FileType::Directory && !props.value().isSymlink) {
                const auto size = FileMetadata::directorySize(path, cancel.get());
                if (!size.ok()) {
                    if (size.error().code == ErrorCode::Cancelled) return result;
                    continue;
                }
                result.bytes += size.value();
            } else {
                result.bytes += props.value().size;
            }
        }
        result.complete = !cancel->load();
        return result;
    }));
}

} // namespace fm
