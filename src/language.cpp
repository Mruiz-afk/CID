#include "language.h"

#include "settings.h"

#include <QLocale>

namespace BrowserLanguage {
namespace {
QString g_active;

bool isKnown(const QString &code)
{
    for (const Language &l : all())
        if (l.code == code)
            return true;
    return false;
}
} // namespace

const QList<Language> &all()
{
    static const QList<Language> list = {
        {QStringLiteral("es"), QStringLiteral("Español")},
        {QStringLiteral("en"), QStringLiteral("English")},
    };
    return list;
}

QString chosen()
{
    const QString code = appSettings().value(QStringLiteral("browser/language")).toString();
    if (isKnown(code))
        return code;
    // Not chosen (or a language that no longer exists): English if the system is English, else Spanish.
    return QLocale::system().language() == QLocale::English ? QStringLiteral("en") : QStringLiteral("es");
}

void setChosen(const QString &code)
{
    if (isKnown(code))
        appSettings().setValue(QStringLiteral("browser/language"), code);
}

QString active()
{
    return g_active;
}

QString acceptLanguage()
{
    // fr → "fr,en;q=0.8"; pt-BR → "pt-BR,pt;q=0.9,en;q=0.8"
    const QString &code = g_active;
    QStringList parts{code};
    const QString base = code.section(QLatin1Char('-'), 0, 0);
    if (base != code)
        parts << base + QStringLiteral(";q=0.9");
    if (base != QLatin1String("en"))
        parts << QStringLiteral("en;q=0.8");
    return parts.join(QLatin1Char(','));
}

void applyAtStartup()
{
    // Chromium's is set when it starts (Engine: CefSettings.locale); Qt's, for dates and
    // numbers in CID's own windows, now.
    g_active = chosen();
    QLocale::setDefault(QLocale(g_active));
}

} // namespace BrowserLanguage
