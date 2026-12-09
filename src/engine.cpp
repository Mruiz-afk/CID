#include "engine.h"
#include "cidscheme.h"
#include "devtoolspipe.h"
#include "language.h"
#include "qtcef.h"
#include "relay.h"
#include "settings.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QPointer>
#include <QWidget>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include "include/cef_app.h"
#include "include/cef_browser_process_handler.h"
#include "include/cef_client.h"

#include <cstdio>
#include <set>

#ifdef Q_OS_WIN
#include <windows.h>
#endif
#ifdef Q_OS_LINUX
#include <QFile>
#include <QHash>
#include <csignal>
#include <unistd.h>
#include <glib.h>
#endif

namespace {

void *g_instanceOrArgv = nullptr;
int g_argc = 0;
void *g_sandboxInfo = nullptr;
QByteArray g_flags;
bool g_running = false;
int g_browsers = 0;
std::function<void(const QStringList &)> g_relaunch;
std::function<void(const QUrl &)> g_strayPage;

// Runs CefDoMessageLoopWork when CEF asks for it (OnScheduleMessagePumpWork, from any
// thread), plus a slow safety tick. Never re-entered: a nested Qt event loop (a dialog
// opened from a CEF callback) would otherwise call into CEF from inside CEF.
class Pump : public QObject
{
public:
    Pump()
    {
        m_timer.setSingleShot(true);
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QTimer::timeout, this, &Pump::work);
        m_safety.setInterval(1000 / 30);
        connect(&m_safety, &QTimer::timeout, this, &Pump::work);
        m_safety.start();
    }

    // From CEF, on any thread.
    void schedule(qint64 delayMs)
    {
        QMetaObject::invokeMethod(this, [this, delayMs] {
            const int ms = int(std::clamp<qint64>(delayMs, 0, 1000 / 30));
            if (!m_timer.isActive() || m_timer.remainingTime() > ms)
                m_timer.start(ms);
        }, Qt::QueuedConnection);
    }

    void work()
    {
        if (m_working)
            return;
        m_working = true;
        CefDoMessageLoopWork();
        m_working = false;
    }

private:
    QTimer m_timer;
    QTimer m_safety;
    bool m_working = false;
};

Pump *g_pump = nullptr;

#ifdef Q_OS_LINUX
// The id of the newest source in GLib's default context (ids only grow).
guint lastGlibSource()
{
    GSource *probe = g_idle_source_new();
    const guint id = g_source_attach(probe, nullptr);
    g_source_destroy(probe);
    g_source_unref(probe);
    return id;
}

// Chromium's UI message pump (MessagePumpGlib) puts its work source in GLib's default
// context, which Qt's event loop runs. With CEF's external pump that source never does
// anything (CEF runs the work, from CefDoMessageLoopWork), yet it always says it's ready:
// Qt's loop never slept, a whole core even when idle. It's the one source CefInitialize
// adds at G_PRIORITY_DEFAULT_IDLE; its others (fd watches, the Wayland connection) stay.
void dropChromiumWorkSource(guint lastBefore)
{
    const guint last = lastGlibSource();
    for (guint id = lastBefore + 1; id < last; ++id) {
        GSource *source = g_main_context_find_source_by_id(nullptr, id);
        if (source && g_source_get_priority(source) == G_PRIORITY_DEFAULT_IDLE)
            g_source_destroy(source); // Chromium keeps its reference and destroys it again at exit
    }
}
#endif

// A window Chrome opens on its own (Chrome style), for instance to show "extension added"
// next to its toolbar after an install from the Web Store, or for a page an extension
// opens. CID has no such windows: it is hidden, its page (if it is one) goes to a tab,
// and it is closed. Not right away: closing it while it is being set up ends Chromium.
class StrayClient : public CefClient, public CefLifeSpanHandler, public CefDisplayHandler
{
public:
    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }

    void OnAfterCreated(CefRefPtr<CefBrowser> browser) override
    {
        Engine::browserCreated();
        m_browser = browser;
        m_previous = QApplication::activeWindow();
        hide();
        // Chrome shows it after this: hidden again until it closes.
        auto *timer = new QTimer;
        timer->setInterval(50);
        QObject::connect(timer, &QTimer::timeout, timer, [this, timer, ticks = 0]() mutable {
            hide();
            if (++ticks == kCloseAfterMs / 50) {
                timer->deleteLater();
                if (m_browser)
                    m_browser->GetHost()->CloseBrowser(true);
            }
        });
        timer->start();
    }

    void OnBeforeClose(CefRefPtr<CefBrowser>) override
    {
        m_browser = nullptr;
        Engine::browserClosed();
    }

    void OnAddressChange(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame, const CefString &address) override
    {
        const QUrl url = urlFromCef(address);
        if (m_opened || !frame->IsMain() || !isPage(url))
            return;
        m_opened = true;
        if (g_strayPage)
            QTimer::singleShot(0, qApp, [url] { g_strayPage(url); });
    }

