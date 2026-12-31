#include "formats.h"

#include "audio_source.h"

#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QtEndian>

namespace gasp {

const QList<AudioFormat> &audioFormats() {
    const QList<int> mpeg2{32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384};
    const QList<int> dolby{32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 448, 512, 576, 640};
    static const QList<AudioFormat> formats{
        {"Mp3", "MP3", "libmp3lame", "mp3", "audio/mpeg", 32, 320, Framing::Frames, {}, {}},
        {"Aac", "AAC", "aac", "adts", "audio/aac", 32, 512, Framing::Frames, {}, {}},
        {"Opus", "Opus (Ogg)", "libopus", "ogg", "audio/ogg", 16, 510, Framing::Ogg, {}, {}},
        {"Vorbis", "Vorbis (Ogg)", "libvorbis", "ogg", "audio/ogg", 64, 500, Framing::Ogg, {}, {}},
        {"Flac", "FLAC (lossless, Ogg)", "flac", "ogg", "audio/ogg", 0, 0, Framing::Ogg, {}, {}},
        {"Wav", "WAV (uncompressed, 1536 kbit/s)", "pcm_s16le", "s16le", "audio/wav", 0, 0, Framing::Wav, {}, {}},
        // The rest play in VLC, mpv and the like, but in few browsers.
        {"Mp2", "MP2 (not in browsers)", "mp2", "mp2", "audio/mpeg", 32, 384, Framing::Frames, mpeg2, {}},
        {"Ac3", "AC-3 (not in browsers)", "ac3", "ac3", "audio/ac3", 32, 640, Framing::Frames, dolby, {}},
        {"Eac3", "E-AC-3 (not in browsers)", "eac3", "eac3", "audio/eac3", 32, 640, Framing::Frames, dolby, {}},
        {"Dts", "DTS (not in browsers)", "dca", "dts", "audio/vnd.dts", 384, 1536, Framing::Frames, {},
         {"-strict", "experimental"}},
        {"Speex", "Speex (not in browsers)", "libspeex", "ogg", "audio/ogg", 8, 44, Framing::Ogg, {}, {"-ar", "32000"}},
        {"WavPack", "WavPack (lossless, not in browsers)", "wavpack", "wv", "audio/x-wavpack", 0, 0, Framing::Frames, {}, {}},
    };
    return formats;
}

int AudioFormat::bitrate(int asked) const {
    if (maxKbps == 0)
        return 0;
    const int bounded = std::clamp(asked, minKbps, maxKbps);
    if (steps.isEmpty())
        return bounded;
    int best = steps.first();
    for (int step : steps) {
        if (std::abs(step - bounded) < std::abs(best - bounded))
            best = step;
    }
    return best;
}

const AudioFormat *audioFormat(const QString &id) {
    for (const AudioFormat &format : audioFormats()) {
        if (format.id == id)
            return &format;
    }
    return nullptr;
}

bool canEncode(const AudioFormat &format) {
    // Asked once: the FFmpeg on the path does not change while gaspd runs.
    static const QSet<QString> encoders = [] {
        QProcess ffmpeg;
        ffmpeg.start("ffmpeg", {"-hide_banner", "-encoders"});
        QSet<QString> names;
        if (ffmpeg.waitForFinished(5000)) {
            for (const QByteArray &line : ffmpeg.readAllStandardOutput().split('\n')) {
                const QList<QByteArray> words = line.simplified().split(' ');
                if (words.size() > 1 && words[0].startsWith('A'))
                    names.insert(QString::fromLatin1(words[1]));
            }
        }
        return names;
    }();
    return encoders.isEmpty() || encoders.contains(format.encoder); // unknown: let FFmpeg say
}

QJsonArray formatChoices() {
    QJsonArray out;
    for (const AudioFormat &format : audioFormats()) {
        if (canEncode(format))
            out.append(QJsonObject{{"id", format.id}, {"name", format.name},
                                   {"min", format.minKbps}, {"max", format.maxKbps}});
    }
    return out;
}

QByteArray wavHeader() {
    const auto u16 = [](quint16 value) {
        QByteArray bytes(2, '\0');
        qToLittleEndian(value, bytes.data());
        return bytes;
    };
    const auto u32 = [](quint32 value) {
        QByteArray bytes(4, '\0');
        qToLittleEndian(value, bytes.data());
        return bytes;
    };
    return "RIFF" + u32(0xffffffff) + "WAVEfmt " + u32(16) + u16(1) + u16(kChannels) + u32(kSampleRate)
           + u32(kBytesPerSecond) + u16(kFrameBytes) + u16(16) + "data" + u32(0xffffffff);
}

} // namespace gasp
