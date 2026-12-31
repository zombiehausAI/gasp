#include "social.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>

namespace gasp {

namespace {

constexpr int kMaxNicknames = 5000;
constexpr int kMaxSongs = 5000;
constexpr int kMaxVotes = 10000; // per song
constexpr int kMaxBans = 500;
constexpr int kMaxBuckets = 10000;
constexpr int kMaxOptions = 6;
constexpr const char *kReactions[] = {"thumbs_up", "thumbs_down", "heart"};
constexpr const char *kCounters[] = {"ThumbsUp", "ThumbsDown", "Heart"};

QString newId() { return QUuid::createUuid().toString(QUuid::Id128); }

QString now() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs); }

// One line of printable text of at most `max` characters. Control characters and the ones that
// reorder or hide text are dropped.
QString clean(const QJsonValue &value, int max) {
    QString out;
    const QString in = value.toString().left(max * 4);
    for (const char32_t c : in.toStdU32String()) {
        if (QChar::isSpace(c)) {
            out += u' ';
            continue;
        }
        const QChar::Category category = QChar::category(c);
        const bool joiner = c == 0x200D; // inside emoji
        if (category == QChar::Other_Control || category == QChar::Other_Surrogate || category == QChar::Other_NotAssigned
            || (category == QChar::Other_Format && !joiner))
            continue;
        out += QString::fromUcs4(&c, 1);
    }
    out = out.simplified();
    if (out.size() > max) {
        out.truncate(max);
        if (out.back().isHighSurrogate())
            out.chop(1);
    }
    return out;
}

QString emoticons(QString text) {
    static const QList<std::pair<QRegularExpression, QString>> rules = [] {
        const std::pair<const char *, const char *> source[] = {
            {":fire:", "🔥"},          {":(?:thumbsup|\\+1):", "👍"}, {":(?:thumbsdown|-1):", "👎"},
            {":(?:party|tada):", "🎉"}, {":(?:music|note):", "🎵"},    {":radio:", "📻"},
            {":rocket:", "🚀"},        {":100:", "💯"},               {":skull:", "💀"},
            {":star:", "⭐"},          {":eyes:", "👀"},              {":sparkles:", "✨"},
            {":clap:", "👏"},          {":wave:", "👋"},              {":heart:", "❤️"},
            {"</3", "💔"},             {"<3(?!\\d)", "❤️"},
            {"(?<!\\d)(?:[:=]-?[oO0])(?![a-zA-Z0-9])", "😮"},
            {"(?:(?<!\\d)(?:[:=]-?D|=D)|(?<![a-zA-Z0-9])[xX]-?D)(?![a-zA-Z0-9])", "😀"},
            {"[:=]-?[\\)\\]]", "😊"},  {";-?[\\)\\]]", "😉"},         {"[:=]-?[\\(\\[]|:'-?\\(", "😢"},
            {"(?<!\\d)(?:[:=]-?[pP])(?![a-zA-Z0-9])", "😛"},
            {"(?<![a-zA-Z0-9])(?:[:=]-?[/\\\\|])(?![a-zA-Z0-9])", "😐"},
            {"(?<![a-zA-Z0-9])(?:[B8]-?\\))(?![a-zA-Z0-9])", "😎"}};
        QList<std::pair<QRegularExpression, QString>> out;
        for (const auto &[pattern, replacement] : source) {
            out.append({QRegularExpression(QString::fromUtf8(pattern),
                                           pattern[0] == ':' && pattern[1] >= 'a' ? QRegularExpression::CaseInsensitiveOption
                                                                                  : QRegularExpression::NoPatternOption),
                        QString::fromUtf8(replacement)});
        }
        return out;
    }();
    for (const auto &[pattern, replacement] : rules)
        text.replace(pattern, replacement);
    return text;
}

QString colorFor(const QString &sender) {
    static const char *const colors[] = {"#00d2ff", "#38bdf8", "#34d399", "#10b981", "#f59e0b",
                                         "#fb923c", "#f43f5e", "#ec4899", "#a855f7", "#818cf8"};
    const QByteArray hash = QCryptographicHash::hash(sender.toUtf8(), QCryptographicHash::Sha256);
    return QLatin1String(colors[static_cast<uchar>(hash[0]) % std::size(colors)]);
}

