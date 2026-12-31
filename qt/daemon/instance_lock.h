#pragma once
#include <QString>

namespace gasp {

// One engine per user. Takes flock() on <dataDir>/gasp.lock, the file 1.x also locks.
class InstanceLock {
public:
    explicit InstanceLock(const QString &dataDir);
    ~InstanceLock();
    InstanceLock(const InstanceLock &) = delete;
    InstanceLock &operator=(const InstanceLock &) = delete;
    bool held() const { return fd_ >= 0; }
private:
    int fd_ = -1;
};

} // namespace gasp
