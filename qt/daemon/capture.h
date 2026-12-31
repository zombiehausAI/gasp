#pragma once
#include "audio_source.h"

#include <functional>
#include <memory>

namespace gasp {

// What to capture right now. Idle means the chosen app or device is not there: send silence.
struct Capture {
    enum Kind { Idle, DefaultOutput, Sink, Source, App };
    Kind kind = Idle;
    QString target;
    bool operator==(const Capture &) const = default;
};

using SourceFactory = std::function<std::unique_ptr<AudioSource>(const Capture &)>;

} // namespace gasp
