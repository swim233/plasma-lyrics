#include "krcparser.h"

#include "timeline.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>

namespace PlasmaLyrics {

LyricDocument KrcParser::parse(QStringView source)
{
    static const QRegularExpression lineRe(QStringLiteral(R"(^\[(\d+),(\d+)\](.*)$)"));
    static const QRegularExpression wordRe(QStringLiteral(R"(<(\d+),(\d+),\d+>([^<]*))"));
    static const QRegularExpression langRe(QStringLiteral(R"(\[language:([^\]]+)\])"));

    const QString text = source.toString();
    LyricLines lines;
    bool hasWords = false;

    for (QString rawLine : text.split(QLatin1Char('\n'))) {
        if (rawLine.endsWith(QLatin1Char('\r'))) {
            rawLine.chop(1);
        }
        const auto match = lineRe.match(rawLine.trimmed());
        if (!match.hasMatch()) {
            continue;
        }
        bool startOk = false;
        bool durOk = false;
        const qint64 lineStartMs = match.capturedView(1).toLongLong(&startOk);
        const qint64 lineDurMs = match.capturedView(2).toLongLong(&durOk);
        if (!startOk || !durOk || lineStartMs < 0 || lineDurMs < 0) {
            continue;
        }

        const QString body = match.captured(3);
        auto it = wordRe.globalMatch(body);
        QList<LyricWord> words;
        QString plain;
        qint64 prevWordStartMs = -1;
        qint64 lastWordEndMs = lineStartMs;
        bool valid = true;
        bool lineHasDuration = false;

        while (it.hasNext()) {
            const auto w = it.next();
            bool relOk = false;
            bool wdOk = false;
            const qint64 relStartMs = w.capturedView(1).toLongLong(&relOk);
            const qint64 wordDurMs = w.capturedView(2).toLongLong(&wdOk);
            const QString piece = w.captured(3);
            if (!relOk || !wdOk || relStartMs < 0 || wordDurMs < 0) {
                valid = false;
                break;
            }
            const qint64 wordStartMs = lineStartMs + relStartMs;
            if (wordStartMs < prevWordStartMs) {
                valid = false;
                break;
            }
            prevWordStartMs = wordStartMs;
            const qint64 wordEndMs = wordStartMs + wordDurMs;
            if (wordDurMs > 0) {
                lineHasDuration = true;
            }
            lastWordEndMs = std::max(lastWordEndMs, wordEndMs);
            plain += piece;
            if (!piece.isEmpty()) {
                words.append(LyricWord{.startMs = wordStartMs,
                                       .endMs = wordEndMs,
                                       .text = piece,
                                       .romanization = std::nullopt});
            }
        }

        if (!valid || !lineHasDuration || words.isEmpty() || plain.trimmed().isEmpty()) {
            continue;
        }
        hasWords = true;
        lines.append(LyricLine{.startMs = lineStartMs,
                               .endMs = std::max(lineStartMs + lineDurMs, lastWordEndMs),
                               .text = plain.trimmed(),
                               .translation = std::nullopt,
                               .romanization = std::nullopt,
                               .words = std::move(words),
                               .credit = false});
    }

    if (lines.isEmpty()) {
        return {};
    }

    // Embedded [language:<base64 JSON>] carries row-aligned translations (type == 1)
    // and romanization (type == 0) in the original row order before sorting.
    const auto langMatch = langRe.match(text);
    if (langMatch.hasMatch()) {
        const QByteArray decoded = QByteArray::fromBase64(langMatch.captured(1).toLatin1());
        const QJsonArray content = QJsonDocument::fromJson(decoded).object()
                                       .value(QStringLiteral("content")).toArray();
        for (const QJsonValue &langVal : content) {
            const QJsonObject obj = langVal.toObject();
            const QJsonArray rows = obj.value(QStringLiteral("lyricContent")).toArray();
            if (rows.size() != lines.size()) {
                continue;
            }
            const bool isTranslation = obj.value(QStringLiteral("type")).toInt(-1) == 1;
            const bool isRomanization = obj.value(QStringLiteral("type")).toInt(-1) == 0;
            if (!isTranslation && !isRomanization) {
                continue;
            }
            for (qsizetype i = 0; i < rows.size(); ++i) {
                QString joined;
                for (const QJsonValue &part : rows[i].toArray()) {
                    joined += part.toString();
                }
                const QString trimmed = joined.trimmed();
                if (trimmed.isEmpty() || trimmed == QStringLiteral("//")) {
                    continue;
                }
                if (isTranslation) {
                    lines[i].translation = trimmed;
                } else {
                    lines[i].romanization = trimmed;
                }
            }
        }
    }

    std::stable_sort(lines.begin(), lines.end(), [](const LyricLine &a, const LyricLine &b) {
        return a.startMs < b.startMs;
    });
    finalizeEndTimes(lines);
    return LyricDocument{.lines = std::move(lines),
                         .offsetMs = 0,
                         .hasWords = hasWords,
                         .metadata = {}};
}

} // namespace PlasmaLyrics
