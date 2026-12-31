#include "pipewire_source.h"

#include <QMutex>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

namespace gasp {

struct PipeWireSource::Impl {
    PipeWireSource *owner = nullptr;
    pw_thread_loop *loop = nullptr;
    pw_stream *stream = nullptr;
    spa_hook listener{};
    QMutex mutex;
    QByteArray pending; // filled on the PipeWire thread, emptied on the Qt thread
};

namespace {

void onProcess(void *data) {
    auto *d = static_cast<PipeWireSource::Impl *>(data);
    pw_buffer *buffer = pw_stream_dequeue_buffer(d->stream);
    if (!buffer)
        return;
    const spa_data &plane = buffer->buffer->datas[0];
    if (plane.data && plane.chunk->size > 0) {
        const uint32_t offset = SPA_MIN(plane.chunk->offset, plane.maxsize);
        const uint32_t size = SPA_MIN(plane.chunk->size, plane.maxsize - offset);
        bool wake = false;
        {
            QMutexLocker lock(&d->mutex);
            wake = d->pending.isEmpty();
            d->pending.append(static_cast<const char *>(plane.data) + offset, size);
            // If the main thread stalls, keep the newest second and drop whole frames.
            if (d->pending.size() > kBytesPerSecond)
                d->pending.remove(0, (d->pending.size() - kBytesPerSecond + kFrameBytes - 1) / kFrameBytes * kFrameBytes);
        }
        if (wake)
            QMetaObject::invokeMethod(d->owner, "drain", Qt::QueuedConnection);
    }
    pw_stream_queue_buffer(d->stream, buffer);
}

void onState(void *data, pw_stream_state, pw_stream_state state, const char *error) {
    auto *d = static_cast<PipeWireSource::Impl *>(data);
    if (state == PW_STREAM_STATE_ERROR)
        emit d->owner->failed(QString::fromUtf8(error ? error : "PipeWire stream error"));
}

const pw_stream_events kEvents = [] {
    pw_stream_events events{};
    events.version = PW_VERSION_STREAM_EVENTS;
    events.state_changed = onState;
    events.process = onProcess;
    return events;
}();

} // namespace

PipeWireSource::PipeWireSource(QString target, bool monitorOfSink, QObject *parent)
    : AudioSource(parent), target_(std::move(target)), monitorOfSink_(monitorOfSink) {
    pw_init(nullptr, nullptr);
}

PipeWireSource::~PipeWireSource() {
    stop();
    pw_deinit();
}

bool PipeWireSource::start(QString *error) {
    stop();
    d_ = std::make_unique<Impl>();
    d_->owner = this;
    d_->loop = pw_thread_loop_new("gasp-capture", nullptr);
    if (!d_->loop) {
        *error = QStringLiteral("could not create the PipeWire loop");
        return false;
    }

    pw_properties *props = pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture", PW_KEY_MEDIA_ROLE, "Music",
        PW_KEY_NODE_NAME, "gaspd-capture", PW_KEY_NODE_LATENCY, "882/44100", nullptr);
    if (monitorOfSink_)
        pw_properties_set(props, PW_KEY_STREAM_CAPTURE_SINK, "true");
    if (!target_.isEmpty()) {
        // If the chosen app or device goes away, stay unconnected: falling back to the default
        // input could put a microphone on air.
        pw_properties_set(props, PW_KEY_TARGET_OBJECT, target_.toUtf8().constData());
        pw_properties_set(props, PW_KEY_NODE_DONT_RECONNECT, "true");
        pw_properties_set(props, "node.dont-fallback", "true");
        pw_properties_set(props, "node.linger", "true");
    }

    d_->stream = pw_stream_new_simple(pw_thread_loop_get_loop(d_->loop), "gaspd", props, &kEvents, d_.get());
    if (!d_->stream) {
        *error = QStringLiteral("could not connect to PipeWire");
        stop();
        return false;
    }

    uint8_t storage[1024];
    spa_pod_builder builder;
    spa_pod_builder_init(&builder, storage, sizeof(storage));
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_S16_LE;
    info.rate = kSampleRate;
    info.channels = kChannels;
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
    const spa_pod *params[] = {spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info)};

    const auto flags = static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS);
    if (pw_stream_connect(d_->stream, PW_DIRECTION_INPUT, PW_ID_ANY, flags, params, 1) < 0
        || pw_thread_loop_start(d_->loop) < 0) {
        *error = QStringLiteral("could not start PipeWire capture");
        stop();
        return false;
    }
    return true;
}

void PipeWireSource::stop() {
    if (!d_)
        return;
    if (d_->loop)
        pw_thread_loop_stop(d_->loop);
    if (d_->stream)
        pw_stream_destroy(d_->stream);
    if (d_->loop)
        pw_thread_loop_destroy(d_->loop);
    d_.reset();
}

void PipeWireSource::drain() {
    if (!d_)
        return;
    QByteArray block;
    {
        QMutexLocker lock(&d_->mutex);
        block.swap(d_->pending);
    }
    if (!block.isEmpty())
        emit pcm(block);
}

} // namespace gasp
