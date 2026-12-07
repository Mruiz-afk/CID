#pragma once

#include <QByteArray>
#include <QString>

// CID UI language (menus, prompts, cid: pages): the browser language chosen in
// Settings. Texts in the code are in Spanish; English is read from i18n/en.json
// ({"Spanish text": "translation"}).
namespace UiLanguage {

void install();              // in main(), after creating QApplication
QString code();              // "" = Spanish (untranslated)
QByteArray translateHtml(const QString &page, const QByteArray &html);

} // namespace UiLanguage
