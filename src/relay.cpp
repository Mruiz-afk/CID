#include "relay.h"

#include <QHostAddress>
#include <QNetworkProxy>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QtEndian>

#include <utility>

namespace {

constexpr qint64 kReadBuffer = 256 * 1024;  // how much is read from one side at a time
constexpr qint64 kMaxPending = 1024 * 1024; // pending write on the other side: past this, wait
constexpr int kHandshakeTimeoutMs = 10000;
constexpr int kConnectTimeoutMs = 15000;
constexpr int kHoldTimeoutMs = 30000;

// SOCKS5 replies
constexpr char kOk = 0x00, kFailure = 0x01, kNotAllowed = 0x02, kHostUnreachable = 0x04,
               kRefused = 0x05, kCommandNotSupported = 0x07, kAddressNotSupported = 0x08;

QThread *g_thread = nullptr;
SocksRelay *g_relay = nullptr;

} // namespace

// A Chromium connection and its outgoing one (the site or the tunnel).
class RelayConnection : public QObject
{
public:
    RelayConnection(QTcpSocket *client, SocksRelay *relay)
        : QObject(relay)
        , m_relay(relay)
        , m_client(client)
    {
        m_client->setParent(this);
        m_client->setReadBufferSize(kReadBuffer);
        // No Nagle: Chromium disables it on its own sockets, and the relay must not add it back
        // (with Windows' delayed ACKs it costs up to 200 ms on small writes: TLS, HTTP/2 frames).
        m_client->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        m_timer.setSingleShot(true);
        connect(&m_timer, &QTimer::timeout, this, [this] { fail(kFailure); });
        connect(m_client, &QTcpSocket::readyRead, this, &RelayConnection::clientReadyRead);
        connect(m_client, &QTcpSocket::disconnected, this, &RelayConnection::clientGone);
        connect(m_client, &QTcpSocket::errorOccurred, this, &RelayConnection::clientGone);
        m_timer.start(kHandshakeTimeoutMs);
    }

    int generation() const { return m_generation; }
    bool isHeld() const { return m_state == State::Held; }
    bool isDispatched() const { return m_state > State::Held && m_state != State::Closed; }

    // Decides what to do with the connection based on the relay's current mode.
    void dispatch(SocksRelay::Mode mode, quint16 tunnelPort, int generation)
    {
        m_generation = generation;
        switch (mode) {
        case SocksRelay::Mode::Hold:
            m_state = State::Held;
            m_timer.start(kHoldTimeoutMs);
            break;
        case SocksRelay::Mode::Blocked:
            fail(kNotAllowed);
            break;
        case SocksRelay::Mode::Direct:
            connectUpstream(m_host, m_port, false);
            break;
        case SocksRelay::Mode::Tunnel:
            connectUpstream(QStringLiteral("127.0.0.1"), tunnelPort, true);
            break;
        }
    }

    void close() { teardown(false); }

private:
    enum class State { Handshake, Held, Connecting, TunnelGreeting, Piping, Closed };

    void clientReadyRead()
    {
        if (m_state == State::Piping)
            pump(m_client, m_upstream);
        else if (m_state == State::Handshake)
            handshake();
        else if (m_state != State::Closed) { // what Chromium sends before there's a destination
            m_buffer += m_client->readAll();
            if (m_buffer.size() > kReadBuffer) // a client that doesn't wait for the reply: drop it
                close();
        }
    }

