#include "library.h"
#include "store.h"

#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUuid>
#include <QVariant>

#include <sqlite3.h>
#include <sys/stat.h>

namespace gasp {

namespace {

// One prepared statement; values are always bound, never spliced into the SQL.
class Statement {
public:
    Statement(sqlite3 *db, const QString &sql, const QVariantList &values = {}) : db_(db) {
        const QByteArray utf8 = sql.toUtf8();
        if (sqlite3_prepare_v2(db, utf8.constData(), -1, &statement_, nullptr) != SQLITE_OK)
            qWarning() << "database:" << sqlite3_errmsg(db);
        bind(values);
    }
    ~Statement() { sqlite3_finalize(statement_); }
    Statement(const Statement &) = delete;

    void bind(const QVariantList &values) {
        sqlite3_reset(statement_);
        for (int i = 0; i < values.size(); ++i) {
            const QVariant &value = values[i];
            if (value.typeId() == QMetaType::QString) {
                const QByteArray text = value.toString().toUtf8();
                sqlite3_bind_text(statement_, i + 1, text.constData(), int(text.size()), SQLITE_TRANSIENT);
            } else {
                sqlite3_bind_int64(statement_, i + 1, value.toLongLong());
            }
        }
    }
    bool next() {
        const int result = sqlite3_step(statement_);
        if (result != SQLITE_ROW && result != SQLITE_DONE)
            qWarning() << "database:" << sqlite3_errmsg(db_);
        return result == SQLITE_ROW;
    }
    void run(const QVariantList &values) {
        bind(values);
        next();
    }
    QString text(int column) const {
        return QString::fromUtf8(reinterpret_cast<const char *>(sqlite3_column_text(statement_, column)));
    }
    qint64 number(int column) const { return sqlite3_column_int64(statement_, column); }

private:
    sqlite3 *db_;
    sqlite3_stmt *statement_ = nullptr;
};

bool execute(sqlite3 *db, const char *sql) {
    if (sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK)
        return true;
    qWarning() << "database:" << sqlite3_errmsg(db);
    return false;
}

sqlite3 *connectTo(const QString &path) {
    sqlite3 *db = nullptr;
    if (sqlite3_open(path.toUtf8().constData(), &db) != SQLITE_OK) {
        sqlite3_close(db);
        return nullptr;
    }
    sqlite3_busy_timeout(db, 30000);
    execute(db, "PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;");
    return db;
}

// Everything inside a folder, as an index range: "Music" must not match "Music2".
QString inFolder(const QString &folder, QVariantList *values) {
    const QString base = folder.endsWith('/') ? folder.chopped(1) : folder;
    *values << (base.isEmpty() ? QStringLiteral("/") : base) << base + '/' << base + '0'; // '0' follows '/'
    return QStringLiteral("(directory_path = ? OR (directory_path >= ? AND directory_path < ?))");
}

const char *const kColumns = "id, file_path, title, artist, album, duration_ms";

Track row(const Statement &s) {
    return {s.text(0), s.text(1), s.text(2), s.text(3), s.text(4), s.number(5)};
}

} // namespace

Library::Library(const QString &dataDir, QObject *parent)
    : QObject(parent), dbPath_(dataDir + "/library.db"), foldersPath_(dataDir + "/music_folders.json") {}

Library::~Library() {
    pending_.clear();
    cancel_ = true;
    if (thread_) {
        thread_->wait();
        delete thread_;
    }
    sqlite3_close(db_);
}

bool Library::open(QString *error) {
    db_ = connectTo(dbPath_);
    const bool indexed = db_ && Statement(db_, "SELECT 1 FROM sqlite_master WHERE name = 'tracks_fts'").next();
    const bool ok = db_
        && execute(db_,
                   "CREATE TABLE IF NOT EXISTS tracks (id TEXT PRIMARY KEY, file_path TEXT NOT NULL UNIQUE,"
                   " directory_path TEXT NOT NULL, file_name TEXT NOT NULL, title TEXT NOT NULL,"
                   " artist TEXT NOT NULL, album TEXT, duration_ms INTEGER NOT NULL, format TEXT NOT NULL,"
                   " file_size INTEGER NOT NULL, last_modified_ticks INTEGER NOT NULL, indexed_at_utc TEXT NOT NULL);"
                   "CREATE INDEX IF NOT EXISTS idx_tracks_directory ON tracks(directory_path);"
                   "CREATE INDEX IF NOT EXISTS idx_tracks_title_nocase ON tracks(title COLLATE NOCASE);"
                   "CREATE INDEX IF NOT EXISTS idx_tracks_artist_nocase ON tracks(artist COLLATE NOCASE, title COLLATE NOCASE);"
                   "CREATE VIRTUAL TABLE IF NOT EXISTS tracks_fts USING fts5(title, artist, album, file_name,"
                   " content='tracks', content_rowid='rowid', tokenize='trigram');"
                   "CREATE TRIGGER IF NOT EXISTS tracks_fts_insert AFTER INSERT ON tracks BEGIN"
                   " INSERT INTO tracks_fts(rowid, title, artist, album, file_name)"
                   " VALUES (new.rowid, new.title, new.artist, new.album, new.file_name); END;"
                   "CREATE TRIGGER IF NOT EXISTS tracks_fts_delete AFTER DELETE ON tracks BEGIN"
                   " INSERT INTO tracks_fts(tracks_fts, rowid, title, artist, album, file_name)"
                   " VALUES ('delete', old.rowid, old.title, old.artist, old.album, old.file_name); END;"
                   "CREATE TRIGGER IF NOT EXISTS tracks_fts_update AFTER UPDATE ON tracks BEGIN"
                   " INSERT INTO tracks_fts(tracks_fts, rowid, title, artist, album, file_name)"
                   " VALUES ('delete', old.rowid, old.title, old.artist, old.album, old.file_name);"
                   " INSERT INTO tracks_fts(rowid, title, artist, album, file_name)"
                   " VALUES (new.rowid, new.title, new.artist, new.album, new.file_name); END;")
        && (indexed || execute(db_, "INSERT INTO tracks_fts(tracks_fts) VALUES ('rebuild')"));
    if (!ok) {
        *error = QStringLiteral("could not open ") + dbPath_;
        return false;
    }
    QFile file(foldersPath_);
    if (file.open(QIODevice::ReadOnly))
        folders_ = QJsonDocument::fromJson(file.readAll()).toVariant().toStringList();
    Statement count(db_, "SELECT COUNT(*) FROM tracks");
    count_ = count.next() ? int(count.number(0)) : 0;
    return true;
}

bool Library::saveFolders(const QStringList &folders, QString *error) {
    if (!writeJsonFile(foldersPath_, QJsonDocument(QJsonArray::fromStringList(folders)))) {
        *error = QStringLiteral("could not save music_folders.json");
        return false;
    }
    folders_ = folders;
    return true;
}

bool Library::addFolder(const QString &path, QString *error) {
    const QString clean = QDir::cleanPath(path);
    if (!QDir::isAbsolutePath(clean) || !QDir(clean).exists()) {
        *error = QStringLiteral("no such folder on the daemon's machine");
        return false;
    }
    if (!folders_.contains(clean) && !saveFolders(folders_ + QStringList{clean}, error))
        return false;
    pending_ << clean;
    scanNext();
    emit changed();
    return true;
}

bool Library::removeFolder(const QString &path, QString *error) {
    if (!folders_.contains(path)) {
        *error = QStringLiteral("that folder is not in the library");
        return false;
    }
    if (thread_) {
        *error = QStringLiteral("wait for the scan to finish, or cancel it");
        return false;
    }
    QStringList next = folders_;
    next.removeAll(path);
    if (!saveFolders(next, error))
        return false;
    // Keep tracks that another listed folder also covers.
    QVariantList values;
    QString sql = "DELETE FROM tracks WHERE " + inFolder(path, &values);
    for (const QString &other : std::as_const(folders_))
        sql += " AND NOT " + inFolder(other, &values);
    Statement(db_, sql, values).next();
    Statement count(db_, "SELECT COUNT(*) FROM tracks");
    count_ = count.next() ? int(count.number(0)) : 0;
    emit changed();
    return true;
}

void Library::scanAll() {
    for (const QString &folder : std::as_const(folders_))
        if (!pending_.contains(folder))
            pending_ << folder;
    scanNext();
    emit changed();
}

void Library::cancelScan() {
    pending_.clear();
    cancel_ = true;
}

void Library::scanNext() {
    if (thread_ || pending_.isEmpty())
        return;
    scanning_ = pending_.takeFirst();
    cancel_ = false;
    scanned_ = found_ = 0;
    thread_ = QThread::create([this, folder = scanning_] { scan(folder); });
    connect(thread_, &QThread::finished, this, [this] {
        thread_->deleteLater();
        thread_ = nullptr;
        scanning_.clear();
        Statement count(db_, "SELECT COUNT(*) FROM tracks");
        count_ = count.next() ? int(count.number(0)) : 0;
        scanNext();
        emit changed();
    });
    thread_->start(QThread::LowPriority); // never starve the audio
}

void Library::scan(const QString &folder) {
    static const QStringList kFilters{"*.mp3", "*.wav", "*.m4a", "*.aac", "*.flac", "*.wma", "*.aiff", "*.ogg"};
    sqlite3 *db = connectTo(dbPath_);
    if (!db || !QDir(folder).exists()) { // an unmounted drive keeps its tracks
        sqlite3_close(db);
        return;
    }
    QStringList files;
    QDirIterator it(folder, kFilters, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext() && !cancel_)
        files << it.next();
    found_ = int(files.size());

    // What is indexed now, to skip unchanged files and to drop vanished ones.
    QHash<QString, QPair<qint64, qint64>> known;
    {
        QVariantList values;
        const QString where = inFolder(folder, &values);
        Statement s(db, "SELECT file_path, last_modified_ticks, file_size FROM tracks WHERE " + where, values);
        while (s.next())
            known.insert(s.text(0), {s.number(1), s.number(2)});
    }
    {
        Statement upsert(db,
            "INSERT INTO tracks (id, file_path, directory_path, file_name, title, artist, album, duration_ms,"
            " format, file_size, last_modified_ticks, indexed_at_utc) VALUES (?,?,?,?,?,?,?,?,?,?,?,?)"
            " ON CONFLICT(file_path) DO UPDATE SET directory_path=excluded.directory_path,"
            " file_name=excluded.file_name, title=excluded.title, artist=excluded.artist, album=excluded.album,"
            " duration_ms=excluded.duration_ms, format=excluded.format, file_size=excluded.file_size,"
            " last_modified_ticks=excluded.last_modified_ticks, indexed_at_utc=excluded.indexed_at_utc");
        int pending = 0;
        QElapsedTimer sinceReport;
        sinceReport.start();
        for (const QString &path : std::as_const(files)) {
            if (cancel_)
                break;
            ++scanned_;
            struct stat info{};
            if (::stat(QFile::encodeName(path).constData(), &info) == 0) {
                // .NET ticks, so 1.x sees these rows as unchanged too.
                const qint64 ticks = 621355968000000000LL + qint64(info.st_mtim.tv_sec) * 10000000 + info.st_mtim.tv_nsec / 100;
                const auto old = known.constFind(path);
                if (old == known.constEnd() || old->first != ticks || old->second != info.st_size) {
                    const Track track = readTags(path);
                    const QFileInfo file(path);
                    if (pending == 0)
                        execute(db, "BEGIN IMMEDIATE");
                    upsert.run({QUuid::createUuid().toString(QUuid::WithoutBraces), path, file.path(), file.fileName(),
                                track.title, track.artist, track.album, track.durationMs, file.suffix().toUpper(),
                                qint64(info.st_size), ticks, QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)});
                    if (++pending == 200) {
                        execute(db, "COMMIT");
                        pending = 0;
                    }
                }
                known.remove(path);
            }
            if (sinceReport.elapsed() > 200) {
                sinceReport.restart();
                QMetaObject::invokeMethod(this, &Library::changed, Qt::QueuedConnection);
            }
        }
        if (pending)
            execute(db, "COMMIT");
    }
    if (!cancel_ && !known.isEmpty()) {
        execute(db, "BEGIN IMMEDIATE");
        {
            Statement drop(db, "DELETE FROM tracks WHERE file_path = ?");
            for (auto gone = known.constBegin(); gone != known.constEnd(); ++gone)
                if (!QFile::exists(gone.key()))
                    drop.run({gone.key()});
        }
        execute(db, "COMMIT");
    }
    sqlite3_close(db);
}