QString normalizeSong(const QString &title, const QString &artist) {
    const QString t = title.trimmed();
    const QString a = artist.trimmed();
    if (t.isEmpty())
        return QStringLiteral("Default");
    return (a.isEmpty() ? t : a + " - " + t).left(400).toLower();
}

int indexOf(const auto &list, const QString &id) {
    for (int i = 0; i < list.size(); ++i)
        if (list[i].id == id)
            return i;
    return -1;
}

Social::Reply refuse(int status, const QString &error, QJsonObject more = {}) {
    more.insert("error", error);
    return {status, more};
}

} // namespace

Social::Social(Profile &profile, QString dataDir, QObject *parent)
    : QObject(parent), profile_(profile), path_(dataDir + "/song_reactions.json") {
    clock_.start();
    QFile file(path_);
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        if (doc.isObject())
            reactions_ = doc.object();
        else
            path_.clear(); // unreadable: leave it alone rather than overwrite it
    }
    // Votes are saved a few seconds after they arrive, however many arrive.
    saver_.setSingleShot(true);
    saver_.setInterval(3000);
    connect(&saver_, &QTimer::timeout, this, &Social::save);
}

Social::~Social() { save(); }

void Social::save() {
    if (!dirty_ || path_.isEmpty())
        return;
    QDir().mkpath(QFileInfo(path_).path());
    dirty_ = !writeJsonFile(path_, QJsonDocument(reactions_));
}

void Social::nowPlaying(const QString &station, const QString &title, const QString &artist, const QString &album) {
    Room &room = rooms_[station];
    const QString key = normalizeSong(title, artist);
    if (key == room.song)
        return;
    const bool first = room.song.isEmpty();
    room.song = key;
    if (!first || key != "Default")
        emit published(station, {{"type", "reaction_reset"}, {"counts", counts(key)}});
    // Stopping and starting the same song again does not list it twice.
    const bool repeat = !room.played.isEmpty() && normalizeSong(room.played.first().title, room.played.first().artist) == key;
    if (key != "Default" && !repeat) {
        room.played.prepend({newId(), title.left(300), artist.left(300), album.left(300), now()});
        if (room.played.size() > kMaxHistory)
            room.played.removeLast();
        emit published(station, {{"type", "history_update"}, {"history", history(station, profile_.number("SongHistoryLimit", 10))}});
    }
    emit changed(History);
}

void Social::forget(const QString &station) { rooms_.remove(station); }

bool Social::allow(const QByteArray &client, char kind, int burst, qint64 every) {
    const qint64 at = clock_.elapsed();
    if (buckets_.size() >= kMaxBuckets)
        buckets_.clear(); // bounded memory; at worst a flood from many addresses restarts its budget
    const QByteArray key = client + kind;
    auto it = buckets_.find(key);
    if (it == buckets_.end())
        it = buckets_.insert(key, {double(burst), at});
    it->tokens = std::min<double>(burst, it->tokens + double(at - it->at) / double(every));
    it->at = at;
    if (it->tokens < 1)
        return false;
    it->tokens -= 1;
    return true;
}

bool Social::banned(const QByteArray &client) const {
    const QString id = QString::fromLatin1(client);
    for (const auto &entry : profile_.value("BannedUsers").toArray())
        if (entry.toObject().value("UserId").toString().compare(id, Qt::CaseInsensitive) == 0)
            return true;
    return false;
}

QStringList Social::blacklist() const { return profile_.value("NicknameBlacklist").toVariant().toStringList(); }

QString Social::hostName() const { return profile_.text("HostName", "Gasp DJ"); }

QString Social::songKey(const QString &station) const {
    const QString key = rooms_.value(station).song;
    return key.isEmpty() ? QStringLiteral("Default") : key;
}

QJsonObject Social::counts(const QString &key) const {
    const QJsonObject record = reactions_.value(key).toObject();
    return {{"thumbsUp", record.value("ThumbsUp").toInt()},
            {"thumbsDown", record.value("ThumbsDown").toInt()},
            {"heart", record.value("Heart").toInt()}};
}

QJsonObject Social::publicMessage(const Message &message) {
    return {{"id", message.id},         {"sender", message.sender}, {"text", message.text},
            {"timestamp", message.time}, {"isHost", message.host},   {"color", message.color}};
}

