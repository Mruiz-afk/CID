#include "translator.h"
#include "uilanguage.h"
#include "settings.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include "webview.h"


namespace {

constexpr int kMaxParallel = 4;    // concurrent requests
constexpr int kBatchChars = 4500;  // characters per request
constexpr int kBatchItems = 60;    // blocks per request
constexpr int kPollMs = 1500;      // new text on self-updating sites

// Offered languages, with their Spanish names.
const QList<std::pair<const char *, const char *>> &languageTable()
{
    static const QList<std::pair<const char *, const char *>> table = {
        {"af", "afrikáans"}, {"sq", "albanés"}, {"de", "alemán"}, {"ar", "árabe"}, {"hy", "armenio"},
        {"bn", "bengalí"}, {"be", "bielorruso"}, {"bg", "búlgaro"}, {"ca", "catalán"}, {"cs", "checo"},
        {"zh-CN", "chino (simplificado)"}, {"zh-TW", "chino (tradicional)"}, {"ko", "coreano"},
        {"hr", "croata"}, {"da", "danés"}, {"sk", "eslovaco"}, {"sl", "esloveno"}, {"es", "español"},
        {"eo", "esperanto"}, {"et", "estonio"}, {"eu", "euskera"}, {"fi", "finés"}, {"fr", "francés"},
        {"gl", "gallego"}, {"ka", "georgiano"}, {"el", "griego"}, {"he", "hebreo"}, {"hi", "hindi"},
        {"hu", "húngaro"}, {"id", "indonesio"}, {"en", "inglés"}, {"ga", "irlandés"}, {"is", "islandés"},
        {"it", "italiano"}, {"ja", "japonés"}, {"lv", "letón"}, {"lt", "lituano"}, {"mk", "macedonio"},
        {"ms", "malayo"}, {"nl", "neerlandés"}, {"no", "noruego"}, {"fa", "persa"}, {"pl", "polaco"},
        {"pt", "portugués"}, {"ro", "rumano"}, {"ru", "ruso"}, {"sr", "serbio"}, {"sw", "suajili"},
        {"sv", "sueco"}, {"th", "tailandés"}, {"tr", "turco"}, {"uk", "ucraniano"}, {"ur", "urdu"},
        {"vi", "vietnamita"},
    };
    return table;
}

// Settings: languages always or never translated, and sites never translated.
const QString kAlwaysKey = QStringLiteral("translate/always");
const QString kNeverKey = QStringLiteral("translate/never");
const QString kNeverSitesKey = QStringLiteral("translate/neverSites");

const QString &script()
{
    static const QString source = QString::fromUtf8(readFile(QStringLiteral(":/src/translate.js")));
    return source;
}

QNetworkReply *request(QNetworkAccessManager *network, const QStringList &texts, const QString &target, bool html)
{
    QUrl url(QStringLiteral("https://translate.googleapis.com/translate_a/t"));
    url.setQuery(QStringLiteral("client=gtx&sl=auto&tl=%1%2").arg(target, html ? QStringLiteral("&format=html") : QString()));
    QByteArray body;
    for (const QString &t : texts) {
        if (!body.isEmpty())
            body += '&';
        body += "q=" + QUrl::toPercentEncoding(t);
    }
    QNetworkRequest r(url);
    r.setHeader(QNetworkRequest::ContentTypeHeader, QByteArrayLiteral("application/x-www-form-urlencoded"));
    r.setTransferTimeout(30000);
    return network->post(r, body);
}

// Response: [[translation, detected language], …] (or a flat list for a single text).
bool parse(const QByteArray &data, qsizetype count, QStringList *out, QString *lang)
{
    const QJsonArray arr = QJsonDocument::fromJson(data).array();
    out->clear();
    QHash<QString, int> langs;
    if (count == 1 && arr.size() == 2 && arr.at(0).isString() && arr.at(1).isString()) {
        *out << arr.at(0).toString();
        langs[arr.at(1).toString()]++;
    } else {
        for (const QJsonValue &v : arr) {
            if (v.isArray()) {
                *out << v.toArray().at(0).toString();
                langs[v.toArray().at(1).toString()]++;
            } else {
                *out << v.toString();
            }
        }
    }
    int best = 0;
    for (auto it = langs.cbegin(); it != langs.cend(); ++it)
        if (it.value() > best && !it.key().isEmpty())
            best = it.value(), *lang = it.key();
    return out->size() == count;
}

QString errorText(QNetworkReply *reply)
{
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 429)
        return PageTranslator::tr("Google ha limitado las traducciones por un rato. Prueba más tarde.");
    if (reply->error() == QNetworkReply::OperationCanceledError || reply->error() == QNetworkReply::TimeoutError)
        return PageTranslator::tr("El traductor no responde.");
    return PageTranslator::tr("No se ha podido conectar con el traductor.");
}

} // namespace

