#pragma once
#include "track.h"

#include <QJsonObject>
#include <QList>
#include <QStringList>
#include <QThread>

#include <atomic>

struct sqlite3;

namespace gasp {

// The music folders and their track index. The database is the one 1.x uses; a trigram
// full-text index is added beside its table and kept current by triggers. Scans run on their
// own thread with their own connection.
class Library : public QObject {
    Q_OBJECT
public:
    explicit Library(const QString &dataDir, QObject *parent = nullptr);
    ~Library() override;

    bool open(QString *error);

    QStringList folders() const { return folders_; }
    bool addFolder(const QString &path, QString *error); // and scans it
    bool removeFolder(const QString &path, QString *error);
    void scanAll();
    void cancelScan();
    QJsonObject status() const;

    // Matching tracks, `total` of them in all; `folder` (optional) includes its subfolders.
    QList<Track> query(const QString &search, const QString &folder, const QString &sort, int offset, int limit,
                       int *total = nullptr) const;
    QList<Track> byIds(const QStringList &ids) const;
signals:
    void changed(); // folders, contents or scan progress
private:
    void scanNext();
    void scan(const QString &folder); // on the scan thread
    bool saveFolders(const QStringList &folders, QString *error);
    QString dbPath_;
    QString foldersPath_;
    sqlite3 *db_ = nullptr;
    QStringList folders_;
    QStringList pending_;
    QThread *thread_ = nullptr;
    QString scanning_;
    std::atomic<bool> cancel_ = false;
    std::atomic<int> scanned_ = 0;
    std::atomic<int> found_ = 0;
    int count_ = 0;
};

} // namespace gasp
