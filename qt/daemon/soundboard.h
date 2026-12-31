#pragma once
#include "store.h"

#include <QHash>
#include <QJsonObject>
#include <QStringList>

namespace gasp {

// Short sounds for the stream: six built-in ones and the user's own files ("CustomSounds" in
// the profile, as 1.x saves them). `play` yields the whole clip as raw audio.
class Soundboard : public QObject {
    Q_OBJECT
public:
    static constexpr int kMaxSounds = 100;
    static constexpr int kMaxSeconds = 120;

    Soundboard(Profile &profile, QObject *parent = nullptr);

    QJsonObject describe() const;
    bool play(const QString &builtin, QString *error);
    bool playCustom(int index, QString *error); // decodes without blocking
    bool add(const QString &name, const QString &path, QString *error);
    bool remove(int index, QString *error);
    bool setVolume(int percent, QString *error);
    // Plays a clip on this machine's default output, so whoever pressed it hears it.
    void playHere(const QByteArray &clip);
    QStringList localCommand{"pacat", "--raw", "--format=s16le", "--rate=44100", "--channels=2",
                             "--client-name=gasp-soundboard"};

    static QByteArray synthesize(const QString &name); // empty if there is no such sound
signals:
    void clip(const QByteArray &frames); // at the chosen volume
    void changed();
private:
    void deliver(QByteArray frames);
    int volume() const;
    Profile &profile_;
    int running_ = 0;
};

} // namespace gasp