    // SOCKS5 greeting and request from Chromium (CONNECT only, no authentication).
    void handshake()
    {
        m_buffer += m_client->readAll();
        if (m_buffer.size() > 1024) // greeting + SOCKS5 request easily fit
            return close();
        if (!m_greeted) {
            if (m_buffer.size() < 2 || m_buffer.size() < 2 + quint8(m_buffer[1]))
                return;
            if (m_buffer[0] != 5)
                return close();
            m_buffer.remove(0, 2 + quint8(m_buffer[1]));
            m_client->write(QByteArray("\x05\x00", 2)); // no authentication
            m_greeted = true;
        }
        if (m_buffer.size() < 5)
            return;
        if (m_buffer[0] != 5 || m_buffer[1] != 1)
            return fail(kCommandNotSupported);
        qsizetype end;
        switch (m_buffer[3]) {
        case 1: // IPv4
            end = 4 + 4;
            if (m_buffer.size() < end + 2)
                return;
            m_host = QHostAddress(qFromBigEndian<quint32>(m_buffer.constData() + 4)).toString();
            break;
        case 3: // hostname: resolved by whoever connects (the relay when direct, or the tunnel)
            end = 5 + quint8(m_buffer[4]);
            if (m_buffer.size() < end + 2)
                return;
            m_host = QString::fromLatin1(m_buffer.mid(5, end - 5));
            break;
        case 4: // IPv6
            end = 4 + 16;
            if (m_buffer.size() < end + 2)
                return;
            m_host = QHostAddress(reinterpret_cast<const quint8 *>(m_buffer.constData() + 4)).toString();
            break;
        default:
            return fail(kAddressNotSupported);
        }
        m_port = qFromBigEndian<quint16>(m_buffer.constData() + end);
        m_request = m_buffer.left(end + 2); // to replay it to the tunnel
        m_buffer.remove(0, end + 2);
        m_timer.stop();
        m_state = State::Held;
        dispatch(m_relay->mode(), m_relay->tunnelPort(), m_relay->generation());
    }

    void reply(char code)
    {
        // Address 0.0.0.0:0: Chromium doesn't use it.
        const char bytes[] = {5, code, 0, 1, 0, 0, 0, 0, 0, 0};
        m_client->write(bytes, sizeof bytes);
    }

    void fail(char code)
    {
        if (m_state == State::Closed)
            return;
        if (m_client && m_state != State::Handshake && m_state != State::Piping)
            reply(code);
        teardown(true);
    }

    // Both sides closed, and the connection goes. replied: Chromium's side gets what was
    // written to it (the reply) first.
    void teardown(bool replied)
    {
        m_state = State::Closed;
        m_timer.stop();
        if (m_upstream)
            m_upstream->abort();
        if (m_client)
            replied ? m_client->disconnectFromHost() : m_client->abort();
        deleteLater();
    }

    void connectUpstream(const QString &host, quint16 port, bool tunnel)
    {
        m_state = State::Connecting;
        m_tunnel = tunnel;
        m_upstream = new QTcpSocket(this);
        m_upstream->setProxy(QNetworkProxy::NoProxy); // never through the application proxy
        m_upstream->setReadBufferSize(kReadBuffer);
        connect(m_upstream, &QTcpSocket::connected, this, &RelayConnection::upstreamConnected);
        connect(m_upstream, &QTcpSocket::readyRead, this, &RelayConnection::upstreamReadyRead);
        connect(m_upstream, &QTcpSocket::disconnected, this, &RelayConnection::upstreamGone);
        connect(m_upstream, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
            if (m_state == State::Connecting)
                fail(error == QAbstractSocket::ConnectionRefusedError ? kRefused : kHostUnreachable);
            else
                upstreamGone();
        });
        m_upstream->connectToHost(host, port); // with a hostname: Qt resolves and tries its addresses
        m_timer.start(kConnectTimeoutMs);
    }

    void upstreamConnected()
    {
        m_upstream->setSocketOption(QAbstractSocket::LowDelayOption, 1); // see the constructor
        if (m_tunnel) { // the tunnel is SOCKS5 too: its own greeting, then Chromium's request
            m_state = State::TunnelGreeting;
            m_upstream->write(QByteArray("\x05\x01\x00", 3));
            return;
        }
        reply(kOk);
        startPiping();
    }

    void upstreamReadyRead()
    {
        if (m_state == State::Piping) {
            pump(m_upstream, m_client);
        } else if (m_state == State::TunnelGreeting && m_upstream->bytesAvailable() >= 2) {
            if (m_upstream->read(2) != QByteArray("\x05\x00", 2))
                return fail(kFailure);
            m_upstream->write(m_request); // its reply reaches Chromium as is
            startPiping();
        }
    }

    void startPiping()
    {
        m_timer.stop();
        m_state = State::Piping;
        if (!m_buffer.isEmpty())
            m_upstream->write(std::exchange(m_buffer, {}));
        connect(m_client, &QTcpSocket::bytesWritten, this, [this] { pump(m_upstream, m_client); });
        connect(m_upstream, &QTcpSocket::bytesWritten, this, [this] { pump(m_client, m_upstream); });
        pump(m_client, m_upstream);
        pump(m_upstream, m_client);
    }

    // Moves data from one side to the other buffering at most kMaxPending: if the
    // destination is slow, stop reading and the source's TCP throttles by itself.
    static void pump(QTcpSocket *from, QTcpSocket *to)
    {
        while (from && to && from->bytesAvailable() > 0 && to->bytesToWrite() < kMaxPending)
            to->write(from->read(kReadBuffer));
    }

    void clientGone()
    {
        if (m_state == State::Closed)
            return;
        if (m_state != State::Piping)
            return close();
        pump(m_client, m_upstream);
        m_upstream->disconnectFromHost(); // flushes pending data and closes
        finishIfDone();
    }

    void upstreamGone()
    {
        if (m_state == State::Closed)
            return;
        if (m_state != State::Piping)
            return fail(kFailure);
        pump(m_upstream, m_client);
        m_client->disconnectFromHost();
        finishIfDone();
    }

    void finishIfDone()
    {
        const auto closed = [](QTcpSocket *s) { return !s || s->state() == QAbstractSocket::UnconnectedState; };
        if (closed(m_client) && closed(m_upstream))
            close();
        else if (!m_timer.isActive()) // so a half-closed side doesn't hang
            m_timer.start(kConnectTimeoutMs);
    }

    SocksRelay *m_relay;
    QPointer<QTcpSocket> m_client;
    QPointer<QTcpSocket> m_upstream;
    State m_state = State::Handshake;
    bool m_greeted = false;
    bool m_tunnel = false;
    int m_generation = -1;
    QString m_host;
    quint16 m_port = 0;
    QByteArray m_request;
    QByteArray m_buffer;
    QTimer m_timer;
};

