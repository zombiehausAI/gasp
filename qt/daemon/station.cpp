#include "station.h"

#include <QDebug>

#include <algorithm>
#include <cstdlib>

namespace gasp {

Station::Station(StationInfo info, std::unique_ptr<AudioSource> source, int bitrateKbps, QObject *parent)
    : QObject(parent), info_(std::move(info)), source_(std::move(source)), encoder_(bitrateKbps) {
    connect(source_.get(), &AudioSource::pcm, &encoder_, &Mp3Encoder::write);
    connect(source_.get(), &AudioSource::pcm, this, &Station::measure);
    connect(&encoder_, &Mp3Encoder::encoded, &hub_, &BroadcastHub::push);
    connect(&encoder_, &Mp3Encoder::restarted, this, [] { qWarning("encoder stalled or exited; restarted"); });
    connect(source_.get(), &AudioSource::failed, this, [this](const QString &reason) {
        qWarning().noquote() << "capture failed:" << reason;
        stop();
    });
}

bool Station::start(QString *error) {
    if (!encoder_.start(error))
        return false;
    hub_.setLive(true);
    if (!source_->start(error)) {
        stop();
        return false;
    }
    return true;
}

void Station::stop() {
    source_->stop();
    encoder_.stop();
    left_ = right_ = 0;
    hub_.setLive(false);
}

StationInfo StationInfo::from(const Profile &profile) {
    StationInfo info;
    info.name = profile.text("StationName", info.name);
    info.pageTitle = profile.text("PageTitle", info.pageTitle);
    info.accentColor = profile.text("AccentColor", info.accentColor);
    info.theme = profile.text("WebTheme", info.theme);
    QString mount = profile.text("StreamMountPoint", info.mount).trimmed().toLower();
    while (mount.startsWith('/'))
        mount.remove(0, 1);
    if (!mount.isEmpty())
        info.mount = mount;
    return info;
}

void Station::configure(const StationInfo &info) {
    const QString mount = info_.mount;
    info_ = info;
    info_.mount = mount;
    emit changed();
}

void Station::setBitrate(int kbps) {
    if (kbps == encoder_.bitrate())
        return;
    encoder_.setBitrate(kbps);
    QString error;
    if (hub_.live() && !encoder_.start(&error)) {
        qWarning().noquote() << error;
        stop();
    }
    emit changed();
}

void Station::measure(const QByteArray &pcm) {
    const auto *samples = reinterpret_cast<const qint16 *>(pcm.constData());
    int left = 0, right = 0;
    for (qsizetype i = 0; i + 1 < pcm.size() / 2; i += 2) {
        left = std::max(left, std::abs(int(samples[i])));
        right = std::max(right, std::abs(int(samples[i + 1])));
    }
    left_ = left / 32768.0;
    right_ = right / 32768.0;
}

} // namespace gasp
