#include "broadcast_hub.h"

#include <QDateTime>

namespace gasp {

void BroadcastHub::setLive(bool live) {
    if (live == live_)
        return;
    live_ = live;
    if (!live) {
        preRoll_.clear();
        preRollSize_ = 0;
        header_.clear();
        inHeader_ = false;
    }
    emit liveChanged(live);
}

void BroadcastHub::push(const QByteArray &data) {
    if (!live_ || data.isEmpty())
        return;
    if (data.startsWith("OggS") && data.size() >= 27) {
        if (data[5] & 0x02) { // the first page of a stream, also after the encoder restarts
            header_.clear();
            preRoll_.clear();
            preRollSize_ = 0;
            inHeader_ = true;
        }
        // Header pages are the ones at sample position zero.
        inHeader_ = inHeader_ && data.mid(6, 8) == QByteArray(8, '\0');
        if (inHeader_) {
            header_ += data;
            emit audio(data);
            return;
        }
    }
    preRoll_.append(data);
    preRollSize_ += data.size();
    while (preRollSize_ > kPreRollBytes && preRoll_.size() > 1)
        preRollSize_ -= preRoll_.takeFirst().size();
    emit audio(data);
}

quint64 BroadcastHub::addListener(const QString &address) {
    const quint64 id = ++lastId_;
    audience_.insert(id, {id, address, QDateTime::currentSecsSinceEpoch(), 0});
    peak_ = std::max(peak_, ++listeners_);
    return id;
}

void BroadcastHub::removeListener(quint64 id) {
    if (audience_.remove(id))
        --listeners_;
}

void BroadcastHub::sent(quint64 id, qint64 bytes) {
    if (const auto found = audience_.find(id); found != audience_.end())
        found->bytes += bytes;
}

bool BroadcastHub::kick(quint64 id) {
    if (!audience_.contains(id))
        return false;
    emit kicked(id);
    return true;
}

} // namespace gasp
