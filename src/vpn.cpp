#include "vpn.h"
#include "relay.h"
#include "settings.h"
#include "uilanguage.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <algorithm>
#include <utility>

#ifdef Q_OS_LINUX
#include <csignal>
#include <sys/prctl.h>
#endif

namespace {

constexpr int kPortCheckMs = 200;
constexpr int kPortCheckTries = 50; // 10 s for the tunnel to start
constexpr int kExitCheckTimeoutMs = 30000;  // over Tor the first request takes longer
constexpr int kTorBootstrapTimeoutMs = 120000; // the first run downloads the Tor directory

// Built-in Tor countries: those with many exit nodes (fast and stable).
// Empty = Tor picks any.
const char *const kTorCountries[] = {"", "DE", "NL", "FR", "CH", "SE", "FI", "NO", "AT", "RO", "GB", "US", "CA"};
const QLatin1String kTorPrefix("tor-");

// Cloudflare returns, in plain text, the IP and country the request comes from.
const char kTraceUrl[] = "https://www.cloudflare.com/cdn-cgi/trace";

QString vpnDir()
{
    return dataPath(QStringLiteral("vpn"));
}
QString serversDir() { return vpnDir() + QStringLiteral("/servers"); }
QString serverPath(const QString &id) { return serversDir() + QLatin1Char('/') + id + QStringLiteral(".conf"); }
QString countryKey(const QString &id) { return QStringLiteral("vpn/country/") + id; }
QString torDir() { return vpnDir() + QStringLiteral("/tor"); }

// Country from the file name: ProtonVPN names them "wg-NL-FREE-75.conf", "JP-FREE#3.conf"…
QString countryFromFileName(const QString &baseName)
{
    for (const QString &token : baseName.split(QRegularExpression(QStringLiteral("[^A-Za-z]+")), Qt::SkipEmptyParts)) {
        if (token.size() == 2 && token.compare(QLatin1String("wg"), Qt::CaseInsensitive) != 0
            && QLocale::codeToTerritory(token.toUpper()) != QLocale::AnyTerritory)
            return token.toUpper();
    }
    return {};
}
QString runtimeConfigPath() { return vpnDir() + QStringLiteral("/wireproxy.conf"); }

bool writePrivate(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner); // it holds the private key
    f.write(data);
    return f.commit();
}

quint16 freePort()
{
    QTcpServer server;
    server.setProxy(QNetworkProxy::NoProxy);
    return server.listen(QHostAddress::LocalHost, 0) ? server.serverPort() : 0;
}

// Keeps only what wireproxy understands: wg-quick configs sometimes include
// PostUp, Table, SaveConfig…, which would make it fail (and must not be run).
QString cleanConfig(const QByteArray &input, QByteArray *output)
{
    static const QStringList interfaceKeys = {QStringLiteral("privatekey"), QStringLiteral("address"),
                                              QStringLiteral("dns"), QStringLiteral("mtu")};
    static const QStringList peerKeys = {QStringLiteral("publickey"), QStringLiteral("presharedkey"),
                                         QStringLiteral("endpoint"), QStringLiteral("allowedips"),
                                         QStringLiteral("persistentkeepalive")};
    QByteArray out;
    QString section;
    bool privateKey = false, address = false, dns = false, peer = false, endpoint = false;
    for (QByteArray line : input.split('\n')) {
        line = line.trimmed();
        if (line.isEmpty() || line.startsWith('#') || line.startsWith(';'))
            continue;
        if (line.startsWith('[')) {
            section = QString::fromUtf8(line).toLower();
            if (section == QLatin1String("[interface]") || section == QLatin1String("[peer]")) {
                out += '\n' + line + '\n';
                peer |= section == QLatin1String("[peer]");
            }
            continue;
        }
        const qsizetype eq = line.indexOf('=');
        if (eq < 0)
            continue;
        const QString key = QString::fromUtf8(line.left(eq)).trimmed().toLower();
        const bool keep = section == QLatin1String("[interface]") ? interfaceKeys.contains(key)
                        : section == QLatin1String("[peer]")      ? peerKeys.contains(key)
                                                                   : false;
        if (!keep)
            continue;
        privateKey |= key == QLatin1String("privatekey");
        address |= key == QLatin1String("address");
        dns |= key == QLatin1String("dns");
        endpoint |= key == QLatin1String("endpoint");
        out += line + '\n';
    }
    if (!privateKey || !address)
        return QObject::tr("No es una configuración WireGuard válida: falta [Interface] con PrivateKey y Address.");
    if (!peer || !endpoint)
        return QObject::tr("No es una configuración WireGuard válida: falta [Peer] con Endpoint.");
    if (!dns) // without its own DNS, wireproxy couldn't resolve names inside the tunnel
        out.replace("[Interface]\n", "[Interface]\nDNS = 1.1.1.1\n");
    *output = out.trimmed() + '\n';
    return {};
}

} // namespace