void Social::post(const QString &station, Message message) {
    Room &room = rooms_[station];
    const QJsonObject out = publicMessage(message);
    room.chat.append(std::move(message));
    if (room.chat.size() > kMaxMessages)
        room.chat.removeFirst();
    emit published(station, {{"type", "chat"}, {"message", out}});
    emit changed(Chat);
}

Social::Reply Social::postChat(const QString &station, bool enabled, const QByteArray &client, const QJsonObject &body) {
    if (!enabled)
        return refuse(403, "Chat is currently disabled");
    if (banned(client))
        return refuse(403, "You have been banned from sending messages in this chat.", {{"isBanned", true}});
    if (!allow(client, 'c', 5, 1500))
        return refuse(429, "You are sending messages too quickly");

    QString sender = clean(body.value("sender"), 32);
    if (sender.isEmpty())
        sender = QStringLiteral("Anonymous");
    for (const QString &word : blacklist())
        if (!word.trimmed().isEmpty() && sender.contains(word.trimmed(), Qt::CaseInsensitive))
            return refuse(400, "This nickname is not permitted on this station");

    Room &room = rooms_[station];
    const QString lower = sender.toCaseFolded();
    for (const QString &reserved : {hostName(), QStringLiteral("DJ"), QStringLiteral("Host"),
                                    QStringLiteral("Broadcaster"), QStringLiteral("Admin")})
        if (lower == reserved.toCaseFolded())
            return refuse(400, "This nickname is reserved for the station host.", {{"nameTaken", true}});
    if (lower != "anonymous") {
        const auto owner = room.nicknames.constFind(lower);
        if (owner != room.nicknames.constEnd() && *owner != client)
            return refuse(400, "This nickname is already in use by another listener this session.", {{"nameTaken", true}});
        if (room.nicknames.size() < kMaxNicknames)
            room.nicknames.insert(lower, client);
    }

    const QString text = clean(QJsonValue(emoticons(clean(body.value("text"), 300))), 300);
    if (text.isEmpty())
        return {200, {{"success", true}}};
    Message message{newId(), sender, text, colorFor(sender), now(), QString::fromLatin1(client), false};
    const QJsonObject out = publicMessage(message);
    post(station, std::move(message));
    return {200, {{"success", true}, {"message", out}}};
}

Social::Reply Social::postRequest(const QString &station, bool enabled, const QByteArray &client, const QJsonObject &body) {
    if (!enabled)
        return refuse(403, "Song requests are currently paused");
    if (banned(client))
        return refuse(403, "You have been banned.", {{"isBanned", true}});
    const QString query = clean(body.value("query"), 200);
    if (query.isEmpty())
        return refuse(400, "A song title is needed");
    if (!allow(client, 'r', 3, 60000))
        return refuse(429, "You are sending requests too quickly");
    Room &room = rooms_[station];
    if (room.wanted.size() >= kMaxRequests)
        return refuse(429, "The request queue is full");
    room.wanted.append({newId(), query, clean(body.value("dedication"), 100), QStringLiteral("Pending"), now()});
    requestsSwitched(station);
    return {200, {{"success", true}}};
}

Social::Reply Social::react(const QString &station, const QByteArray &client, const QJsonObject &body) {
    static const QHash<QString, int> types{{"thumbs_up", 0}, {"thumbsup", 0},   {"like", 0},    {"thumbs_down", 1},
                                           {"thumbsdown", 1}, {"dislike", 1},   {"heart", 2},   {"love", 2}};
    const int type = types.value(body.value("type").toString().toLower(), -1);
    if (type < 0)
        return refuse(400, "Unknown reaction");
    if (!allow(client, 'v', 10, 500))
        return refuse(429, "Too many reactions");

    const QString key = songKey(station);
    if (!reactions_.contains(key) && reactions_.size() >= kMaxSongs)
        return refuse(429, "No more songs can be rated");
    QJsonObject record = reactions_.value(key).toObject();
    QJsonObject votes = record.value("UserVotes").toObject();
    const QString voter = QString::fromLatin1(client);
    const QString previous = votes.value(voter).toString();
    const auto count = [&record](int which, int by) {
        const QLatin1String name(kCounters[which]);
        record.insert(name, std::max(0, record.value(name).toInt() + by));
    };
    // The same reaction again takes it back; another one replaces it.
    QString mine = QLatin1String(kReactions[type]);
    for (int i = 0; i < 3; ++i)
        if (previous == QLatin1String(kReactions[i]))
            count(i, -1);
    if (previous == mine) {
        votes.remove(voter);
        mine.clear();
    } else {
        if (previous.isEmpty() && votes.size() >= kMaxVotes)
            return refuse(429, "No more votes on this song");
        count(type, 1);
        votes.insert(voter, mine);
    }
    record.insert("UserVotes", votes);
    reactions_.insert(key, record);
    dirty_ = true;
    if (!saver_.isActive())
        saver_.start();
    emit published(station, {{"type", "reaction"}, {"reaction", QString::fromLatin1(kReactions[type])}, {"counts", counts(key)}});
    emit changed(History);
    return {200, {{"success", true}, {"userReaction", mine.isEmpty() ? QJsonValue() : QJsonValue(mine)}, {"counts", counts(key)}}};
}