// ---- TranslateService ----

TranslateService *TranslateService::instance()
{
    static auto *service = new TranslateService;
    return service;
}

bool TranslateService::isEnabled() const
{
    return appSettings().value(QStringLiteral("translate/enabled"), true).toBool();
}

void TranslateService::setEnabled(bool enabled)
{
    appSettings().setValue(QStringLiteral("translate/enabled"), enabled);
    emit settingsChanged();
}

QString TranslateService::targetLanguage() const
{
    const QString stored = appSettings().value(QStringLiteral("translate/target")).toString();
    if (!stored.isEmpty())
        return stored;
    const QString system = normalize(QLocale::system().name());
    for (const auto &[code, name] : languageTable())
        if (system == QLatin1String(code))
            return system;
    return QStringLiteral("en");
}

void TranslateService::setTargetLanguage(const QString &code)
{
    appSettings().setValue(QStringLiteral("translate/target"), code);
    emit settingsChanged();
}

QStringList TranslateService::list(const QString &key) const
{
    return appSettings().value(key).toStringList();
}

void TranslateService::setInList(const QString &key, const QString &value, bool on)
{
    QStringList l = list(key);
    l.removeAll(value);
    if (on)
        l << value;
    appSettings().setValue(key, l);
    emit settingsChanged();
}

bool TranslateService::alwaysTranslate(const QString &lang) const
{
    return list(kAlwaysKey).contains(lang);
}

void TranslateService::setAlwaysTranslate(const QString &lang, bool on)
{
    if (on) // one or the other
        setInList(kNeverKey, lang, false);
    setInList(kAlwaysKey, lang, on);
}

bool TranslateService::neverTranslate(const QString &lang) const
{
    return list(kNeverKey).contains(lang);
}

void TranslateService::setNeverTranslate(const QString &lang, bool on)
{
    if (on)
        setInList(kAlwaysKey, lang, false);
    setInList(kNeverKey, lang, on);
}

bool TranslateService::neverSite(const QString &host) const
{
    return list(kNeverSitesKey).contains(host);
}

void TranslateService::setNeverSite(const QString &host, bool on)
{
    setInList(kNeverSitesKey, host, on);
}

QString TranslateService::normalize(const QString &input)
{
    QString code = input.trimmed().toLower().replace(QLatin1Char('_'), QLatin1Char('-'));
    if (code.isEmpty())
        return {};
    if (code.startsWith(QLatin1String("zh"))) {
        for (const char *t : {"tw", "hk", "mo", "hant"})
            if (code.contains(QLatin1String(t)))
                return QStringLiteral("zh-TW");
        return QStringLiteral("zh-CN");
    }
    code = code.section(QLatin1Char('-'), 0, 0);
    if (code == QLatin1String("iw"))
        return QStringLiteral("he");
    if (code == QLatin1String("nb") || code == QLatin1String("nn"))
        return QStringLiteral("no");
    return code;
}

QString TranslateService::languageName(const QString &code)
{
    if (!UiLanguage::code().isEmpty()) { // UI in another language: English names
        const QLocale locale(code);
        if (locale.language() != QLocale::C)
            return QLocale::languageToString(locale.language());
    }
    for (const auto &[c, name] : languageTable())
        if (code == QLatin1String(c))
            return QString::fromUtf8(name);
    const QLocale locale(code); // one not in the table: its name in its own language
    return locale.language() != QLocale::C ? locale.nativeLanguageName() : code;
}

