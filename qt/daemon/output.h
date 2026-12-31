#pragma once
#include <QProcess>
#include <QStringList>

#include <memory>

namespace gasp {

// Plays raw audio on this machine's default output through pacat, for monitoring.
class Output : public QObject {
    Q_OBJECT
public:
    explicit Output(const QString &clientName, QObject *parent = nullptr);
    ~Output() override;
    bool isOpen() const { return process_ != nullptr; }
    void setOpen(bool open);
    void write(const QByteArray &frames); // dropped if the output is stuck
    QStringList command;
signals:
    void changed();
private:
    std::unique_ptr<QProcess> process_;
};

} // namespace gasp