QJsonObject Social::pollJson(const Poll &poll) const {
    if (poll.id.isEmpty())
        return {};
    QJsonArray options;
    int total = 0;
    for (int i = 0; i < poll.options.size(); ++i) {
        options.append(QJsonObject{{"text", poll.options[i]}, {"votes", poll.votes[i]}});
        total += poll.votes[i];
    }
    return {{"id", poll.id}, {"question", poll.question}, {"totalVotes", total}, {"options", options}};
}

QJsonObject Social::pollEvent(const QString &station) const {
    const QJsonObject poll = pollJson(rooms_.value(station).poll);
    if (poll.isEmpty())
        return {{"type", "poll_ended"}};
    return {{"type", "poll_update"}, {"poll", poll}};
}

Social::Reply Social::vote(const QByteArray &client, const QJsonObject &body) {
    if (banned(client))
        return refuse(403, "You have been banned.", {{"isBanned", true}});
    if (!allow(client, 'p', 5, 1000))
        return refuse(429, "Too many votes");
    const QString id = body.value("pollId").toString();
    for (auto room = rooms_.begin(); room != rooms_.end(); ++room) {
        Poll &poll = room->poll;
        if (poll.id.isEmpty() || poll.id != id)
            continue;
        const int option = body.value("optionIndex").toInt(-1);
        if (option < 0 || option >= poll.options.size())
            return refuse(400, "No such option");
        if (poll.voters.contains(client))
            return refuse(409, "You have already voted");
        if (poll.voters.size() >= kMaxVotes)
            return refuse(429, "The poll is full");
        poll.voters.insert(client);
        ++poll.votes[option];
        emit published(room.key(), pollEvent(room.key()));
        emit changed(Polls);
        return {200, {{"success", true}}};
    }
    return refuse(404, "That poll has ended");
}

bool Social::pollAction(const QString &station, const QJsonObject &body, QString *error) {
    Poll &poll = rooms_[station].poll;
    if (body.contains("start")) {
        const QJsonObject start = body.value("start").toObject();
        Poll next{newId(), clean(start.value("question"), 200), {}, {}, {}};
        for (const auto &entry : start.value("options").toArray()) {
            const QString option = clean(entry, 100);
            if (!option.isEmpty() && next.options.size() < kMaxOptions) {
                next.options.append(option);
                next.votes.append(0);
            }
        }
        if (next.question.isEmpty() || next.options.size() < 2) {
            *error = QStringLiteral("a poll needs a question and two options");
            return false;
        }
        poll = next;
    } else if (body.value("end").toBool()) {
        poll = Poll();
    } else {
        *error = QStringLiteral("nothing to do");
        return false;
    }
    emit published(station, pollEvent(station));
    emit changed(Polls);
    return true;
}

QJsonArray Social::messages(const QString &station) const {
    QJsonArray out;
    for (const Message &message : rooms_.value(station).chat)
        out.append(publicMessage(message));
    return out;
}

QJsonObject Social::chatFor(const QString &station, bool enabled, const QByteArray &client) const {
    QJsonArray taken;
    const Room room = rooms_.value(station);
    for (auto it = room.nicknames.begin(); it != room.nicknames.end(); ++it)
        if (it.value() != client)
            taken.append(it.key());
    return {{"enabled", enabled},
            {"isBanned", banned(client)},
            {"blacklist", QJsonArray::fromStringList(blacklist())},
            {"takenNicknames", taken},
            {"messages", messages(station)}};
}

