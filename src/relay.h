#pragma once

#include <QObject>

#include <atomic>

class QTcpServer;

// Local SOCKS5 relay. Chromium doesn't apply live proxy changes reliably (some
// requests keep using the old settings), so CID gives it a single fixed proxy,
// this relay, and the relay decides per connection:
//   Direct  → connects straight to the site (VPN off)
//   Tunnel  → hands it to the VPN tunnel (wireproxy, another SOCKS5 proxy)
//   Hold    → holds it until the outcome is known (VPN connecting)
//   Blocked → rejects it (VPN down: nothing leaves without the VPN)
// On mode change it closes connections opened under the previous mode, so none
// stays alive outside the tunnel (or inside, when turning it off).
//
// Runs in its own thread; public methods can be called from any thread.
class SocksRelay : public QObject
{
    Q_OBJECT
public:
    enum class Mode { Direct, Tunnel, Hold, Blocked };

    static SocksRelay *instance(); // starts the relay on first use
    static void shutdown();        // on application exit

    quint16 port() const { return m_port; }
    void setMode(Mode mode, quint16 tunnelPort = 0);

    Mode mode() const { return Mode(m_mode.load()); }
    quint16 tunnelPort() const { return m_tunnelPort.load(); }
    int generation() const { return m_generation.load(); }

private:
    SocksRelay() = default;
    void listen();
    void accept();
    void applyMode();

    QTcpServer *m_server = nullptr;
    quint16 m_port = 0;
    std::atomic<int> m_mode{int(Mode::Direct)};
    std::atomic<quint16> m_tunnelPort{0};
    std::atomic<int> m_generation{0}; // bumped on every mode change
};
