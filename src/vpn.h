#pragma once

#include <QList>
#include <QObject>
#include <QString>

#include <atomic>

class QNetworkAccessManager;
class QProcess;
class QTimer;

// Browser-only VPN. A userspace WireGuard tunnel (wireproxy, no root) provides a
// local SOCKS5 proxy and CID's relay (relay.h) sends all browser traffic through it;
// the rest of the system is unaffected. Site hostnames travel over SOCKS5, so no DNS
// queries leak outside the tunnel either.
//
// If the tunnel drops while the VPN is on, the relay blocks connections: pages fail
// instead of loading without the VPN (kill switch).
class Vpn : public QObject
{
    Q_OBJECT
public:
    enum class State { Off, Connecting, On, Error };

    static Vpn *instance();

    // Starts the VPN if it was left on in the previous session.
    void start();

    State state() const { return m_state; }
    QString statusText() const { return m_status; } // for the tooltip

    // Two kinds of server:
    //  - Tor: built in, one per country (Tor picks an exit in that country). Free and
    //    no account needed, but slower.
    //  - WireGuard: imported by the user (.conf from ProtonVPN, Mullvad…).
    struct Server {
        QString id;
        QString country; // ISO code (NL, JP…) or empty (Tor: any country; WireGuard: not known yet)
        QString label;   // country name, or the file name
        bool tor = false;
    };
    QList<Server> servers() const;
    QString currentServer() const;
    // Imports a .conf and selects it. Returns an error message, or empty.
    QString addServer(const QString &path);
    void removeServer(const QString &id);
    // Switches server and turns the VPN on.
    void selectServer(const QString &id);

    QString exitIp() const { return m_ip; }           // while the VPN is on
    QString exitCountry() const { return m_country; } // exit country name

    static QString countryName(const QString &code);

    void setEnabled(bool enabled);
    bool isEnabled() const { return m_state != State::Off; }

    // Is the VPN on (connecting, connected or in kill switch)? Can be queried from
    // any thread (cookie filter, interceptor).
    static bool isProtecting() { return s_protecting.load(std::memory_order_relaxed); }

signals:
    void stateChanged();
    // The tunnel works now: reload whatever failed while connecting.
    void connected();

private:
    Server currentServerInfo() const; // the chosen one, or Tor's "any country"
    Vpn();
    ~Vpn() override;
    void connectTunnel();
    void disconnectTunnel();
    void checkExit();
    void setState(State state, const QString &status);
    QString helperPath(bool tor) const;
    void waitForSocks();
    void watchTor();
    void tunnelReady(); // the local proxy is up: stop waiting and check the exit

    State m_state = State::Off;
    static inline std::atomic<bool> s_protecting{false};
    QString m_status;
    QString m_ip;
    Server m_server;      // the one currently connected through
    QByteArray m_lastLog; // last lines from the tunnel program, for errors
    QString m_country;
    QProcess *m_process = nullptr;
    QTimer *m_check = nullptr;  // waits for the local proxy to accept connections
    int m_checkTries = 0;
    quint16 m_port = 0;
    QNetworkAccessManager *m_network = nullptr;
};
