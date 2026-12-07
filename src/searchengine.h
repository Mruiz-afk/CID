#pragma once

#include <QList>
#include <QString>
#include <QUrl>

// Search engine for the address bar and start page (Settings → Search engine).
namespace SearchEngine {

struct Engine {
    QString id;
    QString name;
    QString url; // %s = already-encoded terms
    QString site; // for its icon
};

const QList<Engine> &all();
const Engine &current();
void setCurrent(const QString &id);
QUrl searchUrl(const QString &text);

} // namespace SearchEngine
