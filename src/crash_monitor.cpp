#include "process_tree.hpp"
#include "stability.hpp"
#include "version.hpp"
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QUuid>
#ifdef Q_OS_WIN
// clang-format off
#include <windows.h>
#include <dbghelp.h>
// clang-format on
namespace {
struct CrashSignal {
    DWORD threadId;
    EXCEPTION_RECORD record;
    CONTEXT context;
    EXCEPTION_POINTERS pointers;
    ULONG_PTR remotePointers;
};
HANDLE crashEvent = nullptr, completedEvent = nullptr, mapping = nullptr;
CrashSignal *signalData = nullptr;
LONG WINAPI captureUnhandled(EXCEPTION_POINTERS *exception) {
    if (!signalData || !crashEvent || !completedEvent)
        return EXCEPTION_CONTINUE_SEARCH;
    signalData->threadId = GetCurrentThreadId();
    signalData->record = *exception->ExceptionRecord;
    signalData->record.ExceptionRecord = nullptr; // Do not follow a remote chained-record pointer.
    signalData->context = *exception->ContextRecord;
    // Fixed-size snapshot contains only base context fields, not variable XSTATE buffers.
    signalData->context.ContextFlags &= CONTEXT_ALL;
    signalData->pointers = {&signalData->record, &signalData->context};
    signalData->remotePointers = reinterpret_cast<ULONG_PTR>(&signalData->pointers);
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
    const auto report = [&](const QString &stage, DWORD code) {
        QFile file(args[4] + ".error.txt");
        if (file.open(QIODevice::WriteOnly))
            file.write((stage + ": Windows error " + QString::number(code) + "\n").toUtf8());
    };
    HANDLE parent =
        OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | SYNCHRONIZE, FALSE, args[0].toULong());
    HANDLE event = OpenEventW(SYNCHRONIZE, FALSE, reinterpret_cast<LPCWSTR>(args[1].utf16()));
    HANDLE done = OpenEventW(EVENT_MODIFY_STATE, FALSE, reinterpret_cast<LPCWSTR>(args[2].utf16()));
    HANDLE shared = OpenFileMappingW(FILE_MAP_READ, FALSE, reinterpret_cast<LPCWSTR>(args[3].utf16()));
    if (!parent || !event || !done || !shared) {
        report("Opening crash helper handles", GetLastError());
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
    if (!data) {
        report("Mapping crash signal", GetLastError());
        result = 3;
    }
    // The completion event is consumed once by the parent as a readiness handshake,
    // and once by the exception filter after dump creation. No timing-based sleep.
    if (data)
        SetEvent(done);
    if (data && WaitForMultipleObjects(2, handles, FALSE, INFINITE) == WAIT_OBJECT_0) {
        HANDLE file = CreateFileW(reinterpret_cast<LPCWSTR>(args[4].utf16()), GENERIC_WRITE, 0, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        EXCEPTION_RECORD record = data->record;
        CONTEXT context = data->context;
        MINIDUMP_EXCEPTION_INFORMATION exception{data->threadId, reinterpret_cast<EXCEPTION_POINTERS *>(data->remotePointers), TRUE};
        bool written = false;
        DWORD failure = file == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
        QElapsedTimer retryClock;
        retryClock.start();
        // DbgHelp can transiently fail with HRESULT_FROM_WIN32(ERROR_PARTIAL_COPY).
        // Retry only that failure, retain exception context, and reset partial output.
        // Microsoft dotnet/diagnostics uses the same error-specific retry strategy.
        for (int attempt = 0; file != INVALID_HANDLE_VALUE && attempt < 8; ++attempt) {
            LARGE_INTEGER start{};
            if (!SetFilePointerEx(file, start, nullptr, FILE_BEGIN) || !SetEndOfFile(file)) {
                failure = GetLastError();
                break;
            }
            written = MiniDumpWriteDump(parent, args[0].toULong(), file, MiniDumpNormal, &exception, nullptr,
                                        nullptr);
            if (written)
                break;
            failure = GetLastError();
            if ((failure != ERROR_PARTIAL_COPY && failure != DWORD(HRESULT_FROM_WIN32(ERROR_PARTIAL_COPY))) ||
                retryClock.elapsed() >= 3500)
                break;
        }
        if (file != INVALID_HANDLE_VALUE)
            CloseHandle(file);
        if (!written) {
            report(QString("Writing minidump (context flags %1, context bytes %2, exception %3)").arg(context.ContextFlags, 0, 16).arg(sizeof(CONTEXT)).arg(record.ExceptionCode, 0, 16), failure);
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
    const auto cleanup = [] {
        if (signalData)
            UnmapViewOfFile(signalData);
        signalData = nullptr;
        for (HANDLE *handle : {&crashEvent, &completedEvent, &mapping}) {
            if (*handle)
                CloseHandle(*handle);
            *handle = nullptr;
        }
    };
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
    if (!crashEvent || !completedEvent || !mapping) {
        cleanup();
        return false;
    }
    signalData =
        static_cast<CrashSignal *>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(CrashSignal)));
    if (!signalData) {
        cleanup();
        return false;
    }
    auto *watch = new QProcess(owner);
    guardProcessTree(watch);
    const auto path =
        QDir(folder).filePath("MyEd-" + QCoreApplication::applicationVersion() + "-" + MYED_BUILD_ID + "-" +
                              QUuid::createUuid().toString(QUuid::Id128) + ".dmp");
    watch->start(QCoreApplication::applicationFilePath(),
                 {"--crash-watch", QString::number(QCoreApplication::applicationPid()), name, doneName,
                  mapName, path});
    if (!watch->waitForStarted(1500) || WaitForSingleObject(completedEvent, 2000) != WAIT_OBJECT_0) {
        killProcessTree(watch);
        watch->waitForFinished(1000);
        delete watch;
        cleanup();
        return false;
    }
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
    RaiseException(0xE04D5945, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    return 11;
#else
    Q_UNUSED(folder);
    Q_UNUSED(owner);
    return 0;
#endif
}
} // namespace Stability
