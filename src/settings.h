#pragma once

#include <QByteArray>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>

// Settings in ~/.config/CID/cid.conf (without an organization name Qt would use "Unknown Organization").
inline QSettings appSettings()
{
    return QSettings(QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation)
                         + QStringLiteral("/cid.conf"),
                     QSettings::IniFormat);
}

// A file or folder in CID's data folder: ~/.local/share/CID/<name> (Windows: in Roaming,
// or in Local with AppLocalDataLocation).
inline QString dataPath(const QString &name, QStandardPaths::StandardLocation where = QStandardPaths::AppDataLocation)
{
    return QStandardPaths::writableLocation(where) + QLatin1Char('/') + name;
}

// A file's contents (the program's resources too: ":/…"); empty if it can't be read.
inline QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}
