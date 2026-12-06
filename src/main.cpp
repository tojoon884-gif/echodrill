#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QLibraryInfo>
#include <QLoggingCategory>
#include <QSettings>
#include <QTimer>
#include <QVersionNumber>

#include "mainwindow.h"

#ifdef Q_OS_UNIX
#include <unistd.h>
#include <string>
#include <thread>
#endif

// Prefer Qt's FFmpeg media backend when it is installed: it seeks more precisely
// than GStreamer and avoids GStreamer's GLib warnings. Must run before any
// multimedia object is created. A QT_MEDIA_BACKEND already set by the user wins.
static QString chooseMediaBackend() {
    const QByteArray preset = qgetenv("QT_MEDIA_BACKEND");
    if (!preset.isEmpty()) return QString::fromLocal8Bit(preset) + " (from QT_MEDIA_BACKEND)";

    // Qt 6.4's FFmpeg backend was a technology preview: it crashes on some files
    // and ignores the decoding settings below. Only prefer FFmpeg from Qt 6.5 on.
    if (QLibraryInfo::version() < QVersionNumber(6, 5, 0))
        return "Qt default (Qt " + QLibraryInfo::version().toString() + " is too old for FFmpeg)";

    const QDir dir(QLibraryInfo::path(QLibraryInfo::PluginsPath) + "/multimedia");
    const QStringList ffmpeg = dir.entryList({"*ffmpegmediaplugin*"}, QDir::Files);
    if (!ffmpeg.isEmpty()) {
        qputenv("QT_MEDIA_BACKEND", "ffmpeg");
        return "ffmpeg";
    }
    return "Qt default (FFmpeg plugin not found)";
}

// Decode on the CPU by default. GPU (VAAPI) decoding can crash on older
// codecs such as MPEG-4/Xvid in .avi files, and CPU decoding of subtitle-sized
// clips is cheap. Set QT_FFMPEG_DECODING_HW_DEVICE_TYPES yourself (e.g. "vaapi")
// to turn GPU decoding back on.
static QString chooseDecoding() {
    const QByteArray preset = qgetenv("QT_FFMPEG_DECODING_HW_DEVICE_TYPES");
    if (!preset.isEmpty()) return "hardware list: " + QString::fromLocal8Bit(preset) + " (from environment)";
    qputenv("QT_FFMPEG_DECODING_HW_DEVICE_TYPES", ",");  // empty list = no hardware decoders
    return "CPU (software)";
}

// FFmpeg prints file details ("Input #0, avi ...", stream lists) and decoder
// chatter straight to the terminal, and Qt offers no switch for that. So stderr
// is passed through a pipe and those lines are dropped; everything else
// (real errors included) still reaches the terminal.
// Run with ECHODRILL_VERBOSE=1 to see every message.
static bool verbose() { return qEnvironmentVariableIntValue("ECHODRILL_VERBOSE") != 0; }

#ifdef Q_OS_UNIX
static void filterStderr() {
    int fds[2];
    if (pipe(fds) != 0) return;
    const int terminal = dup(STDERR_FILENO);
    if (terminal < 0 || dup2(fds[1], STDERR_FILENO) < 0) {
        close(fds[0]);
        close(fds[1]);
        if (terminal >= 0) close(terminal);
        return;
    }
    close(fds[1]);

    std::thread([in = fds[0], terminal] {
        auto startsWith = [](const std::string& s, const char* p) { return s.rfind(p, 0) == 0; };
        bool inDump = false;  // inside an "Input #0 ..." block (its lines are indented)
        auto keep = [&](const std::string& line) {
            if (startsWith(line, "Input #") || startsWith(line, "Output #")) { inDump = true; return false; }
            if (inDump && (startsWith(line, " ") || startsWith(line, "\t"))) return false;
            inDump = false;
            if (startsWith(line, "[") && line.find(" @ 0x") != std::string::npos) return false;  // [mpeg4 @ 0x...] decoder notes
            if (line.find("AVPacket with pts == AV_NOPTS_VALUE") != std::string::npos) return false;
            if (startsWith(line, "qt.multimedia")) return false;
            if (startsWith(line, "qt.qpa.services")) return false;  // desktop-portal app ID notice (harmless)
            return true;
        };
        std::string buf;
        char chunk[4096];
        for (;;) {
            const ssize_t n = read(in, chunk, sizeof chunk);
            if (n <= 0) break;
            buf.append(chunk, size_t(n));
            size_t end;
            while ((end = buf.find('\n')) != std::string::npos) {
                const std::string line = buf.substr(0, end + 1);
                buf.erase(0, end + 1);
                if (keep(line)) (void)!write(terminal, line.data(), line.size());
            }
        }
    }).detach();
}
#endif

int main(int argc, char* argv[]) {
#ifdef Q_OS_UNIX
    if (!verbose()) filterStderr();
#endif
    const QString backend = chooseMediaBackend() + ", decoding: " + chooseDecoding();

    QApplication app(argc, argv);
    // Qt Multimedia's own notes ("Using Qt multimedia with FFmpeg ...", "No HW decoder found").
    // Video errors still show in the status bar. QT_LOGGING_RULES, if set, wins over this.
    // qt.qpa.services: "Failed to register with host portal" when the desktop already gave
    // this process an app ID. Harmless; the window icon is set directly below.
    if (!verbose()) QLoggingCategory::setFilterRules("qt.multimedia.*=false\nqt.qpa.services=false");
    QApplication::setOrganizationName("EchoDrill");
    QApplication::setApplicationName("EchoDrill");
    QApplication::setApplicationVersion("0.1");
    app.setProperty("mediaBackend", backend);
    QApplication::setDesktopFileName("echodrill");  // matches echodrill.desktop (taskbar icon on Linux)

    QIcon icon;
    for (int s : {16, 32, 48, 64, 128, 256, 512}) icon.addFile(QString(":/icons/echodrill-%1.png").arg(s), QSize(s, s));
    QApplication::setWindowIcon(icon);

    MainWindow w;
    w.show();

    // A file on the command line opens directly; otherwise ask with the Open dialog
    // (once the window is showing). Cancel leaves an empty window: use File → Open later.
    if (argc > 1) w.openVideo(QString::fromLocal8Bit(argv[1]));
    else QTimer::singleShot(0, &w, [&w] { w.chooseVideo(); });

    return app.exec();
}
