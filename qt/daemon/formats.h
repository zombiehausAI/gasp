#pragma once
#include <QByteArray>
#include <QJsonArray>
#include <QString>
#include <QStringList>

namespace gasp {

// How a stream is cut up, so that a listener who joins late can still play it.
enum class Framing {
    Frames, // every frame or block says what it is
    Ogg,    // whole pages; the header pages go to each new listener first
    Wav,    // one header for each new listener, then whole sample pairs
};

// A format gasp can broadcast: the audio codecs of FFmpeg that can be joined in the middle.
struct AudioFormat {
    QString id;       // "AudioFormat" in a saved station
    QString name;
    QString encoder;  // FFmpeg's encoder
    QString muxer;    // and container
    QByteArray contentType;
    int minKbps, maxKbps; // both 0: the bitrate is not a setting
    Framing framing;
    QList<int> steps; // the only bitrates the codec has, if it is particular
    QStringList options;
    // The nearest bitrate the codec can do, or 0 where it has none to set.
    int bitrate(int asked) const;
};

const QList<AudioFormat> &audioFormats();
const AudioFormat *audioFormat(const QString &id);
// Whether the FFmpeg that will be run was built with this encoder.
bool canEncode(const AudioFormat &format);
// {id, name, min, max} of every format that can be chosen here.
QJsonArray formatChoices();
// What each WAV listener is sent first. The length is unknown, so it claims the largest.
QByteArray wavHeader();

} // namespace gasp