Vpn *Vpn::instance()
{
    static Vpn *vpn = new Vpn;
    return vpn;
}

Vpn::Vpn()
    : QObject(QCoreApplication::instance())
{
    // On exit, the tunnel closes with the browser.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        disconnectTunnel();
        SocksRelay::shutdown();
    });
}

Vpn::~Vpn()
{
    disconnectTunnel();
}

void Vpn::start()
{
    static bool started = false;
    if (std::exchange(started, true))
        return;
    // All of CID always goes through the relay (see relay.h); with the VPN off, direct.
    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::Socks5Proxy, QStringLiteral("127.0.0.1"),
                                                     SocksRelay::instance()->port()));
    // Previous version: a single config.
    const QString old = vpnDir() + QStringLiteral("/wireguard.conf");
    if (QFile::exists(old) && QDir().mkpath(serversDir()))
        QFile::rename(old, serverPath(QStringLiteral("wireguard")));
    if (appSettings().value(QStringLiteral("vpn/enabled"), false).toBool())
        connectTunnel();
}

QList<Vpn::Server> Vpn::servers() const
{
    QList<Server> list;
    const QSettings settings = appSettings();
    const QDir dir(serversDir());
    for (const QFileInfo &fi : dir.entryInfoList({QStringLiteral("*.conf")}, QDir::Files, QDir::Name)) {
        Server server;
        server.id = fi.completeBaseName();
        server.country = settings.value(countryKey(server.id)).toString();
        server.label = server.country.isEmpty() ? server.id : countryName(server.country);
        list.append(server);
    }
    // Two servers in the same country: told apart by the file name.
    for (Server &a : list) {
        const bool repeated = std::count_if(list.cbegin(), list.cend(), [&a](const Server &b) {
            return !a.country.isEmpty() && b.country == a.country;
        }) > 1;
        if (repeated)
            a.label += QStringLiteral(" · ") + a.id;
    }
    const auto key = [](const Server &s) { return s.country.isEmpty() ? s.id : countryName(s.country) + s.id; };
    const auto byName = [&key](const Server &a, const Server &b) { return QString::localeAwareCompare(key(a), key(b)) < 0; };
    std::sort(list.begin(), list.end(), byName);

    // Built-in Tor ones: "any country" first, then by name.
    QList<Server> tor;
    for (const char *code : kTorCountries) {
        Server server;
        server.tor = true;
        server.country = QString::fromLatin1(code);
        server.id = kTorPrefix + (server.country.isEmpty() ? QStringLiteral("auto") : server.country.toLower());
        server.label = server.country.isEmpty() ? tr("Cualquier país (el más rápido)") : countryName(server.country);
        tor.append(server);
    }
    std::sort(tor.begin() + 1, tor.end(), byName);
    return tor + list;
}

Vpn::Server Vpn::currentServerInfo() const
{
    const QList<Server> list = servers(); // Tor's "any country" first
    const QString id = appSettings().value(QStringLiteral("vpn/current")).toString();
    for (const Server &server : list)
        if (server.id == id)
            return server;
    return list.first();
}

QString Vpn::currentServer() const
{
    return currentServerInfo().id;
}

QString Vpn::addServer(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > 64 * 1024)
        return tr("No se puede leer el fichero.");
    QByteArray config;
    const QString error = cleanConfig(f.readAll(), &config);
    if (!error.isEmpty())
        return error;

    const QString base = QFileInfo(path).completeBaseName();
    QString id = base;
    id.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]+")), QStringLiteral("-"));
    if (id.isEmpty())
        id = QStringLiteral("servidor");
    if (id.startsWith(kTorPrefix)) // reserved for Tor ones
        id.prepend(QStringLiteral("wg-"));
    for (int n = 2; QFile::exists(serverPath(id)); ++n) // don't overwrite another with the same name
        id = id.section(QLatin1Char('~'), 0, 0) + QLatin1Char('~') + QString::number(n);
    if (!writePrivate(serverPath(id), config))
        return tr("No se puede guardar la configuración.");
    const QString country = countryFromFileName(base);
    if (!country.isEmpty())
        appSettings().setValue(countryKey(id), country);
    selectServer(id);
    return {};
}

