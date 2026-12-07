#include "browserwindow.h"
#include "renderer.h"
#include "defaultbrowser.h"
#include "devtoolspipe.h"
#include "engine.h"
#include "extensions.h"
#include "language.h"
#include "uilanguage.h"
#include "profile.h"
#include "style.h"

#include <QApplication>
#include <QFileInfo>
#include <QIcon>
#include <QPointer>
#include <QProcess>

#include "include/cef_app.h"

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif
#ifdef __GLIBC__
#include <malloc.h>
#endif

#include <string>
#include <vector>

namespace {

// Command-line arguments: URLs or files to open, and --private.
struct Arguments {
    QList<QUrl> urls;
    bool privateWindow = false;
};

Arguments parseArguments(const QStringList &args)
{
    Arguments parsed;
    for (const QString &arg : args) {
        if (arg == QLatin1String("--private")) {
            parsed.privateWindow = true;
            continue;
        }
        if (arg.startsWith(QLatin1Char('-')))
            continue;
        const QFileInfo file(arg);
        parsed.urls << (file.exists() ? QUrl::fromLocalFile(file.absoluteFilePath()) : BrowserWindow::urlFromInput(arg));
    }
    return parsed;
}

int cidMain(int argc, char *argv[])
{
    Engine::trace("cidMain");
#ifdef __GLIBC__
    // Less memory with glibc's malloc: by default it opens one arena per thread (up to 8
    // per core) and is slow to return freed memory to the system. With 2 arenas and early
    // trimming, pages use ~30% less. Chromium processes inherit it via the environment.
    mallopt(M_ARENA_MAX, 2);
    mallopt(M_TRIM_THRESHOLD, 128 * 1024);
    if (qEnvironmentVariableIsEmpty("MALLOC_ARENA_MAX"))
        qputenv("MALLOC_ARENA_MAX", "2");
    if (qEnvironmentVariableIsEmpty("MALLOC_TRIM_THRESHOLD_"))
        qputenv("MALLOC_TRIM_THRESHOLD_", "131072");
#endif

    // Chromium flags to reduce processes and unnecessary traffic. Any the user sets in
    // CID_CHROMIUM_FLAGS are appended after.
    // No --process-per-site: it puts every frame of a site (ad and analytics iframes too)
    // from all tabs in one renderer, which more than doubles the time to load several
    // heavy pages at once. The process limit alone keeps the count down.
    QByteArray flags = "--renderer-process-limit=6"
                       " --no-pings"
                       " --disable-domain-reliability"
                       // WebRTC (video calls) only via the proxy, which in CID is always the relay:
                       // with the VPN on it goes through the tunnel and can't leak the real IP.
                       // Without VPN it goes direct, but TCP only: video calls fall back to each
                       // service's TURN servers instead of connecting peer to peer.
                       " --force-webrtc-ip-handling-policy=disable_non_proxied_udp";
    // The name gives the data folders. CID_PROFILE=<name>: data of its own (settings,
    // history, Chromium's profile), so a test copy can run next to the CID in use.
    const QString profile = qEnvironmentVariable("CID_PROFILE");
    const QString appName = profile.isEmpty() ? QStringLiteral("CID") : QStringLiteral("CID-") + profile;
    QCoreApplication::setApplicationName(appName); // so settings can be read now
    BrowserLanguage::applyAtStartup();
#ifdef Q_OS_LINUX
    // Chromium puts its pages inside CID's window only on X11: Wayland has no way to put
    // one program's window inside another's (they would open as windows of their own).
    // On a Wayland desktop, Qt and Chromium both run on XWayland.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "xcb");
    flags += " --ozone-platform=x11";
#endif
    applyHardwareAccelerationAtStartup(flags);
    applyChromeStyleAtStartup();
    if (chromeStyleActive()) // extensions' service workers are reached through it
        flags += DevToolsPipe::instance()->prepare();
    const QByteArray userFlags = qgetenv("CID_CHROMIUM_FLAGS");
    if (!userFlags.isEmpty())
        flags += ' ' + userFlags;
    Engine::setChromiumFlags(flags);

    // Pages are native windows (Chromium's): the widgets next to them stay non-native.
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    QApplication app(argc, argv);
    QApplication::setApplicationName(appName); // QApplication resets it
    UiLanguage::install(); // before creating any window
    QApplication::setApplicationVersion(QStringLiteral(CID_VERSION));
    // Wayland: icon from cid.desktop. CID_APP_ID allows telling instances apart (e.g. tests).
    QApplication::setDesktopFileName(qEnvironmentVariable("CID_APP_ID", QStringLiteral("cid")));

    // CID launched again (a link from another program, the taskbar…): the running one
    // opens what was asked and this one exits.
    Engine::setStrayPageHandler(&BrowserWindow::openInNewTab);
    Engine::setRelaunchHandler([](const QStringList &args) {
        const Arguments parsed = parseArguments(args);
        if (parsed.urls.isEmpty()) {
            BrowserWindow::openWindow(parsed.privateWindow);
            return;
        }
        for (const QUrl &url : parsed.urls)
            BrowserWindow::openInNewTab(url);
    });
    if (!Engine::start())
        return 0;
    if (chromeStyleActive())
        Extensions::instance()->fixServiceWorkers();

    QIcon icon;
    for (int size : {16, 24, 32, 48, 64, 128, 256})
        icon.addFile(QStringLiteral(":/assets/icons/cid-%1.png").arg(size), QSize(size, size));
    QApplication::setWindowIcon(icon);
    QApplication::setStyle(new CidStyle); // same look on Linux and Windows, and loads faster
    DefaultBrowser::refreshRegistration(); // in case CID has moved to another folder

    const Arguments parsed = parseArguments(QApplication::arguments().mid(1));

    // The tabs left open last time (not in an incognito window), then those passed on the command line.
    int current = 0;
    const QList<QUrl> session = parsed.privateWindow ? QList<QUrl>() : BrowserWindow::savedSession(&current);

    auto *window = new BrowserWindow(parsed.privateWindow);
    window->runAfterFirstPaint([window = QPointer<BrowserWindow>(window), session, current, urls = parsed.urls] {
        Engine::trace("first paint");
        if (!window)
            return;
        if (session.isEmpty() && urls.isEmpty())
            window->newTab();
        for (qsizetype i = 0; i < session.size(); ++i)
            window->newTab(i == current && urls.isEmpty(), session.at(i));
        for (qsizetype i = 0; i < urls.size(); ++i)
            window->newTab(i == 0, urls.at(i));
        DefaultBrowser::askOnFirstRun(window); // only the first time CID is opened
    });
    Engine::trace("window show");
    window->show();

    const int rc = QApplication::exec();

    // Pages must be closed before the profile and Chromium.
    qDeleteAll(BrowserWindow::all());
    destroyPersistentProfile();
    Engine::shutdown();
    if (const QStringList *args = BrowserWindow::restartArgs())
        QProcess::startDetached(QCoreApplication::applicationFilePath(), *args);
    return rc;
}

} // namespace