private:
    static constexpr int kCloseAfterMs = 2000;

    static bool isPage(const QUrl &url)
    {
        const QString s = url.toString();
        return url.isValid() && !s.isEmpty() && s != QLatin1String("about:blank")
               && !s.startsWith(QLatin1String("chrome://newtab")) && !s.startsWith(QLatin1String("chrome://new-tab-page"));
    }

    // The window and those it owns (the "added" bubble).
    void hide()
    {
#ifdef Q_OS_WIN
        HWND hwnd = m_browser ? m_browser->GetHost()->GetWindowHandle() : nullptr;
        if (!hwnd)
            return;
        HWND root = GetAncestor(hwnd, GA_ROOT);
        const bool hadFocus = GetForegroundWindow() == root;
        ShowWindow(root, SW_HIDE);
        if (hadFocus && m_previous) // the focus back to CID's window
            m_previous->activateWindow();
        EnumThreadWindows(GetWindowThreadProcessId(root, nullptr), [](HWND w, LPARAM root) -> BOOL {
            if (GetWindow(w, GW_OWNER) == reinterpret_cast<HWND>(root) && IsWindowVisible(w))
                ShowWindow(w, SW_HIDE);
            return TRUE;
        }, reinterpret_cast<LPARAM>(root));
#endif
    }

    CefRefPtr<CefBrowser> m_browser;
    QPointer<QWidget> m_previous;
    bool m_opened = false;
    IMPLEMENT_REFCOUNTING(StrayClient);
};

class BrowserApp : public CefApp, public CefBrowserProcessHandler
{
public:
    CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override { return this; }
    CefRefPtr<CefClient> GetDefaultClient() override { return new StrayClient; }

    void OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> registrar) override { registerCidScheme(registrar); }

    void OnBeforeCommandLineProcessing(const CefString &processType, CefRefPtr<CefCommandLine> cmd) override
    {
        if (!processType.empty())
            return;
        for (const QByteArray &flag : g_flags.split(' ')) {
            if (!flag.startsWith("--"))
                continue;
            const qsizetype eq = flag.indexOf('=');
            const std::string name = flag.mid(2, eq < 0 ? -1 : eq - 2).toStdString();
            if (eq < 0) {
                cmd->AppendSwitch(name);
                continue;
            }
            std::string value = flag.mid(eq + 1).toStdString();
            // Lists of features: added to the ones CEF has set already, not in their place
            // (CEF turns off features it doesn't support; without that, Chromium crashes).
            static const std::set<std::string> lists{"enable-features", "disable-features",
                                                     "enable-blink-features", "disable-blink-features"};
            if (lists.count(name) && cmd->HasSwitch(name)) {
                const std::string current = cmd->GetSwitchValue(name).ToString();
                if (!current.empty())
                    value = current + ',' + value;
            }
            cmd->AppendSwitchWithValue(name, value);
        }
    }

    void OnScheduleMessagePumpWork(int64_t delayMs) override
    {
        if (g_pump)
            g_pump->schedule(delayMs);
    }

    bool OnAlreadyRunningAppRelaunch(CefRefPtr<CefCommandLine> cmd, const CefString &) override
    {
        CefCommandLine::ArgumentList args;
        cmd->GetArguments(args);
        QStringList list;
        for (const CefString &a : args)
            list << fromCef(a);
        if (cmd->HasSwitch("private"))
            list.prepend(QStringLiteral("--private"));
        if (g_relaunch)
            g_relaunch(list);
        return true;
    }

private:
    IMPLEMENT_REFCOUNTING(BrowserApp);
};

CefRefPtr<BrowserApp> g_app;

} // namespace

