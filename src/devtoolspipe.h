#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>

#include <functional>

// Chromium's DevTools protocol at the browser level (all targets: service workers too),
// through a pipe inside CID's own process (--remote-debugging-pipe), so no port other
// programs could reach is opened. Tabs use their own page-level channel (WebView).
class DevToolsPipe : public QObject
{
    Q_OBJECT
public:
    static DevToolsPipe *instance();

    // Before Chromium starts: creates the pipe and returns the flags that hand it over.
    // Empty if it can't be created (then nothing here works).
    QByteArray prepare();
    // After Chromium has started: begins reading its messages.
    void start();
    bool isRunning() const { return m_running; }

    using Callback = std::function<void(bool ok, const QJsonObject &result)>;
    // A command to the browser, or to an attached target (sessionId).
    void send(const QString &method, const QJsonObject &params = {}, const QString &sessionId = {},
              Callback done = {});

signals:
    void event(const QString &method, const QJsonObject &params, const QString &sessionId);

private:
    DevToolsPipe() = default;
    void received(const QByteArray &message);

    void *m_toChromium = nullptr;     // our end: we write
    void *m_fromChromium = nullptr;   // our end: we read
    void *m_chromiumReads = nullptr;  // Chromium's ends
    void *m_chromiumWrites = nullptr;
    bool m_running = false;
    int m_nextId = 1;
    QHash<int, Callback> m_calls;
};
