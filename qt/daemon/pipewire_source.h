#pragma once
#include "audio_source.h"

#include <memory>

namespace gasp {

// Captures from PipeWire. With an empty target it takes the monitor of the default output;
// otherwise the monitor of the named sink (e.g. gasp_sink), or a named source.
class PipeWireSource : public AudioSource {
    Q_OBJECT
public:
    PipeWireSource(QString target, bool monitorOfSink, QObject *parent = nullptr);
    ~PipeWireSource() override;
    bool start(QString *error) override;
    void stop() override;

    struct Impl;
private:
    Q_INVOKABLE void drain();
    std::unique_ptr<Impl> d_;
    QString target_;
    bool monitorOfSink_;
};

} // namespace gasp
