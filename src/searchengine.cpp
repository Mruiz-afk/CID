#include "searchengine.h"

#include "settings.h"

namespace SearchEngine {

const QList<Engine> &all()
{
    static const QList<Engine> list = {
        {QStringLiteral("google"), QStringLiteral("Google"), QStringLiteral("https://www.google.com/search?q=%s"),
         QStringLiteral("www.google.com")},
        {QStringLiteral("duckduckgo"), QStringLiteral("DuckDuckGo"), QStringLiteral("https://duckduckgo.com/?q=%s"),
         QStringLiteral("duckduckgo.com")},
        {QStringLiteral("bing"), QStringLiteral("Bing"), QStringLiteral("https://www.bing.com/search?q=%s"),
         QStringLiteral("www.bing.com")},
        {QStringLiteral("brave"), QStringLiteral("Brave Search"), QStringLiteral("https://search.brave.com/search?q=%s"),
         QStringLiteral("brave.com")},
        {QStringLiteral("ecosia"), QStringLiteral("Ecosia"), QStringLiteral("https://www.ecosia.org/search?q=%s"),
         QStringLiteral("www.ecosia.org")},
        {QStringLiteral("startpage"), QStringLiteral("Startpage"),
         QStringLiteral("https://www.startpage.com/do/search?q=%s"), QStringLiteral("www.startpage.com")},
        {QStringLiteral("qwant"), QStringLiteral("Qwant"), QStringLiteral("https://www.qwant.com/?q=%s"),
         QStringLiteral("www.qwant.com")},
        {QStringLiteral("yahoo"), QStringLiteral("Yahoo"), QStringLiteral("https://es.search.yahoo.com/search?p=%s"),
         QStringLiteral("es.search.yahoo.com")},
        {QStringLiteral("wikipedia"), QStringLiteral("Wikipedia"),
         QStringLiteral("https://es.wikipedia.org/w/index.php?search=%s"), QStringLiteral("es.wikipedia.org")},
    };
    return list;
}

const Engine &current()
{
    const QString id = appSettings().value(QStringLiteral("search/engine")).toString();
    for (const Engine &e : all())
        if (e.id == id)
            return e;
    return all().constFirst();
}

void setCurrent(const QString &id)
{
    for (const Engine &e : all())
        if (e.id == id)
            appSettings().setValue(QStringLiteral("search/engine"), id);
}

QUrl searchUrl(const QString &text)
{
    QString url = current().url;
    url.replace(QLatin1String("%s"), QString::fromLatin1(QUrl::toPercentEncoding(text.trimmed())));
    return QUrl(url, QUrl::StrictMode);
}

} // namespace SearchEngine
