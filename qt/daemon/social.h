#pragma once
#include "store.h"

#include <QElapsedTimer>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QTimer>

namespace gasp {

// What listeners take part in: chat, song requests, reactions and the list of songs played.
// Each station has its own, except reaction counts, which follow the song. Everything a listener
// sends is treated as hostile: it is cleaned, bounded and rate limited here.
class Social : public QObject {
    Q_OBJECT
public:
    enum Kind { Chat, Requests, History, Polls };
    static constexpr int kMaxMessages = 100;
    static constexpr int kMaxRequests = 100;
    static constexpr int kMaxHistory = 100;

    // The reply to a listener: an HTTP status and a body.
    struct Reply {
        int status = 200;
        QJsonObject body;
    };

    Social(Profile &profile, QString dataDir, QObject *parent = nullptr);
    ~Social() override;

    // The station's song, or empty strings when nothing is playing on air. Starting a song adds
    // it to the history and shows its reaction counts.
    void nowPlaying(const QString &station, const QString &title, const QString &artist, const QString &album);
    void forget(const QString &station);

    // Listener side. `client` identifies the sender's machine.
    Reply postChat(const QString &station, bool enabled, const QByteArray &client, const QJsonObject &body);
    Reply postRequest(const QString &station, bool enabled, const QByteArray &client, const QJsonObject &body);
    Reply react(const QString &station, const QByteArray &client, const QJsonObject &body);
    // One vote per listener. The page does not say which station, so the poll's id does.
    Reply vote(const QByteArray &client, const QJsonObject &body);
    QJsonObject pollEvent(const QString &station) const; // "poll_update", or "poll_ended"
    QJsonObject chatFor(const QString &station, bool enabled, const QByteArray &client) const;
    QJsonObject reactionsFor(const QString &station, const QByteArray &client) const;
    QJsonObject reactionCounts(const QString &station) const;
    QJsonArray history(const QString &station, int limit) const;
    QJsonArray requests(const QString &station) const;
    QJsonArray messages(const QString &station) const; // without sender identities

    // Host side.
    QJsonObject manage(const QString &station, Kind kind) const;
    bool chatAction(const QString &station, const QJsonObject &body, QString *error);
    bool requestAction(const QString &station, const QJsonObject &body, QString *error);
    bool historyAction(const QString &station, const QJsonObject &body, QString *error);
    bool pollAction(const QString &station, const QJsonObject &body, QString *error); // {start: {question, options}} or {end}
    // A station's chat was switched on or off.
    void announceChat(const QString &station, bool enabled);
    void requestsSwitched(const QString &station);
signals:
    // An event for the listener pages of one station, or of all of them if `station` is empty.
    void published(const QString &station, const QJsonObject &event);
    void changed(gasp::Social::Kind kind); // something the host sees did
private:
    struct Message {
        QString id, sender, text, color, time, client;
        bool host = false;
    };
    struct Song {
        QString id, title, artist, album, playedAt;
    };
    struct Wanted {
        QString id, query, dedication, status, time;
    };
    struct Poll {
        QString id, question; // no id: no poll is running
        QStringList options;
        QList<int> votes;
        QSet<QByteArray> voters;
    };
    QJsonObject pollJson(const Poll &poll) const;
    struct Room {
        Poll poll;
        QList<Message> chat;
        QList<Song> played; // newest first
        QList<Wanted> wanted;
        QHash<QString, QByteArray> nicknames; // lower case -> the client using it
        QString song;                         // key of the song on air
    };
    // Whether `client` may do something of this kind now: `burst` at once, then one per `every` ms.
    bool allow(const QByteArray &client, char kind, int burst, qint64 every);
    bool banned(const QByteArray &client) const;
    QStringList blacklist() const;
    QString hostName() const;
    QString songKey(const QString &station) const;
    QJsonObject counts(const QString &key) const;
    static QJsonObject publicMessage(const Message &message);
    void post(const QString &station, Message message);
    void save();
    Profile &profile_;
    QString path_;
    QJsonObject reactions_; // song key -> counts and votes, as 1.x writes song_reactions.json
    bool dirty_ = false;
    QTimer saver_;
    QHash<QString, Room> rooms_;
    struct Bucket {
        double tokens;
        qint64 at;
    };
    QHash<QByteArray, Bucket> buckets_;
    QElapsedTimer clock_;
};

} // namespace gasp