void Vpn::removeServer(const QString &id)
{
    if (id.startsWith(kTorPrefix)) // built-in ones can't be removed
        return;
    const bool current = id == currentServer();
    QFile::remove(serverPath(id));
    appSettings().remove(countryKey(id));
    if (current && isEnabled()) // fall back to Tor, which is always there
        selectServer(currentServer());
    emit stateChanged();
}

void Vpn::selectServer(const QString &id)
{
    appSettings().setValue(QStringLiteral("vpn/current"), id);
    setEnabled(true);
}

QString Vpn::countryName(const QString &code)
{
    // Qt has no translated country names: the most common VPN ones, in Spanish.
    static const QHash<QString, QString> names = [] {
        const char *const table[][2] = {
            {"AR", "Argentina"},
            {"AT", "Austria"},
            {"AU", "Australia"},
            {"BE", "Bélgica"},
            {"BG", "Bulgaria"},
            {"BR", "Brasil"},
            {"CA", "Canadá"},
            {"CH", "Suiza"},
            {"CL", "Chile"},
            {"CO", "Colombia"},
            {"CZ", "Chequia"},
            {"DE", "Alemania"},
            {"DK", "Dinamarca"},
            {"EE", "Estonia"},
            {"ES", "España"},
            {"FI", "Finlandia"},
            {"FR", "Francia"},
            {"GB", "Reino Unido"},
            {"GR", "Grecia"},
            {"HK", "Hong Kong"},
            {"HU", "Hungría"},
            {"IE", "Irlanda"},
            {"IL", "Israel"},
            {"IN", "India"},
            {"IS", "Islandia"},
            {"IT", "Italia"},
            {"JP", "Japón"},
            {"KR", "Corea del Sur"},
            {"LU", "Luxemburgo"},
            {"MX", "México"},
            {"MY", "Malasia"},
            {"NL", "Países Bajos"},
            {"NO", "Noruega"},
            {"NZ", "Nueva Zelanda"},
            {"PE", "Perú"},
            {"PL", "Polonia"},
            {"PT", "Portugal"},
            {"RO", "Rumanía"},
            {"RS", "Serbia"},
            {"SE", "Suecia"},
            {"SG", "Singapur"},
            {"SK", "Eslovaquia"},
            {"TR", "Turquía"},
            {"TW", "Taiwán"},
            {"UA", "Ucrania"},
            {"US", "Estados Unidos"},
            {"ZA", "Sudáfrica"},
        };
        QHash<QString, QString> h;
        for (const auto &row : table)
            h.insert(QString::fromLatin1(row[0]), QString::fromUtf8(row[1]));
        return h;
    }();
    QString upper = code.toUpper();
    if (upper == QLatin1String("UK")) // as some VPNs name it
        upper = QStringLiteral("GB");
    const QLocale::Territory t = QLocale::codeToTerritory(upper);
    if (!UiLanguage::code().isEmpty() && t != QLocale::AnyTerritory) // UI in another language: English names
        return QLocale::territoryToString(t);
    const auto it = names.constFind(upper);
    if (it != names.constEnd())
        return it.value();
    return t == QLocale::AnyTerritory ? upper : QLocale::territoryToString(t);
}

void Vpn::setEnabled(bool enabled)
{
    appSettings().setValue(QStringLiteral("vpn/enabled"), enabled);
    disconnectTunnel();
    if (enabled)
        connectTunnel();
    else
        setState(State::Off, tr("VPN desactivada"));
}

QString Vpn::helperPath(bool tor) const
{
    // CID_TOR / CID_WIREPROXY allow using others (testing); otherwise next to the executable
    // (how it ships on Windows) or in PATH (Linux packages).
    const QString env = qEnvironmentVariable(tor ? "CID_TOR" : "CID_WIREPROXY");
    if (!env.isEmpty())
        return env;
#ifdef Q_OS_WIN
    const QString name = tor ? QStringLiteral("tor.exe") : QStringLiteral("wireproxy.exe");
#else
    const QString name = tor ? QStringLiteral("tor") : QStringLiteral("wireproxy");
#endif
    const QString local = QCoreApplication::applicationDirPath() + QLatin1Char('/') + name;
    return QFile::exists(local) ? local : QStandardPaths::findExecutable(name);
}

