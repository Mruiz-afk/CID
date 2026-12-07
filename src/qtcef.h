#pragma once

// Conversions between Qt and CEF types.

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QUrl>

#include "include/cef_parser.h"
#include "include/cef_values.h"

// Background of internal pages, and of tabs with nothing to paint yet (no white flash).
inline constexpr cef_color_t kPageBackground = 0xFF141417;

inline CefString toCef(const QString &s)
{
    CefString out;
    out.FromString(reinterpret_cast<const char16_t *>(s.utf16()), size_t(s.size()), true);
    return out;
}

inline CefString toCef(const QUrl &url)
{
    return toCef(url.toString(QUrl::FullyEncoded));
}

inline QString fromCef(const CefString &s)
{
    return QString(reinterpret_cast<const QChar *>(s.c_str()), qsizetype(s.length()));
}

inline QUrl urlFromCef(const CefString &s)
{
    return QUrl(fromCef(s));
}

// JSON object → CEF dictionary (for DevTools method parameters).
inline CefRefPtr<CefDictionaryValue> toCefDict(const QJsonObject &object)
{
    const QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Compact);
    CefRefPtr<CefValue> value = CefParseJSON(json.constData(), size_t(json.size()), JSON_PARSER_RFC);
    return value && value->GetType() == VTYPE_DICTIONARY ? value->GetDictionary() : CefDictionaryValue::Create();
}