QJsonObject Social::reactionCounts(const QString &station) const { return counts(songKey(station)); }

QJsonObject Social::reactionsFor(const QString &station, const QByteArray &client) const {
    const QString key = songKey(station);
    QJsonObject out = counts(key);
    const QString mine = reactions_.value(key).toObject().value("UserVotes").toObject().value(QString::fromLatin1(client)).toString();
    out.insert("userReaction", mine.isEmpty() ? QJsonValue() : QJsonValue(mine));
    return out;
}

QJsonArray Social::history(const QString &station, int limit) const {
    QJsonArray out;
    const Room room = rooms_.value(station);
    for (const Song &song : room.played) {
        if (out.size() >= std::clamp(limit, 1, kMaxHistory))
            break;
        QJsonObject item = counts(normalizeSong(song.title, song.artist));
        item.insert("id", song.id);
        item.insert("title", song.title);
        item.insert("artist", song.artist);
        item.insert("album", song.album);
        item.insert("playedAt", QDateTime::fromString(song.playedAt, Qt::ISODateWithMs).toLocalTime().toString("h:mm AP"));
        item.insert("hasArt", false);
        item.insert("albumArtUrl", "");
        out.append(item);
    }
    return out;
}

QJsonArray Social::requests(const QString &station) const {
    QJsonArray out;
    for (const Wanted &wanted : rooms_.value(station).wanted)
        out.append(QJsonObject{{"id", wanted.id}, {"query", wanted.query}, {"dedication", wanted.dedication},
                               {"status", wanted.status}, {"requestedAt", wanted.time}});
    return out;
}

QJsonObject Social::manage(const QString &station, Kind kind) const {
    if (kind == Requests)
        return {{"station", station}, {"items", requests(station)}};
    if (kind == Polls)
        return {{"station", station}, {"poll", pollJson(rooms_.value(station).poll)}};
    if (kind == History)
        return {{"station", station}, {"items", history(station, kMaxHistory)}, {"reactions", counts(songKey(station))}};
    QJsonArray list;
    for (const Message &message : rooms_.value(station).chat) {
        QJsonObject out = publicMessage(message);
        out.insert("userId", message.client);
        list.append(out);
    }
    return {{"station", station},
            {"messages", list},
            {"blacklist", QJsonArray::fromStringList(blacklist())},
            {"bans", profile_.value("BannedUsers").toArray()}};
}