void Vpn::connectTunnel()
{
    const Server server = currentServerInfo();
    const QString helper = helperPath(server.tor);
    if (helper.isEmpty()) {
        setState(State::Error, server.tor ? tr("Falta el programa tor") : tr("Falta el programa wireproxy"));
        return;
    }
    m_port = freePort();
    m_server = server;

    QByteArray config;
    QStringList args;
    if (server.tor) {
        // Tor with its own data directory (doesn't touch a system Tor). Exits by itself if CID
        // dies (__OwningControllerProcess). Names are resolved at the exit node.
        QDir().mkpath(torDir() + QStringLiteral("/data"));
        QFile::setPermissions(torDir() + QStringLiteral("/data"),
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        config = "SocksPort 127.0.0.1:" + QByteArray::number(m_port) + "\n"
                           "DataDirectory " + QDir::toNativeSeparators(torDir() + QStringLiteral("/data")).toUtf8() + "\n"
                           "ClientOnly 1\nAvoidDiskWrites 1\nLog notice stdout\n"
                           "__OwningControllerProcess " + QByteArray::number(QCoreApplication::applicationPid()) + "\n";
        // Windows: the geoip files sit next to tor.exe (Tor looks for them elsewhere).
        for (const auto &[option, file] : {std::pair{"GeoIPFile", "geoip"}, std::pair{"GeoIPv6File", "geoip6"}}) {
            const QString path = QFileInfo(helper).absoluteDir().filePath(QLatin1String(file));
            if (QFile::exists(path))
                config += QByteArray(option) + ' ' + QDir::toNativeSeparators(path).toUtf8() + '\n';
        }
        if (!server.country.isEmpty())
            config += "ExitNodes {" + server.country.toLower().toLatin1() + "}\nStrictNodes 1\n";
        args = {QStringLiteral("-f"), runtimeConfigPath()};
    } else {
        QFile f(serverPath(server.id));
        if (!f.open(QIODevice::ReadOnly)) {
            setState(State::Error, tr("Falta la configuración"));
            return;
        }
        config = f.readAll() + "\n[Socks5]\nBindAddress = 127.0.0.1:" + QByteArray::number(m_port) + '\n';
        args = {QStringLiteral("-c"), runtimeConfigPath()};
    }
    if (!m_port || !writePrivate(runtimeConfigPath(), config)) {
        setState(State::Error, tr("No se puede preparar el túnel"));
        return;
    }

    // While connecting, the relay holds connections: they wait for the tunnel, never leave without it.
    setState(State::Connecting, server.tor ? tr("Conectando con Tor…") : tr("Conectando…"));

    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_LINUX
    // If CID dies abruptly, the tunnel isn't left orphaned.
    m_process->setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
#endif
    connect(m_process, &QProcess::finished, this, [this] {
        const QByteArray log = m_lastLog + (m_process ? m_process->readAll() : QByteArray());
        const QByteArray trimmed = log.trimmed();
        const QString last = QString::fromUtf8(trimmed.mid(trimmed.lastIndexOf('\n') + 1)).left(200);
        // The relay stays blocked: kill switch until the user decides.
        setState(State::Error, tr("El túnel VPN se ha cerrado") + (last.isEmpty() ? QString() : QStringLiteral("\n") + last));
    });
    m_lastLog.clear();
    m_process->start(helper, args);
    server.tor ? watchTor() : waitForSocks();
}

// Tor opens its port right away but isn't usable until bootstrap finishes: track its
// progress ("Bootstrapped 45%") and check the exit once it reaches 100 %.
void Vpn::watchTor()
{
    static const QRegularExpression progress(QStringLiteral("Bootstrapped (\\d+)%"));
    connect(m_process, &QProcess::readyRead, this, [this] {
        const QByteArray out = m_process->readAll();
        m_lastLog = (m_lastLog + out).right(2048);
        if (m_state != State::Connecting)
            return;
        int percent = -1;
        for (auto it = progress.globalMatch(QString::fromUtf8(out)); it.hasNext();)
            percent = it.next().captured(1).toInt();
        if (percent < 0)
            return;
        if (percent < 100)
            setState(State::Connecting, tr("Conectando con Tor… %1 %").arg(percent));
        else
            tunnelReady();
    });
    m_check = new QTimer(this);
    m_check->setSingleShot(true);
    connect(m_check, &QTimer::timeout, this, [this] {
        setState(State::Error, tr("Tor no consigue conectar. ¿Bloquea Tor tu red?"));
    });
    m_check->start(kTorBootstrapTimeoutMs);
}

// wireproxy: wait for the local proxy to accept connections, then check the exit.
void Vpn::waitForSocks()
{
    m_checkTries = 0;
    m_check = new QTimer(this);
    m_check->setInterval(kPortCheckMs);
    connect(m_check, &QTimer::timeout, this, [this] {
        if (++m_checkTries > kPortCheckTries) {
            m_check->stop();
            setState(State::Error, tr("El túnel VPN no arranca"));
            return;
        }
        auto *probe = new QTcpSocket(this);
        probe->setProxy(QNetworkProxy::NoProxy);
        connect(probe, &QTcpSocket::connected, this, [this, probe] {
            probe->deleteLater();
            tunnelReady();
        });
        connect(probe, &QTcpSocket::errorOccurred, probe, &QObject::deleteLater);
        probe->connectToHost(QHostAddress::LocalHost, m_port);
    });
    m_check->start();
}

void Vpn::tunnelReady()
{
    if (m_check && m_check->isActive()) {
        m_check->stop();
        checkExit();
    }
}

void Vpn::checkExit()
{
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    // Straight to the tunnel (the relay is still blocked). Names travel over SOCKS5, so
    // DNS resolution also goes through the tunnel.
    m_network->setProxy(QNetworkProxy(QNetworkProxy::Socks5Proxy, QStringLiteral("127.0.0.1"), m_port));
    m_network->clearConnectionCache();
    QNetworkRequest request{QUrl(QString::fromLatin1(kTraceUrl))};
    request.setTransferTimeout(kExitCheckTimeoutMs);
    QNetworkReply *reply = m_network->get(request);
    QProcess *process = m_process;
    connect(reply, &QNetworkReply::finished, this, [this, reply, process] {
        reply->deleteLater();
        if (process != m_process || m_state != State::Connecting)
            return; // disconnected in the meantime
        if (reply->error() != QNetworkReply::NoError) {
            setState(State::Error, tr("El servidor VPN no responde"));
            return;
        }
        QString ip, country;
        for (const QByteArray &line : reply->readAll().split('\n')) {
            if (line.startsWith("ip="))
                ip = QString::fromLatin1(line.mid(3));
            else if (line.startsWith("loc="))
                country = QString::fromLatin1(line.mid(4));
        }
        // Cloudflare marks Tor exits as "T1": the chosen country stands.
        if (country == QLatin1String("T1") || country == QLatin1String("XX"))
            country = m_server.country;
        // If the file name didn't give the country, now we know where we exit.
        if (!m_server.tor && !country.isEmpty() && appSettings().value(countryKey(m_server.id)).toString().isEmpty())
            appSettings().setValue(countryKey(m_server.id), country);
        m_ip = ip;
        m_country = country.isEmpty() ? (m_server.tor ? QStringLiteral("Tor") : QString()) : countryName(country);
        setState(State::On, tr("Conectada · %1 · IP %2").arg(m_country, ip));
        emit connected();
    });
}

void Vpn::disconnectTunnel()
{
    if (m_check) {
        m_check->stop();
        m_check->deleteLater();
        m_check = nullptr;
    }
    if (m_process) {
        m_process->disconnect(this);
        m_process->terminate();
        if (!m_process->waitForFinished(1000))
            m_process->kill();
        m_process->deleteLater();
        m_process = nullptr;
    }
    QFile::remove(runtimeConfigPath());
}

void Vpn::setState(State state, const QString &status)
{
    s_protecting = state != State::Off;
    if (state != State::On)
        m_ip.clear(), m_country.clear();
    // The relay follows the state: only once the tunnel is verified does anything go through it,
    // and if something fails everything is blocked instead of leaking without the VPN.
    switch (state) {
    case State::Off: SocksRelay::instance()->setMode(SocksRelay::Mode::Direct); break;
    case State::On: SocksRelay::instance()->setMode(SocksRelay::Mode::Tunnel, m_port); break;
    case State::Connecting: SocksRelay::instance()->setMode(SocksRelay::Mode::Hold); break;
    case State::Error: SocksRelay::instance()->setMode(SocksRelay::Mode::Blocked); break;
    }
    if (state == m_state && status == m_status)
        return;
    m_state = state;
    m_status = status;
    emit stateChanged();
}