#if defined(CID_SANDBOX)
// Windows with the sandbox: called by cid.dll (entry_win.cpp) in the browser process only,
// after CEF's bootstrap has set up the sandbox.
extern "C" __declspec(dllexport) int RunUi(HINSTANCE instance, void *sandboxInfo)
{
    Engine::setMainArgs(instance, 0, sandboxInfo);
    // argc/argv from the command line: in a DLL, the C runtime's are not this program's.
    int argc = 0;
    LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &argc);
    static std::vector<std::string> store;
    static std::vector<char *> argv;
    for (int i = 0; i < argc; ++i)
        store.push_back(QString::fromWCharArray(wargv[i]).toStdString());
    LocalFree(wargv);
    for (std::string &a : store)
        argv.push_back(a.data());
    argv.push_back(nullptr);
    return cidMain(argc, argv.data());
}
#else
int main(int argc, char *argv[])
{
    // Every Chromium subprocess is this same program: it stops here, before Qt starts.
#ifdef Q_OS_WIN
    Engine::setMainArgs(GetModuleHandle(nullptr), 0, nullptr);
#else
    Engine::setMainArgs(argv, argc, nullptr);
#endif
    const int code = CefExecuteProcess(Engine::mainArgs(), newSubprocessApp(), nullptr);
    if (code >= 0)
        return code;
    return cidMain(argc, argv);
}
#endif