bool Social::chatAction(const QString &station, const QJsonObject &body, QString *error) {
    Room &room = rooms_[station];
    if (body.contains("send")) {
        const QString text = clean(QJsonValue(emoticons(clean(body.value("send"), 300))), 300);
        if (text.isEmpty()) {
            *error = QStringLiteral("nothing to send");
            return false;
        }
        post(station, {newId(), hostName(), text, QStringLiteral("#ef4444"), now(), {}, true});
        return true;
    }
    if (body.contains("delete")) {
        const int at = indexOf(room.chat, body.value("delete").toString());
        if (at < 0) {
            *error = QStringLiteral("no such message");
            return false;
        }
        const QString id = room.chat.takeAt(at).id;
        emit published(station, {{"type", "chat_message_deleted"}, {"id", id}});
    } else if (body.value("clear").toBool()) {
        room.chat.clear();
        emit published(station, {{"type", "chat_clear"}});
    } else if (body.contains("assign")) {
        // Give whoever sent this message another nickname; their page adopts it.
        const int at = indexOf(room.chat, body.value("assign").toString());
        const QString name = clean(body.value("name"), 32);
        if (at < 0 || room.chat[at].host || name.isEmpty()) {
            *error = QStringLiteral("a listener message and a nickname are needed");
            return false;
        }
        const QString lower = name.toCaseFolded();
        const QByteArray client = room.chat[at].client.toLatin1();
        const auto owner = room.nicknames.constFind(lower);
        if ((owner != room.nicknames.constEnd() && *owner != client) || lower == hostName().toCaseFolded()) {
            *error = QStringLiteral("that nickname is taken");
            return false;
        }
        const QString before = room.chat[at].sender;
        if (room.nicknames.value(before.toCaseFolded()) == client)
            room.nicknames.remove(before.toCaseFolded());
        room.nicknames.insert(lower, client);
        emit published(station, {{"type", "assign_nickname"}, {"target", before}, {"assigned", name}});
    } else if (body.contains("ban")) {
        // Ban whoever sent this message, on every station, and remove what they said here.
        const int at = indexOf(room.chat, body.value("ban").toString());
        if (at < 0 || room.chat[at].host) {
            *error = QStringLiteral("no listener message with that id");
            return false;
        }
        const Message culprit = room.chat[at];
        QJsonArray bans = profile_.value("BannedUsers").toArray();
        if (!banned(culprit.client.toLatin1())) {
            if (bans.size() >= kMaxBans)
                bans.removeFirst();
            bans.append(QJsonObject{{"UserId", culprit.client}, {"Nickname", culprit.sender}, {"BannedAt", now()}});
            if (!profile_.store({{"BannedUsers", bans}}, error))
                return false;
        }
        for (int i = int(room.chat.size()) - 1; i >= 0; --i) {
            if (room.chat[i].client == culprit.client) {
                emit published(station, {{"type", "chat_message_deleted"}, {"id", room.chat[i].id}});
                room.chat.removeAt(i);
            }
        }
    } else if (body.contains("unban")) {
        QJsonArray bans = profile_.value("BannedUsers").toArray();
        for (int i = int(bans.size()) - 1; i >= 0; --i)
            if (bans.at(i).toObject().value("UserId").toString() == body.value("unban").toString())
                bans.removeAt(i);
        if (!profile_.store({{"BannedUsers", bans}}, error))
            return false;
    } else if (body.contains("block") || body.contains("unblock")) {
        QStringList words = blacklist();
        const QString word = clean(body.value(body.contains("block") ? "block" : "unblock"), 32);
        words.removeIf([&](const QString &w) { return w.compare(word, Qt::CaseInsensitive) == 0; });
        if (body.contains("block") && !word.isEmpty() && words.size() < 500)
            words.append(word);
        if (!profile_.store({{"NicknameBlacklist", QJsonArray::fromStringList(words)}}, error))
            return false;
    } else {
        *error = QStringLiteral("nothing to do");
        return false;
    }
    emit changed(Chat);
    return true;
}

void Social::announceChat(const QString &station, bool enabled) {
    emit published(station, {{"type", "chat_status"}, {"enabled", enabled}});
}

void Social::requestsSwitched(const QString &station) {
    emit published(station, {{"type", "queue"}, {"requests", requests(station)}});
    emit changed(Requests);
}

bool Social::requestAction(const QString &station, const QJsonObject &body, QString *error) {
    Room &room = rooms_[station];
    const QString id = body.value("id").toString();
    const int at = indexOf(room.wanted, id);
    const QString action = body.value("action").toString();
    if (action == "clear") {
        room.wanted.clear();
    } else if (at < 0) {
        *error = QStringLiteral("no such request");
        return false;
    } else if (action == "remove") {
        room.wanted.removeAt(at);
    } else if (action == "accept" || action == "decline") {
        room.wanted[at].status = action == "accept" ? QStringLiteral("Accepted") : QStringLiteral("Declined");
    } else if (action == "up" || action == "down") {
        const int to = at + (action == "up" ? -1 : 1);
        if (to >= 0 && to < room.wanted.size())
            room.wanted.swapItemsAt(at, to);
    } else {
        *error = QStringLiteral("unknown request action");
        return false;
    }
    requestsSwitched(station);
    return true;
}

bool Social::historyAction(const QString &station, const QJsonObject &body, QString *error) {
    Room &room = rooms_[station];
    if (body.value("clear").toBool()) {
        room.played.clear();
    } else if (body.contains("remove") && indexOf(room.played, body.value("remove").toString()) >= 0) {
        room.played.removeAt(indexOf(room.played, body.value("remove").toString()));
    } else if (body.value("resetReactions").toBool()) {
        const QString key = songKey(station);
        reactions_.remove(key);
        dirty_ = true;
        saver_.start();
        emit published(station, {{"type", "reaction_reset"}, {"counts", counts(key)}});
    } else {
        *error = QStringLiteral("nothing to do");
        return false;
    }
    emit published(station, {{"type", "history_update"}, {"history", history(station, profile_.number("SongHistoryLimit", 10))}});
    emit changed(History);
    return true;
}

} // namespace gasp
