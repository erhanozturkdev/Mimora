#include "training/process_group.h"

#include <QProcess>

#ifdef _WIN32
#include <windows.h>

#include <vector>
#endif

namespace mimora {

#ifdef _WIN32

struct ProcessGroup::Windows {
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    std::vector<std::max_align_t> memory;
    STARTUPINFOEXW startup{};
    bool usable = false;

    LPPROC_THREAD_ATTRIBUTE_LIST attributes() {
        return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
    }
};

ProcessGroup::ProcessGroup() : windows_(std::make_unique<Windows>()) {
    Windows& w = *windows_;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    w.memory.resize(size / sizeof(std::max_align_t) + 1);
    // The process is born inside the job; adding it later would miss what it starts first.
    w.usable = w.job &&
               SetInformationJobObject(w.job, JobObjectExtendedLimitInformation, &limits,
                                       sizeof(limits)) &&
               InitializeProcThreadAttributeList(w.attributes(), 1, 0, &size) &&
               UpdateProcThreadAttribute(w.attributes(), 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &w.job,
                                         sizeof(w.job), nullptr, nullptr);
}

ProcessGroup::~ProcessGroup() {
    if (windows_->job) CloseHandle(windows_->job);
}

void ProcessGroup::prepare(QProcess& process) {
    process.setCreateProcessArgumentsModifier([this](QProcess::CreateProcessArguments* arguments) {
        // The sound and the picture of Mimora come first.
        arguments->flags |= BELOW_NORMAL_PRIORITY_CLASS | CREATE_NO_WINDOW;
        Windows& w = *windows_;
        if (!w.usable) return;
        w.startup.StartupInfo = *arguments->startupInfo;
        w.startup.StartupInfo.cb = sizeof(w.startup);
        w.startup.lpAttributeList = w.attributes();
        arguments->startupInfo = &w.startup.StartupInfo;
        arguments->flags |= EXTENDED_STARTUPINFO_PRESENT;
    });
}

void ProcessGroup::kill(QProcess& process) {
    if (windows_->usable) {
        TerminateJobObject(windows_->job, 1);
    } else {
        process.kill();
    }
}

bool ProcessGroup::isEmpty() const {
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info{};
    return !windows_->usable ||
           !QueryInformationJobObject(windows_->job, JobObjectBasicAccountingInformation, &info,
                                      sizeof(info), nullptr) ||
           info.ActiveProcesses == 0;
}

#else

struct ProcessGroup::Windows {};

ProcessGroup::ProcessGroup() = default;
ProcessGroup::~ProcessGroup() = default;
void ProcessGroup::prepare(QProcess&) {}
void ProcessGroup::kill(QProcess& process) { process.kill(); }
bool ProcessGroup::isEmpty() const { return true; }

#endif

}  // namespace mimora