QStringList TranslateService::languages()
{
    QStringList codes;
    for (const auto &[code, name] : languageTable())
        codes << QLatin1String(code);
    return codes;
}

QNetworkAccessManager *TranslateService::network()
{
    // No proxy of its own: the app's proxy is the relay (with the VPN on, goes through it).
    if (!m_network)
        m_network = new QNetworkAccessManager(this);
    return m_network;
}

// ---- PageTranslator ----

PageTranslator::PageTranslator(WebView *page)
    : QObject(page)
    , m_page(page)
    , m_poll(new QTimer(this))
{
    m_poll->setInterval(kPollMs);
    connect(m_poll, &QTimer::timeout, this, &PageTranslator::poll);
    connect(page, &WebView::loadStarted, this, &PageTranslator::reset);
    connect(page, &WebView::loadFinished, this, [this](bool ok) {
        if (ok)
            onLoaded();
    });
}

void PageTranslator::cancelPending()
{
    ++m_generation;
    m_queue.clear();
    m_inFlight = 0;
    m_poll->stop();
    m_target.clear();
    m_error.clear();
}

void PageTranslator::reset()
{
    cancelPending();
    m_pageLang.clear();
    m_detecting = false;
    m_state = State::Original;
    emit changed();
}

bool PageTranslator::canTranslate() const
{
    if (!m_page)
        return false;
    const QString scheme = m_page->url().scheme();
    return scheme == QLatin1String("https") || scheme == QLatin1String("http");
}

QString PageTranslator::host() const
{
    return m_page ? m_page->url().host() : QString();
}

bool PageTranslator::isForeign() const
{
    return !m_pageLang.isEmpty() && m_pageLang != TranslateService::instance()->targetLanguage();
}

int PageTranslator::progress() const
{
    return m_total ? m_done * 100 / m_total : 0;
}

void PageTranslator::setState(State state)
{
    m_state = state;
    emit changed();
}

void PageTranslator::run(const QString &call, std::function<void(const QVariant &)> done)
{
    if (!m_page)
        return;
    // Isolated world: the page can't see or tamper with the translator.
    const QString source = script() + QLatin1Char('\n') + call;
    m_page->runJavaScript(source, true, std::move(done));
}

void PageTranslator::onLoaded()
{
    if (!canTranslate() || !TranslateService::instance()->isEnabled())
        return;
    const int gen = m_generation;
    run(QStringLiteral("__cidTr.language()"), [this, gen](const QVariant &v) {
        if (gen != m_generation)
            return;
        m_pageLang = TranslateService::normalize(v.toString());
        emit changed();
        TranslateService *service = TranslateService::instance();
        if (!isForeign() || service->neverSite(host()))
            return;
        if (service->alwaysTranslate(m_pageLang))
            translate();
        else if (!service->neverTranslate(m_pageLang))
            emit offer();
    });
}

void PageTranslator::detectLanguage()
{
    if (!m_pageLang.isEmpty() || m_detecting || !canTranslate())
        return;
    m_detecting = true;
    const int gen = m_generation;
    run(QStringLiteral("__cidTr.sample()"), [this, gen](const QVariant &v) {
        if (gen != m_generation)
            return;
        const QString text = v.toString();
        if (text.isEmpty()) {
            m_detecting = false;
            return;
        }
        QNetworkReply *reply = request(TranslateService::instance()->network(), {text},
                                       TranslateService::instance()->targetLanguage(), false);
        connect(reply, &QNetworkReply::finished, this, [this, reply, gen] {
            reply->deleteLater();
            if (gen != m_generation)
                return;
            m_detecting = false;
            QStringList out;
            QString lang;
            if (reply->error() == QNetworkReply::NoError && parse(reply->readAll(), 1, &out, &lang) && m_pageLang.isEmpty()) {
                m_pageLang = TranslateService::normalize(lang);
                emit changed();
            }
        });
    });
}

