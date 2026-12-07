#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QUrl>

#include "include/cef_app.h"

#include <functional>

// Chromium, through CEF: start-up, the message loop and shutdown.
//
// CEF runs on Qt's main thread: its message loop is driven from Qt's
// (external_message_pump), so CEF's UI-thread callbacks run on the Qt thread and may use
// Qt directly. Requests (ad blocking, the cid: scheme) arrive on CEF's IO thread.
namespace Engine {

// Before start(): how the process was launched (Windows: instance and sandbox info from
// the bootstrap; Linux: argc/argv).
void setMainArgs(void *instanceOrArgv, int argc, void *sandboxInfo);
CefMainArgs mainArgs();

// Chromium command-line flags, "--a --b=c" (appended to those set by CID).
void setChromiumFlags(const QByteArray &flags);

// Starts Chromium. Returns false if another CID is already running with the same profile:
// the command line has been passed to it (see setRelaunchHandler) and this one must exit.
bool start();
bool isRunning();

// Called in the running CID when CID is launched again (with its arguments).
void setRelaunchHandler(std::function<void(const QStringList &args)> handler);

// A page Chromium opened in a window of its own (Chrome style: an extension's welcome or
// options page, chrome://extensions links…). CID closes those windows: the page goes to
// this handler instead, to open as a tab.
void setStrayPageHandler(std::function<void(const QUrl &url)> handler);

// After the last window: waits for the browsers to close and stops Chromium.
void shutdown();

// Browsers alive (shutdown waits for them).
void browserCreated();
void browserClosed();

// Folder with CEF's data (profiles, cache).
QString dataPath();

// With CID_TRACE=<file>: "<ms since the process started> <what>" appended to it, to see where
// start-up time goes.
void trace(const char *what);
void trace(const QString &what);

} // namespace Engine