QJsonObject Library::status() const {
    return {{"folders", QJsonArray::fromStringList(folders_)},
            {"tracks", count_},
            {"scanning", scanning_},
            {"scanned", scanned_.load()},
            {"found", found_.load()}};
}

QList<Track> Library::query(const QString &search, const QString &folder, const QString &sort, int offset,
                            int limit, int *total) const {
    QStringList conditions;
    QVariantList values;
    const QString term = search.trimmed();
    if (term.size() >= 3) { // the trigram index needs three characters
        conditions << "rowid IN (SELECT rowid FROM tracks_fts WHERE tracks_fts MATCH ?)";
        values << '"' + QString(term).replace('"', "\"\"") + '"';
    } else if (!term.isEmpty()) {
        QString pattern = term;
        pattern.replace('\\', "\\\\").replace('%', "\\%").replace('_', "\\_");
        pattern = '%' + pattern + '%';
        conditions << "(title LIKE ? ESCAPE '\\' OR artist LIKE ? ESCAPE '\\' OR album LIKE ? ESCAPE '\\'"
                      " OR file_name LIKE ? ESCAPE '\\')";
        values << pattern << pattern << pattern << pattern;
    }
    if (!folder.isEmpty())
        conditions << inFolder(folder, &values);
    const QString where = conditions.isEmpty() ? QString() : " WHERE " + conditions.join(" AND ");
    if (total) {
        Statement count(db_, "SELECT COUNT(*) FROM tracks" + where, values);
        *total = count.next() ? int(count.number(0)) : 0;
    }
    const QString order = sort == "artist" ? "artist COLLATE NOCASE, title COLLATE NOCASE"
                          : sort == "duration" ? "duration_ms, title COLLATE NOCASE"
                                               : "title COLLATE NOCASE";
    Statement s(db_, QString("SELECT %1 FROM tracks%2 ORDER BY %3 LIMIT ? OFFSET ?").arg(kColumns, where, order),
                values + QVariantList{limit, offset});
    QList<Track> out;
    while (s.next())
        out.append(row(s));
    return out;
}

QList<Track> Library::byIds(const QStringList &ids) const {
    Statement s(db_, QString("SELECT %1 FROM tracks WHERE id = ?").arg(kColumns));
    QList<Track> out;
    for (const QString &id : ids) {
        s.bind({id});
        if (s.next())
            out.append(row(s));
    }
    return out;
}

} // namespace gasp
