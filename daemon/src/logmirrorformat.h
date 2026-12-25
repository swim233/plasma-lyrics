#pragma once

#include <QString>
#include <QtGlobal>

namespace PlasmaLyrics {

// Which of mirrorMessage's three output shapes stderr gets, decided once at
// startup by detectStderrSink() (main.cpp). The log-file mirror always
// renders with StderrSink::Plain regardless.
enum class StderrSink { Tty, Journald, Plain };

// The real QLoggingCategory name (e.g. "plasmalyrics.resolver") is what
// QT_LOGGING_RULES, plasma-lyricsd.categories and any hand-written
// qtlogging.ini rule match against, so it must never change -- only what a
// human reads on a terminal or in the journal is shortened here.
QString displayCategory(const char *category);

QLatin1String typeName(QtMsgType type);

// journald's own syslog priority field is shown natively (colored,
// filterable via `journalctl -p`) once a line carries a "<N>" prefix -- see
// sd-daemon(3), "Log Levels and Priorities for Stream-Based Logging".
int syslogPriority(QtMsgType type);

QLatin1String ansiColor(QtMsgType type);

// The one format shared by the log file and by stderr whenever it is
// neither a terminal nor journald: timestamp and level are spelled out
// because nothing else -- no journal metadata, no human at a terminal --
// carries them there.
QString plainLine(const QString &timestamp, QtMsgType type, const QString &category, const QString &message);

// Renders the line mirrorMessage writes for the given sink. category is
// already display-stripped. When honorEnvPattern is true (QT_MESSAGE_PATTERN
// is set), patternedBody replaces the hand-rolled body verbatim. It must be
// rendered against the ORIGINAL, unstripped QMessageLogContext: Qt's own
// %{category} means the real QLoggingCategory name. journald's "<N>" prefix
// is still layered on separately in that case, since journald cannot parse
// pattern text, only that leading marker.
QString renderMirroredLine(StderrSink sink, QtMsgType type, const QString &category,
                           const QString &message, const QString &timestamp,
                           bool honorEnvPattern, const QString &patternedBody);

} // namespace PlasmaLyrics
