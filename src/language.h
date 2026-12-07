#pragma once

#include <QList>
#include <QString>

// Browser language (Settings → Language): the one requested from sites (Accept-Language and
// navigator.languages) and Chromium's (context menu, error pages, dates). Spanish or
// English only.
namespace BrowserLanguage {

struct Language {
    QString code; // BCP 47: es, en-US, pt-BR…
    QString name; // in its own language
};

const QList<Language> &all();
QString chosen();               // es or en
void setChosen(const QString &code);
QString active();               // the one this CID session started with
QString acceptLanguage();       // Accept-Language header for the active language
void applyAtStartup();          // in main(), before QApplication

} // namespace BrowserLanguage
