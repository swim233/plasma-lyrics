#pragma once

#include <QString>

namespace PlasmaLyrics {

// Quotes a log field value. Some upstream error strings (Qt's own "Protocol
// "%1" is unknown", for one) already carry double quotes, which would
// otherwise break the key=value line they land in.
inline QString quoted(const QString &value)
{
    QString result;
    result.reserve(value.size() + 2);
    result.append(QLatin1Char('"'));
    for (const QChar &ch : value) {
        if (ch == QLatin1Char('\\')) {
            result.append(QLatin1String("\\\\"));
        } else if (ch == QLatin1Char('"')) {
            result.append(QLatin1String("\\\""));
        } else if (ch == QLatin1Char('\n')) {
            result.append(QLatin1String("\\n"));
        } else if (ch == QLatin1Char('\r')) {
            result.append(QLatin1String("\\r"));
        } else {
            result.append(ch);
        }
    }
    result.append(QLatin1Char('"'));
    return result;
}

} // namespace PlasmaLyrics
