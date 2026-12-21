#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QHash>
#include <QString>

#include <atomic>
#include <filesystem>
#include <memory>
#include <vector>

class QFormLayout;
class QLabel;

namespace fm {

/// Shows the properties of one item, or a summary of several. Folder sizes
/// are computed on a pool thread so that opening the dialog is instant even
/// for huge trees; closing it cancels the computation.
class PropertiesDialog : public QDialog {
    Q_OBJECT

public:
    explicit PropertiesDialog(std::vector<std::filesystem::path> paths, QWidget* parent = nullptr);
    ~PropertiesDialog() override;

    /// The text shown for a field ("Name", "Size", ...); empty when the
    /// field is not shown.
    QString value(const QString& field) const;

signals:
    /// Emitted once a size computed in the background has been displayed.
    void sizeComputed();

private:
    struct SizeResult {
        quint64 bytes = 0;
        bool complete = false;
    };

    void addRow(const QString& field, const QString& value);
    void setValue(const QString& field, const QString& value);
    void showSingle(const std::filesystem::path& path);
    void showSeveral(const std::vector<std::filesystem::path>& paths);
    void computeSize(std::vector<std::filesystem::path> paths);

    QFormLayout* form_ = nullptr;
    QHash<QString, QLabel*> values_;
    std::shared_ptr<std::atomic<bool>> cancel_ = std::make_shared<std::atomic<bool>>(false);
    QFutureWatcher<SizeResult> watcher_;
};

} // namespace fm
