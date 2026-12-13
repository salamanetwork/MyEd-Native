#pragma once
#include <QProcess>
#include <QSettings>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <signal.h>
#include <unistd.h>
#endif
class ProcessTreeGuard : public QObject {
  public:
    explicit ProcessTreeGuard(QProcess *process) : QObject(process), process(process) {
        setObjectName("MyEdProcessTree");
#ifdef Q_OS_WIN
        connect(process, &QProcess::started, this, [this] {
            job = CreateJobObjectW(nullptr, nullptr);
            if (!job)
                return;
            HANDLE child = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_QUERY_INFORMATION,
                                       FALSE, DWORD(this->process->processId()));
            if (!child || !AssignProcessToJobObject(job, child)) {
                if (job)
                    CloseHandle(job);
                job = nullptr;
            }
            if (child)
                CloseHandle(child);
        });
#else
        process->setChildProcessModifier([] {
            ::setsid();
        });
#endif
    }
    ~ProcessTreeGuard() override {
#ifdef Q_OS_WIN
        if (job)
            CloseHandle(job);
#endif
    }
    void terminate() {
#ifdef Q_OS_WIN
        if (job)
            TerminateJobObject(job, 1);
#else
        const auto pid = pid_t(process->processId());
        if (pid > 0 && ::getpgid(pid) == pid)
            ::kill(-pid, SIGKILL);
#endif
    }

  private:
    QProcess *process;
#ifdef Q_OS_WIN
    HANDLE job = nullptr;
#endif
};
inline void guardProcessTree(QProcess *process) {
    new ProcessTreeGuard(process);
}
inline void killProcessTree(QProcess *process) {
    if (!process)
        return;
    if (QSettings().value("tasks/killDescendantsOnStop", true).toBool())
        for (auto *child : process->children())
            if (auto *guard = dynamic_cast<ProcessTreeGuard *>(child))
                guard->terminate();
    process->kill();
}
