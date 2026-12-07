#include "devtoolspipe.h"
#include "engine.h"

#include <QCoreApplication>
#include <QJsonDocument>

#include <thread>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

#ifdef Q_OS_WIN
bool writeAll(void *handle, const QByteArray &data)
{
    const char *p = data.constData();
    qsizetype left = data.size();
    while (left > 0) {
        DWORD written = 0;
        if (!WriteFile(static_cast<HANDLE>(handle), p, DWORD(left), &written, nullptr))
            return false;
        p += written;
        left -= written;
    }
    return true;
}

qsizetype readSome(void *handle, char *buffer, qsizetype size)
{
    DWORD read = 0;
    return ReadFile(static_cast<HANDLE>(handle), buffer, DWORD(size), &read, nullptr) ? qsizetype(read) : -1;
}
#else
bool writeAll(void *fd, const QByteArray &data)
{
    const char *p = data.constData();
    qsizetype left = data.size();
    while (left > 0) {
        const ssize_t written = ::write(int(reinterpret_cast<intptr_t>(fd)), p, size_t(left));
        if (written <= 0)
            return false;
        p += written;
        left -= written;
    }
    return true;
}

qsizetype readSome(void *fd, char *buffer, qsizetype size)
{
    return ::read(int(reinterpret_cast<intptr_t>(fd)), buffer, size_t(size));
}
#endif

} // namespace

DevToolsPipe *DevToolsPipe::instance()
{
    static auto *pipe = new DevToolsPipe;
    return pipe;
}

QByteArray DevToolsPipe::prepare()
{
#ifdef Q_OS_WIN
    HANDLE chromiumReads = nullptr, toChromium = nullptr, fromChromium = nullptr, chromiumWrites = nullptr;
    if (!CreatePipe(&chromiumReads, &toChromium, nullptr, 1 << 20))
        return {};
    if (!CreatePipe(&fromChromium, &chromiumWrites, nullptr, 1 << 20)) {
        CloseHandle(chromiumReads);
        CloseHandle(toChromium);
        return {};
    }
    const auto number = [](HANDLE h) { return QByteArray::number(quint64(reinterpret_cast<quintptr>(h))); };
#else
    // Outside Windows Chromium ignores --remote-debugging-io-pipes: it always reads
    // commands from fd 3 and writes to fd 4. Its ends go there, and ours above them.
    // Otherwise Chromium would write to whatever fd 4 is (with fds handed out in order,
    // our own write end: it read its replies back as commands, forever).
    constexpr int kChromiumReads = 3, kChromiumWrites = 4;
    if (fcntl(kChromiumReads, F_GETFD) != -1 || fcntl(kChromiumWrites, F_GETFD) != -1)
        return {}; // taken by something else
    int in[2], out[2];
    if (::pipe(in) != 0)
        return {};
    if (::pipe(out) != 0) {
        ::close(in[0]);
        ::close(in[1]);
        return {};
    }
    // Every end above fd 4 first, so moving one into 3 or 4 never closes another.
    for (int *fd : {&in[0], &in[1], &out[0], &out[1]}) {
        const int moved = fcntl(*fd, F_DUPFD_CLOEXEC, kChromiumWrites + 1);
        ::close(*fd);
        *fd = moved;
    }
    const bool placed = in[0] >= 0 && in[1] >= 0 && out[0] >= 0 && out[1] >= 0
                        && dup2(in[0], kChromiumReads) == kChromiumReads
                        && dup2(out[1], kChromiumWrites) == kChromiumWrites;
    for (int fd : {in[0], out[1]})
        if (fd >= 0)
            ::close(fd);
    if (!placed) {
        for (int fd : {in[1], out[0], kChromiumReads, kChromiumWrites})
            if (fd >= 0)
                ::close(fd);
        return {};
    }
    void *chromiumReads = reinterpret_cast<void *>(intptr_t(kChromiumReads));
    void *toChromium = reinterpret_cast<void *>(intptr_t(in[1]));
    void *fromChromium = reinterpret_cast<void *>(intptr_t(out[0]));
    void *chromiumWrites = reinterpret_cast<void *>(intptr_t(kChromiumWrites));
#endif
    m_chromiumReads = chromiumReads;
    m_chromiumWrites = chromiumWrites;
    m_toChromium = toChromium;
    m_fromChromium = fromChromium;
    // With --remote-debugging-pipe Chromium tells pages it is automated (navigator.webdriver),
    // and Google then refuses to sign in ("this browser may not be secure"). The pipe is
    // CID's own, not automation: pages are told so.
    const QByteArray notAutomated = " --disable-blink-features=AutomationControlled";
#ifdef Q_OS_WIN
    return " --remote-debugging-pipe --remote-debugging-io-pipes=" + number(chromiumReads) + ',' + number(chromiumWrites)
           + notAutomated;
#else
    return " --remote-debugging-pipe" + notAutomated;
#endif
}

void DevToolsPipe::start()
{
    if (m_running || !m_fromChromium)
        return;
    m_running = true;
    // Messages are JSON, each ended by a NUL byte.
    std::thread([this, from = m_fromChromium] {
        QByteArray pending;
        char buffer[64 * 1024];
        for (;;) {
            const qsizetype n = readSome(from, buffer, sizeof buffer);
            if (n <= 0)
                break;
            pending.append(buffer, n);
            qsizetype end;
            while ((end = pending.indexOf('\0')) >= 0) {
                const QByteArray message = pending.left(end);
                pending.remove(0, end + 1);
                QMetaObject::invokeMethod(this, [this, message] { received(message); }, Qt::QueuedConnection);
            }
        }
    }).detach();
}

void DevToolsPipe::send(const QString &method, const QJsonObject &params, const QString &sessionId, Callback done)
{
    if (!m_running) {
        if (done)
            done(false, {});
        return;
    }
    const int id = m_nextId++;
    QJsonObject message{{QStringLiteral("id"), id}, {QStringLiteral("method"), method}};
    if (!params.isEmpty())
        message.insert(QStringLiteral("params"), params);
    if (!sessionId.isEmpty())
        message.insert(QStringLiteral("sessionId"), sessionId);
    if (done)
        m_calls.insert(id, std::move(done));
    writeAll(m_toChromium, QJsonDocument(message).toJson(QJsonDocument::Compact) + '\0');
}

void DevToolsPipe::received(const QByteArray &data)
{
    const QJsonObject message = QJsonDocument::fromJson(data).object();
    if (message.contains(QStringLiteral("id"))) {
        Callback done = m_calls.take(message.value(QStringLiteral("id")).toInt());
        if (done)
            done(!message.contains(QStringLiteral("error")),
                 message.value(message.contains(QStringLiteral("error")) ? QStringLiteral("error")
                                                                         : QStringLiteral("result")).toObject());
        return;
    }
    emit event(message.value(QStringLiteral("method")).toString(), message.value(QStringLiteral("params")).toObject(),
               message.value(QStringLiteral("sessionId")).toString());
}
