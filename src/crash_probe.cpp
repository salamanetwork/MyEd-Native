#include "stability.hpp"
#include "version.hpp"
#include <QApplication>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QtEndian>
#include <cstdio>

int main(int argc, char **argv) {
    if (argc >= 2 && QByteArray(argv[1]) == "--crash-watch") {
        QCoreApplication app(argc, argv);
        return Stability::crashWatch(app.arguments().mid(2));
    }
    QApplication app(argc, argv);
    app.setOrganizationName("MyEdTests");
    app.setApplicationName("CrashContextProbe");
    app.setApplicationVersion(MYED_VERSION);
    if (app.arguments().contains("--crash-fixture"))
        return Stability::crashFixture(app.arguments().value(2), &app);
    // Verify the external minidump format, not merely the existence of a file.
    for (int pass = 0; pass < 3; ++pass) {
        QTemporaryDir folder;
        if (!folder.isValid())
            return 1;
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(), {"--crash-fixture", folder.path()});
        if (!child.waitForStarted(3000) || !child.waitForFinished(12000)) {
            child.kill();
            child.waitForFinished(1000);
            return 2;
        }
        const auto files = QDir(folder.path()).entryInfoList({"*.dmp"}, QDir::Files);
        if (files.size() != 1) {
            std::fprintf(stderr, "Crash probe pass=%d exit=%d stderr=%s\n", pass, child.exitCode(),
                         child.readAllStandardError().constData());
            for (const auto &error : QDir(folder.path()).entryInfoList({"*.error.txt"}, QDir::Files)) {
                QFile file(error.absoluteFilePath());
                if (file.open(QIODevice::ReadOnly))
                    std::fprintf(stderr, "%s\n", file.readAll().constData());
            }
            return 3;
        }
        QFile file(files.first().absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly))
            return 4;
        const auto bytes = file.readAll();
        const auto u32 = [&](quint64 offset) -> quint32 {
            return offset + 4 <= quint64(bytes.size())
                       ? qFromLittleEndian<quint32>(
                             reinterpret_cast<const uchar *>(bytes.constData() + offset))
                       : 0;
        };
        if (bytes.size() < 32 || u32(0) != 0x504d444d)
            return 5;
        const auto count = u32(8), directory = u32(12);
        if (count > 1000 || quint64(directory) + quint64(count) * 12 > quint64(bytes.size()))
            return 6;
        bool contextFound = false;
        for (quint32 i = 0; i < count; ++i)
            if (u32(directory + quint64(i) * 12) == 6) { // ExceptionStream
                const auto entry = directory + quint64(i) * 12;
                const auto size = u32(entry + 4), rva = u32(entry + 8);
                if (size < 168 || quint64(rva) + size > quint64(bytes.size()) || u32(rva + 8) != 0xE04D5945)
                    return 7;
                const auto contextSize = u32(rva + 160), contextRva = u32(rva + 164);
                contextFound = contextSize > 0 && quint64(contextRva) + contextSize <= quint64(bytes.size());
            }
        if (!contextFound)
            return 8;
    }
    std::fprintf(stderr, "Crash context probe passed: 3 dumps with exception code and saved CPU context.\n");
    return 0;
}