SocksRelay *SocksRelay::instance()
{
    if (!g_relay) {
        g_thread = new QThread;
        g_thread->setObjectName(QStringLiteral("CID relay"));
        g_relay = new SocksRelay;
        g_relay->moveToThread(g_thread);
        g_thread->start();
        QMetaObject::invokeMethod(g_relay, &SocksRelay::listen, Qt::BlockingQueuedConnection);
    }
    return g_relay;
}

void SocksRelay::shutdown()
{
    if (!g_relay)
        return;
    QMetaObject::invokeMethod(g_relay, [] {
        delete g_relay; // in its thread: closes the server and the connections
        g_relay = nullptr;
    }, Qt::BlockingQueuedConnection);
    g_thread->quit();
    g_thread->wait();
    delete g_thread;
    g_thread = nullptr;
}

void SocksRelay::listen()
{
    m_server = new QTcpServer(this);
    m_server->setProxy(QNetworkProxy::NoProxy);
    m_server->setMaxPendingConnections(256);
    m_server->listen(QHostAddress::LocalHost, 0);
    m_port = m_server->serverPort();
    connect(m_server, &QTcpServer::pendingConnectionAvailable, this, &SocksRelay::accept);
}

void SocksRelay::accept()
{
    while (QTcpSocket *client = m_server->nextPendingConnection())
        new RelayConnection(client, this);
}

void SocksRelay::setMode(Mode mode, quint16 tunnelPort)
{
    if (m_mode.load() == int(mode) && m_tunnelPort.load() == tunnelPort)
        return;
    m_tunnelPort = tunnelPort;
    m_mode = int(mode);
    ++m_generation;
    QMetaObject::invokeMethod(this, &SocksRelay::applyMode, Qt::QueuedConnection);
}

void SocksRelay::applyMode()
{
    const int current = m_generation.load();
    for (QObject *child : children()) {
        auto *c = dynamic_cast<RelayConnection *>(child);
        if (!c || c->generation() == current)
            continue;
        if (c->isHeld()) // was waiting to see whether the VPN connected
            c->dispatch(mode(), tunnelPort(), current);
        else if (c->isDispatched())
            c->close();
    }
}
