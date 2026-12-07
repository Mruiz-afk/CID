#include "uilanguage.h"

#include "language.h"

#include <QCoreApplication>
#include "settings.h"
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTranslator>

#include <algorithm>

namespace UiLanguage {
namespace {

QString g_code;
QHash<QString, QString> g_dict;

class DictTranslator : public QTranslator
{
public:
    QString translate(const char *, const char *source, const char *, int) const override
    {
        return g_dict.value(QString::fromUtf8(source));
    }
    bool isEmpty() const override { return g_dict.isEmpty(); }
};

QString resolve()
{
    return BrowserLanguage::active() == QLatin1String("en") ? QStringLiteral("en") : QString();
}

QString jsEscape(QString s)
{
    s.replace(QLatin1Char('\\'), QLatin1String("\\\\"));
    s.replace(QLatin1Char('\''), QLatin1String("\\'"));
    s.replace(QLatin1Char('\n'), QLatin1String("\\n"));
    return s;
}

} // namespace

void install()
{
    g_code = resolve();
    if (g_code.isEmpty())
        return;
    const QJsonObject obj = QJsonDocument::fromJson(readFile(QStringLiteral(":/i18n/%1.json").arg(g_code))).object();
    for (auto it = obj.begin(); it != obj.end(); ++it)
        g_dict.insert(it.key(), it.value().toString());
    QCoreApplication::installTranslator(new DictTranslator);
}

QString code()
{
    return g_code;
}

QByteArray translateHtml(const QString &page, const QByteArray &html)
{
    if (g_dict.isEmpty())
        return html;
    static QHash<QString, QByteArray> cache;
    if (auto it = cache.constFind(page); it != cache.constEnd())
        return *it;

    QString text = QString::fromUtf8(html);
    // Longest to shortest: so a sentence isn't broken by translating a fragment first.
    QStringList keys = g_dict.keys();
    std::sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    for (const QString &key : keys) {
        const QString value = g_dict.value(key);
        // JavaScript literal: 'text'
        text.replace(QLatin1Char('\'') + jsEscape(key) + QLatin1Char('\''),
                     QLatin1Char('\'') + jsEscape(value) + QLatin1Char('\''));
        // Attribute: ="text" (placeholder, title…)
        text.replace(QStringLiteral("=\"%1\"").arg(key), QStringLiteral("=\"%1\"").arg(value.toHtmlEscaped()));
        // Text between tags, with any surrounding and inner spaces and line breaks.
        if (key.size() > 1) {
            QString pattern = QRegularExpression::escape(key.simplified());
            pattern.replace(QLatin1String("\\ "), QLatin1String("\\s+"));
            const QRegularExpression rx(QStringLiteral(">(\\s*)%1(\\s*)<").arg(pattern));
            QString escaped = value.toHtmlEscaped();
            escaped.replace(QLatin1Char('\\'), QLatin1String("\\\\"));
            text.replace(rx, QStringLiteral(">\\1%1\\2<").arg(escaped));
        }
    }
    text.replace(QLatin1String("<html lang=\"es\">"), QStringLiteral("<html lang=\"%1\">").arg(g_code));
    text.replace(QLatin1String("'es-ES'"), QStringLiteral("'%1'").arg(g_code));
    const QByteArray out = text.toUtf8();
    cache.insert(page, out);
    return out;
}

} // namespace UiLanguage