namespace Engine {

void setMainArgs(void *instanceOrArgv, int argc, void *sandboxInfo)
{
    g_instanceOrArgv = instanceOrArgv;
    g_argc = argc;
    g_sandboxInfo = sandboxInfo;
}

CefMainArgs mainArgs()
{
#ifdef Q_OS_WIN
    return CefMainArgs(static_cast<HINSTANCE>(g_instanceOrArgv));
#else
    return CefMainArgs(g_argc, static_cast<char **>(g_instanceOrArgv));
#endif
}

void setChromiumFlags(const QByteArray &flags)
{
    g_flags = flags;
}

void setRelaunchHandler(std::function<void(const QStringList &)> handler)
{
    g_relaunch = std::move(handler);
}

void setStrayPageHandler(std::function<void(const QUrl &)> handler)
{
    g_strayPage = std::move(handler);
}

QString dataPath()
{
    return dataPath(QStringLiteral("Chromium"), QStandardPaths::AppLocalDataLocation);
}

bool start()
{
    if (g_running)
        return true;
    // Everything goes through the relay, a fixed proxy (see relay.h).
    g_flags += " --proxy-server=socks5://127.0.0.1:" + QByteArray::number(SocksRelay::instance()->port());

    CefSettings settings;
    settings.no_sandbox = g_sandboxInfo == nullptr;
    settings.external_message_pump = true;
    settings.multi_threaded_message_loop = false;
    const QString root = dataPath();
    QDir().mkpath(root);
    CefString(&settings.root_cache_path) = toCef(QDir::toNativeSeparators(root));
    CefString(&settings.locale) = toCef(BrowserLanguage::active());
    CefString(&settings.accept_language_list) = toCef(BrowserLanguage::acceptLanguage());
    settings.background_color = kPageBackground;
    // The benchmark (tools/bench) drives CID through DevTools.
    settings.remote_debugging_port = qEnvironmentVariableIntValue("CID_REMOTE_DEBUGGING");
    // CID_CEF_LOG=<file>: Chromium's log, to it.
    const QString log = qEnvironmentVariable("CID_CEF_LOG");
    settings.log_severity = log.isEmpty() ? LOGSEVERITY_DISABLE : LOGSEVERITY_INFO;
    if (!log.isEmpty())
        CefString(&settings.log_file) = toCef(QDir::toNativeSeparators(log));

    g_pump = new Pump;
    g_app = new BrowserApp;
#ifdef Q_OS_LINUX
    const guint lastSourceBefore = lastGlibSource();
#endif
    trace("CefInitialize");
    if (!CefInitialize(mainArgs(), settings, g_app, g_sandboxInfo)) {
        delete g_pump;
        g_pump = nullptr;
        return false;
    }
#ifdef Q_OS_LINUX
    dropChromiumWorkSource(lastSourceBefore);
#endif
    g_running = true;
    trace("CefInitialize done");
    DevToolsPipe::instance()->start();
    return true;
}

bool isRunning()
{
    return g_running;
}

void browserCreated()
{
    ++g_browsers;
}

void browserClosed()
{
    --g_browsers;
}

#ifdef Q_OS_LINUX
// Ends Chromium's GPU process (a child of this one). Once the pages are closed it has
// nothing left to draw, but while CEF shuts down the windows it drew into go away under
// it, and it crashed on them (a core dump at every exit). Killed, it leaves none.
static void killGpuProcess()
{
    // Parent of each process; the GPU one is not a direct child (a launcher sits between).
    QHash<pid_t, pid_t> parents;
    QList<pid_t> gpu;
    for (const QString &entry : QDir(QStringLiteral("/proc")).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool number = false;
        const pid_t pid = entry.toInt(&number);
        if (!number)
            continue;
        QFile stat(QStringLiteral("/proc/%1/stat").arg(entry));
        if (!stat.open(QIODevice::ReadOnly))
            continue;
        // "pid (name) state ppid ...": the name may hold spaces, the fields after it don't.
        const QByteArray line = stat.readAll();
        const QList<QByteArray> fields = line.mid(line.lastIndexOf(')') + 2).split(' ');
        if (fields.size() < 2)
            continue;
        parents.insert(pid, pid_t(fields.at(1).toInt()));
        QFile cmdline(QStringLiteral("/proc/%1/cmdline").arg(entry));
        if (cmdline.open(QIODevice::ReadOnly) && cmdline.readAll().contains("--type=gpu-process"))
            gpu << pid;
    }
    const pid_t self = getpid();
    for (const pid_t pid : gpu) {
        pid_t p = pid;
        for (int depth = 0; depth < 4 && p > 1 && p != self; ++depth)
            p = parents.value(p);
        if (p == self && kill(pid, SIGKILL) == 0)
            trace(QStringLiteral("GPU process %1 ended").arg(pid));
    }
}
#endif

void shutdown()
{
    if (!g_running)
        return;
    // Let CEF finish closing the browsers (they close asynchronously).
    for (int i = 0; i < 300 && g_browsers > 0; ++i) {
        CefDoMessageLoopWork();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        QThread::msleep(10);
    }
#ifdef Q_OS_LINUX
    if (g_browsers == 0)
        killGpuProcess();
#endif
    delete g_pump;
    g_pump = nullptr;
    CefShutdown();
    g_app = nullptr;
    g_running = false;
}


void trace(const char *what)
{
    static FILE *out = [] {
        const QByteArray path = qgetenv("CID_TRACE");
        return path.isEmpty() ? nullptr : fopen(path.constData(), "a");
    }();
    if (!out)
        return;
#ifdef Q_OS_WIN
    FILETIME created, exited, kernel, user, now;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    GetSystemTimeAsFileTime(&now);
    auto ticks = [](const FILETIME &t) { return (qint64(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    const qint64 ms = (ticks(now) - ticks(created)) / 10000;
#else
    static QElapsedTimer clock = [] { QElapsedTimer t; t.start(); return t; }();
    const qint64 ms = clock.elapsed();
#endif
    fprintf(out, "%6lld ms  %s\n", static_cast<long long>(ms), what);
    fflush(out);
}

void trace(const QString &what)
{
    trace(what.toUtf8().constData());
}

} // namespace Engine
