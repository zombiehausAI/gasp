#include "broadcast_hub.h"

namespace gasp {

void BroadcastHub::setLive(bool live) {
    if (live == live_)
        return;
    live_ = live;
    if (!live) {
        preRoll_.clear();
        preRollSize_ = 0;
    }
    emit liveChanged(live);
}

void BroadcastHub::push(const QByteArray &data) {
    if (!live_ || data.isEmpty())
        return;
    preRoll_.append(data);
    preRollSize_ += data.size();
    while (preRollSize_ > kPreRollBytes && preRoll_.size() > 1)
        preRollSize_ -= preRoll_.takeFirst().size();
    emit audio(data);
}

} // namespace gasp