void PageTranslator::translate(const QString &target)
{
    if (!canTranslate())
        return;
    const QString to = target.isEmpty() ? TranslateService::instance()->targetLanguage() : target;
    if ((m_state == State::Translating || m_state == State::Translated) && to == m_target)
        return;
    cancelPending();
    m_target = to;
    m_total = m_done = 0;
    setState(State::Translating);
    const int gen = m_generation;
    run(QStringLiteral("__cidTr.start()"), [this, gen](const QVariant &v) {
        if (gen != m_generation)
            return;
        if (!v.isValid()) {
            m_error = tr("No se ha podido leer la página.");
            setState(State::Error);
            return;
        }
        const QVariantMap m = v.toMap();
        const QStringList html = m.value(QStringLiteral("h")).toStringList();
        if (html.isEmpty()) {
            setState(State::Translated);
            m_poll->start();
            return;
        }
        enqueue(m.value(QStringLiteral("b")).toInt(), html);
        sendNext();
    });
}

void PageTranslator::restore()
{
    cancelPending();
    run(QStringLiteral("__cidTr.restore()"), nullptr);
    setState(State::Original);
}

void PageTranslator::enqueue(int base, const QStringList &html)
{
    Batch batch{base, {}};
    int chars = 0;
    for (const QString &h : html) {
        if (!batch.html.isEmpty() && (chars + h.size() > kBatchChars || batch.html.size() >= kBatchItems)) {
            const int next = batch.base + int(batch.html.size());
            m_queue << batch;
            batch = Batch{next, {}};
            chars = 0;
        }
        batch.html << h;
        chars += int(h.size());
    }
    if (!batch.html.isEmpty())
        m_queue << batch;
    m_total += int(html.size());
}

void PageTranslator::sendNext()
{
    while (m_inFlight < kMaxParallel && !m_queue.isEmpty()) {
        const Batch batch = m_queue.takeFirst();
        ++m_inFlight;
        const int gen = m_generation;
        QNetworkReply *reply = request(TranslateService::instance()->network(), batch.html, m_target, true);
        connect(reply, &QNetworkReply::finished, this, [this, reply, gen, batch] {
            reply->deleteLater();
            if (gen != m_generation)
                return;
            --m_inFlight;
            QStringList out;
            QString lang;
            if (reply->error() != QNetworkReply::NoError
                || !parse(reply->readAll(), batch.html.size(), &out, &lang)) {
                m_error = reply->error() != QNetworkReply::NoError ? errorText(reply)
                                                                   : tr("Respuesta inesperada del traductor.");
                m_queue.clear();
                m_poll->stop();
                setState(State::Error);
                return;
            }
            if (!lang.isEmpty() && (m_pageLang.isEmpty() || m_done == 0))
                m_pageLang = TranslateService::normalize(lang); // better than what the page declares
            run(QStringLiteral("__cidTr.apply(%1,%2)")
                    .arg(batch.base)
                    .arg(QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(out)).toJson(QJsonDocument::Compact))),
                nullptr);
            m_done += int(batch.html.size());
            if (m_queue.isEmpty() && m_inFlight == 0) {
                if (m_state == State::Translating)
                    m_poll->start();
                setState(State::Translated);
            } else {
                if (m_state == State::Translating)
                    emit changed(); // progress
                sendNext();
            }
        });
    }
}

void PageTranslator::poll()
{
    if (m_state != State::Translated || m_inFlight > 0)
        return;
    const int gen = m_generation;
    run(QStringLiteral("__cidTr.more()"), [this, gen](const QVariant &v) {
        if (gen != m_generation || m_state != State::Translated)
            return;
        const QVariantMap m = v.toMap();
        const QStringList html = m.value(QStringLiteral("h")).toStringList();
        if (html.isEmpty())
            return;
        m_total = m_done = 0;
        enqueue(m.value(QStringLiteral("b")).toInt(), html);
        sendNext();
    });
}
