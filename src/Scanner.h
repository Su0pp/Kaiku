#pragma once

#include <QObject>
#include <QStringList>

#include <atomic>

// Walks the library folders and brings the database in sync with the disk.
// Lives on its own thread (see Library); everything it does happens inside the
// scan() slot, with its own database connection.
//
// A scan is incremental: only files whose mtime or size changed are re-read.
// Rows are removed when their file is gone, or when they are no longer under
// any configured folder. Rows below a folder that is currently missing (an
// unmounted drive, say) are left alone.
class Scanner : public QObject
{
    Q_OBJECT
public:
    explicit Scanner(const QString &dbPath, QObject *parent = nullptr);

    // Thread-safe; makes a running scan stop at the next file.
    void cancel() { m_cancel = true; }

public slots:
    void scan(const QStringList &folders);

signals:
    // total == 0 means "still looking for files".
    void progress(int done, int total);
    void finished(int added, int updated, int removed, bool cancelled);

private:
    QString m_dbPath;
    std::atomic<bool> m_cancel{false};
};
