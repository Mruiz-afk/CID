#pragma once

#include "bubble.h"

#include <QPointer>

class PageTranslator;

// Translator popup, like Brave's: two tabs with the page language and the target
// language (clicking one translates or reverts to the original), the status and, under ⋮,
// options: always / never translate that language, never translate the site, other language.
class TranslatePopup : public Bubble
{
    Q_OBJECT
public:
    TranslatePopup(QWidget *window, QWidget *anchor, PageTranslator *translator);

    // Address bar icon: gray, or CID's color when the page is translated.
    static QIcon icon(bool active);

private:
    void rebuild();

    QPointer<PageTranslator> m_translator;
    bool m_options = false;
};
