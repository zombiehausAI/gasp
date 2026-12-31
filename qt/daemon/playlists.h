#pragma once
#include "library.h"

#include <QObject>
#include <QStringList>

namespace gasp {

// The saved playlists in <data>/playlists, in the .m3u, .m3u8 and .json forms 1.x reads and
// writes. Clients name a playlist by its file name only; no path is ever accepted.
class Playlists : public QObject {
    Q_OBJECT
public:
    Playlists(const QString &dataDir, const Library &library, QObject *parent = nullptr);

    QStringList names() const; // newest first
    // Entries whose files are gone are left out; an error if none remain.
    bool load(const QString &name, QList<Track> *tracks, QString *error) const;
    // `name` without an extension becomes .m3u8.
    bool save(const QString &name, const QList<Track> &tracks, bool overwrite, QString *error);
    bool rename(const QString &name, const QString &to, QString *error); // keeps the extension
    bool duplicate(const QString &name, QString *error);
    bool remove(const QString &name, QString *error);
signals:
    void changed();
private:
    QString path(const QString &name, QString *error) const; // empty if the name is not acceptable
    QString dir_;
    const Library &library_;
};

} // namespace gasp
