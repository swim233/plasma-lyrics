#include "logmirrorformat.h"

#include <QStringList>

namespace PlasmaLyrics {

QString displayCategory(const char *category)
{
    QString name = QString::fromUtf8(category);
    static const QString prefix = QStringLiteral("plasmalyrics.");
    if (name.startsWith(prefix)) {
        name.remove(0, prefix.size());
    }
    return name;
}

QLatin1String typeName(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg: return QLatin1String("debug");
    case QtInfoMsg: return QLatin1String("info");
    case QtWarningMsg: return QLatin1String("warning");
    case QtCriticalMsg: return QLatin1String("critical");
    case QtFatalMsg: return QLatin1String("fatal");
    }
    return QLatin1String("info");
}

// Matches Qt's own QtMsgType -> syslog priority mapping (see qlogging.cpp's
// journald backend), not an independent choice: lines logged before main()
// installs mirrorMessage go through Qt's native journald sink. A different
// mapping here would give one severity two priorities within one journal,
// which breaks `journalctl -p crit` (or any other priority filter).
int syslogPriority(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg: return 7;
    case QtInfoMsg: return 6;
    case QtWarningMsg: return 4;
    case QtCriticalMsg: return 2;
    case QtFatalMsg: return 1;
    }
    return 6;
}

QLatin1String ansiColor(QtMsgType type)
{
    switch (type) {
    case QtDebugMsg: return QLatin1String("\x1b[2m");
    case QtInfoMsg: return QLatin1String("");
    case QtWarningMsg: return QLatin1String("\x1b[33m");
    case QtCriticalMsg: return QLatin1String("\x1b[31m");
    case QtFatalMsg: return QLatin1String("\x1b[1;31m");
    }
    return QLatin1String("");
}

QString plainLine(const QString &timestamp, QtMsgType type, const QString &category, const QString &message)
{
    return QStringLiteral("[%1] %2 %3 %4").arg(timestamp, typeName(type), category, message);
}

QString renderMirroredLine(StderrSink sink, QtMsgType type, const QString &category,
                           const QString &message, const QString &timestamp,
                           bool honorEnvPattern, const QString &patternedBody)
{
    switch (sink) {
    case StderrSink::Journald: {
        // No timestamp, no level word: journald already stores both per
        // entry (`journalctl -o short-precise` shows the microseconds).
        const QString body = honorEnvPattern
            ? patternedBody
            : QStringLiteral("%1 %2").arg(category, message);
        // journald splits stdout/stderr on newlines and treats each
        // physical line as its own entry, so a prefix on only the first
        // line leaves every continuation line at journald's default
        // priority. This project's own log lines never contain embedded
        // newlines (quoted() escapes them -- see core/log/logformat.h and
        // DESIGN.md decision 61), but Qt's own multi-line warnings do.
        const QString prefix = QStringLiteral("<%1>").arg(syslogPriority(type));
        const QStringList lines = body.split(QLatin1Char('\n'));
        QStringList prefixedLines;
        prefixedLines.reserve(lines.size());
        for (const QString &line : lines) {
            prefixedLines.append(prefix + line);
        }
        return prefixedLines.join(QLatin1Char('\n'));
    }
    case StderrSink::Tty: {
        const QString line = honorEnvPattern ? patternedBody : plainLine(timestamp, type, category, message);
        const QLatin1String color = ansiColor(type);
        return color.isEmpty() ? line : color + line + QLatin1String("\x1b[0m");
    }
    case StderrSink::Plain:
        return honorEnvPattern ? patternedBody : plainLine(timestamp, type, category, message);
    }
    // All three enumerators return above; an out-of-range StderrSink value
    // here is undefined behavior. Q_UNREACHABLE() rather than a fallback
    // line: a fabricated plain line could pass for correct output instead
    // of surfacing the bug.
    Q_UNREACHABLE();
}

} // namespace PlasmaLyrics
