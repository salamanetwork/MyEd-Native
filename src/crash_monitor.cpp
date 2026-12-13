#include "process_tree.hpp"
#include "stability.hpp"
#include "version.hpp"
#include <QDir>
#include <QFileInfo>
#include <QUuid>
#ifdef Q_OS_WIN
#include <dbghelp.h>
#include <windows.h>
namespace {
struct CrashSignal {
    DWORD threadId;
    ULONG_PTR pointers;
};
HANDLE crashEvent = nullptr, completedEvent = nullptr, mapping = nullptr;
CrashSignal *signalData = nullptr;
LONG WINAPI captureUnhandled(EXCEPTION_POINTERS *exception) {
    if (!signalData || !crashEvent || !completedEvent)
        return EXCEPTION_CONTINUE_SEARCH;
    signalData->threadId = GetCurrentThreadId();
    signalData->pointers = reinterpret_cast<ULONG_PTR>(exception);
    MemoryBarrier();
    SetEvent(crashEvent);
    WaitForSingleObject(completedEvent, 5000);
    return EXCEPTION_EXECUTE_HANDLER;
}
} // namespace
#endif
namespace Stability {
int crashWatch(const QStringList &args) {
#ifdef Q_OS_WIN
    // Arguments: parent PID, crash event, completion event, mapping name, dump path.
    if (args.size() != 5)
        return 2;
    HANDLE parent =
        OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, args[0].toULong());
    HANDLE event = OpenEventW(SYNCHRONIZE, FALSE, reinterpret_cast<LPCWSTR>(args[1].utf16()));
    HANDLE done = OpenEventW(EVENT_MODIFY_STATE, FALSE, reinterpret_cast<LPCWSTR>(args[2].utf16()));
    HANDLE shared = OpenFileMappingW(FILE_MAP_READ, FALSE, reinterpret_cast<LPCWSTR>(args[3].utf16()));
    if (!parent || !event || !done || !shared) {
        if (parent)
            CloseHandle(parent);
        if (event)
            CloseHandle(event);
        if (done)
            CloseHandle(done);
        if (shared)
            CloseHandle(shared);
        return 3;
    }
    auto *data = static_cast<CrashSignal *>(MapViewOfFile(shared, FILE_MAP_READ, 0, 0, sizeof(CrashSignal)));
    HANDLE handles[]{event, parent};
    int result = 0;
    if (data && WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_OBJECT_0) {
        HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(args[4].utf16()), GENERIC_WRITE, 0, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        MINIDUMP_EXCEPTION_INFORMATION exception{
            data->threadId, reinterpret_cast<EXCEPTION_POINTERS *>(data->pointers), TRUE};
        const bool written =
            file != INVALID_HANDLE_VALUE &&
            MiniDumpWriteDump(parent, args[0].toULong(), file, MiniDumpNormal, &exception, nullptr, nullptr);
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        if (!written) {
            QFile::remove(args[4]);
            result = 4;
        }
        SetEvent(done);
    }
    if (data)
        UnmapViewOfFile(data);
    CloseHandle(shared);
    CloseHandle(event);
    CloseHandle(done);
    CloseHandle(parent);
    return result;
#else
    Q_UNUSED(args);
    return 2;
#endif
}
bool startCrashMonitor(const QString &folder, QObject *owner) {
#ifdef Q_OS_WIN
    if (mapping)
        return true;
    QDir().mkpath(folder);
    const auto previous = QDir(folder).entryInfoList({"*.dmp"}, QDir::Files, QDir::Time);
    for (int i = 9; i < previous.size(); ++i)
        QFile::remove(previous[i].absoluteFilePath());
    const auto name = "Local\\MyEdCrash" + QUuid::createUuid().toString(QUuid::Id128);
    const auto doneName = name + "Done", mapName = name + "Data";
    crashEvent = CreateEventW(nullptr, FALSE, FALSE, reinterpret_cast<LPCWSTR>(name.utf16()));
    completedEvent = CreateEventW(nullptr, FALSE, FALSE, reinterpret_cast<LPCWSTR>(doneName.utf16()));
    mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(CrashSignal),
                                 reinterpret_cast<LPCWSTR>(mapName.utf16()));
    if (!crashEvent || !completedEvent || !mapping)
        return false;
    signalData =
        static_cast<CrashSignal *>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(CrashSignal)));
    if (!signalData)
        return false;
    auto *watch = new QProcess(owner);
    guardProcessTree(watch);
    const auto path =
        QDir(folder).filePath("MyEd-" + QCoreApplication::applicationVersion() + "-" + MYED_BUILD_ID + "-" +
                              QUuid::createUuid().toString(QUuid::Id128) + ".dmp");
    watch->start(QCoreApplication::applicationFilePath(),
                 {"--crash-watch", QString::number(QCoreApplication::applicationPid()), name, doneName,
                  mapName, path});
    if (!watch->waitForStarted(1500))
        return false;
    SetUnhandledExceptionFilter(captureUnhandled);
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, watch, [watch] {
        killProcessTree(watch);
    });
    return true;
#else
    Q_UNUSED(folder);
    Q_UNUSED(owner);
    return false;
#endif
}
int crashFixture(const QString &folder, QObject *owner) {
#ifdef Q_OS_WIN
    SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
    if (!startCrashMonitor(folder, owner))
        return 10;
    // Give the separate helper time to open the parent and IPC handles.
    Sleep(400);
    RaiseException(0xE04D5945, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    return 11;
#else
    Q_UNUSED(folder);
    Q_UNUSED(owner);
    return 0;
#endif
}
} // namespace Stability
