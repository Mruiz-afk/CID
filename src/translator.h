#pragma once

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <functional>

class QNetworkAccessManager;
class QTimer;
class WebView;

// Page translator, like Brave's: uses Google's engine, without leaving the page.
// Comes "preinstalled" (can be disabled on the extensions page).
//
// TranslateService stores the preferences (target language, "always translate",
// "never translate") and makes the requests; PageTranslator handles translation of one
// tab. Text goes to translate.googleapis.com only when translating (or, if the page doesn't
// state its language, a sample when the popup opens), and always through the relay:
// with the VPN on it goes through it.
class TranslateService : public QObject
{
    Q_OBJECT
public:
    static TranslateService *instance();

    bool isEnabled() const;
    void setEnabled(bool enabled);

    QString targetLanguage() const; // defaults to the system language
    void setTargetLanguage(const QString &code);

    bool alwaysTranslate(const QString &lang) const;
    void setAlwaysTranslate(const QString &lang, bool on);
    bool neverTranslate(const QString &lang) const;
    void setNeverTranslate(const QString &lang, bool on);
    bool neverSite(const QString &host) const;
    void setNeverSite(const QString &host, bool on);

    // Normalized code ("en-US" → "en", "zh-Hant" → "zh-TW"…).
    static QString normalize(const QString &code);
    static QString languageName(const QString &code); // in Spanish: "inglés"
    static QStringList languages();                   // selectable ones, by name

    QNetworkAccessManager *network();

signals:
    void settingsChanged();

private:
    TranslateService() = default;
    QStringList list(const QString &key) const;
    void setInList(const QString &key, const QString &value, bool on);
    QNetworkAccessManager *m_network = nullptr;
};

class PageTranslator : public QObject
{
    Q_OBJECT
public:
    enum class State { Original, Translating, Translated, Error };

    explicit PageTranslator(WebView *page);

    State state() const { return m_state; }
    QString pageLanguage() const { return m_pageLang; } // empty if not yet known
    QString translatedTo() const { return m_target; }
    int progress() const; // 0-100 while translating
    QString error() const { return m_error; }
    bool canTranslate() const; // web page (not internal)
    QString host() const;
    // Language known and different from the target.
    bool isForeign() const;

    void translate(const QString &target = QString());
    void restore();
    // If the page doesn't state its language, asks the translator with a text sample.
    void detectLanguage();

signals:
    void changed();
    // Page in another language (and no "never translate"): translation can be offered.
    void offer();

private:
    void reset();
    void cancelPending(); // discards queued and in-flight batches, and the target and error
    void onLoaded();
    void run(const QString &call, std::function<void(const QVariant &)> done);
    void enqueue(int base, const QStringList &html);
    void sendNext();
    void poll();
    void setState(State state);

    struct Batch {
        int base;
        QStringList html;
    };

    QPointer<WebView> m_page;
    State m_state = State::Original;
    QString m_pageLang;
    QString m_target;
    QString m_error;
    QList<Batch> m_queue;
    int m_inFlight = 0;
    int m_total = 0;
    int m_done = 0;
    int m_generation = 0; // bumped on navigate or restore: discards stale responses
    bool m_detecting = false;
    QTimer *m_poll;
};
