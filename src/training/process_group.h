#pragma once

#include <memory>

class QProcess;

namespace mimora {

// Keeps a process and everything it starts together, so that none of them outlives Mimora, even
// when Mimora itself is ended by force. Other systems than Windows only end the first process.
class ProcessGroup {
public:
    ProcessGroup();
    ~ProcessGroup();

    void prepare(QProcess& process);  // before the process is started
    void kill(QProcess& process);
    bool isEmpty() const;

private:
    struct Windows;
    std::unique_ptr<Windows> windows_;
};

}  // namespace mimora
