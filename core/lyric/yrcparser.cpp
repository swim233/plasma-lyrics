#include "yrcparser.h"

#include "lrcparser.h"
#include "timeline.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>

namespace PlasmaLyrics {
namespace {

constexpr qint64 kAnnotationToleranceMs = 25;

bool isPlaceholderAnnotation(const QString &text)
{
    const QString trimmed = text.trimmed();
    return trimmed.isEmpty() || trimmed == QStringLiteral("//");
}

std::optional<LyricLine> parseJsonCredit(const QString &rawLine)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(rawLine.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        return std::nullopt;
    }
    const auto object = document.object();
    if (!object.contains(QStringLiteral("t")) || !object.value(QStringLiteral("c")).isArray()) {
        return std::nullopt;
    }
    QString text;
    for (const auto &part : object.value(QStringLiteral("c")).toArray()) {
        text += part.toObject().value(QStringLiteral("tx")).toString();
    }
    if (text.trimmed().isEmpty()) {
        return std::nullopt;
    }
    return LyricLine{.startMs = object.value(QStringLiteral("t")).toInteger(),
                     .endMs = 0,
                     .text = text.trimmed(),
                     .translation = std::nullopt,
                     .romanization = std::nullopt,
                     .words = std::nullopt,
                     .credit = true};
}

const LyricLine *nearestAnnotation(const LyricLines &annotations, qint64 startMs,
                                   const QList<bool> &used, qsizetype *chosenIndex)
{
    const LyricLine *best = nullptr;
    qint64 bestDelta = kAnnotationToleranceMs + 1;
    qsizetype bestIndex = -1;
    for (qsizetype i = 0; i < annotations.size(); ++i) {
        if (used[i] || annotations[i].credit || isPlaceholderAnnotation(annotations[i].text)) {
            continue;
        }
        const qint64 delta = std::abs(annotations[i].startMs - startMs);
        if (delta < bestDelta) {
            bestDelta = delta;
            best = &annotations[i];
            bestIndex = i;
        }
    }
    if (chosenIndex) {
        *chosenIndex = bestIndex;
    }
    return best;
}

void attachAnnotationsByTime(LyricLines &lines, const LyricLines &annotations, bool romanization)
{
    if (annotations.isEmpty()) {
        return;
    }
    QList<bool> used(annotations.size(), false);
    for (auto &line : lines) {
        if (line.credit) {
            continue;
        }
        auto &slot = romanization ? line.romanization : line.translation;
        if (slot.has_value()) {
            continue;
        }
        qsizetype matchedIndex = -1;
        if (const LyricLine *candidate = nearestAnnotation(annotations, line.startMs, used, &matchedIndex)) {
            if (candidate->text != line.text) {
                slot = candidate->text;
                used[matchedIndex] = true;
            }
        }
    }
}

void attachFallbackLrcAnnotations(LyricLines &lines, const LyricLines &reference)
{
    if (reference.isEmpty()) {
        return;
    }
    qsizetype next = 0;
    for (auto &line : lines) {
        if (line.credit) {
            continue;
        }
        const QString normalized = line.text.simplified();
        if (normalized.isEmpty()) {
            continue;
        }
        for (qsizetype i = next; i < reference.size(); ++i) {
            const auto &candidate = reference[i];
            if (candidate.credit || candidate.text.simplified() != normalized) {
                continue;
            }
            if (!line.translation && candidate.translation && !isPlaceholderAnnotation(*candidate.translation)) {
                line.translation = *candidate.translation;
            }
            if (!line.romanization && candidate.romanization && !isPlaceholderAnnotation(*candidate.romanization)) {
                line.romanization = *candidate.romanization;
            }
            next = i + 1;
            break;
        }
    }
}

} // namespace

LyricDocument YrcParser::assemble(QStringView yrc,
                                  QStringView ytlrc,
                                  QStringView yromalrc,
                                  QStringView lrcFallback,
                                  QStringView tlyricFallback,
                                  QStringView romalrcFallback)
{
    static const QRegularExpression lineStart(QStringLiteral(R"(^\[(\d+),(\d+)\])"));
    static const QRegularExpression wordTag(QStringLiteral(R"(\((\d+),(\d+),(\d+)\))"));

    LyricLines lines;
    bool hasRealWords = false;

    if (!yrc.trimmed().isEmpty()) {
        const QString source = yrc.toString();
        for (QString rawLine : source.split(QLatin1Char('\n'))) {
            if (rawLine.endsWith(QLatin1Char('\r'))) {
                rawLine.chop(1);
            }
            const QString trimmed = rawLine.trimmed();
            if (trimmed.isEmpty()) {
                continue;
            }
            if (trimmed.startsWith(QLatin1Char('{'))) {
                if (auto credit = parseJsonCredit(trimmed)) {
                    lines.append(std::move(*credit));
                }
                continue;
            }
            const auto head = lineStart.match(trimmed);
            if (!head.hasMatch()) {
                continue;
            }
            bool startOk = false;
            bool durOk = false;
            const qint64 lineStartMs = head.capturedView(1).toLongLong(&startOk);
            const qint64 lineDurMs = head.capturedView(2).toLongLong(&durOk);
            if (!startOk || !durOk || lineStartMs < 0 || lineDurMs < 0) {
                continue;
            }

            QList<LyricWord> words;
            QString text;
            bool haveWord = false;
            bool validWords = true;
            bool lineHasDuration = false;
            qint64 wordStartMs = 0;
            qint64 wordDurMs = 0;
            qint64 prevWordStartMs = -1;
            qint64 lastWordEndMs = lineStartMs;
            qsizetype textFrom = 0;

            auto flushWord = [&](const QString &piece) {
                if (piece.isEmpty()) {
                    return;
                }
                if (wordStartMs < 0 || wordDurMs < 0 || wordStartMs < prevWordStartMs) {
                    validWords = false;
                    return;
                }
                prevWordStartMs = wordStartMs;
                const qint64 wordEndMs = wordStartMs + wordDurMs;
                if (wordDurMs > 0) {
                    lineHasDuration = true;
                }
                lastWordEndMs = std::max(lastWordEndMs, wordEndMs);
                words.append(LyricWord{.startMs = wordStartMs,
                                       .endMs = wordEndMs,
                                       .text = piece,
                                       .romanization = std::nullopt});
                text += piece;
            };

            auto it = wordTag.globalMatch(trimmed, head.capturedEnd());
            while (it.hasNext()) {
                const auto tag = it.next();
                if (haveWord) {
                    flushWord(trimmed.mid(textFrom, tag.capturedStart() - textFrom));
                }
                haveWord = true;
                bool wsOk = false;
                bool wdOk = false;
                wordStartMs = tag.capturedView(1).toLongLong(&wsOk);
                wordDurMs = tag.capturedView(2).toLongLong(&wdOk);
                if (!wsOk || !wdOk || wordStartMs < 0 || wordDurMs < 0) {
                    validWords = false;
                }
                textFrom = tag.capturedEnd();
            }
            if (haveWord) {
                flushWord(trimmed.mid(textFrom));
            }

            const QString body = text.trimmed();
            if (body.isEmpty()) {
                continue;
            }

            LyricLine line;
            line.startMs = lineStartMs;
            line.endMs = std::max(lineStartMs + lineDurMs, lastWordEndMs);
            line.text = body;
            if (validWords && lineHasDuration && !words.isEmpty()) {
                hasRealWords = true;
                line.words = std::move(words);
            }
            lines.append(std::move(line));
        }
    }

    if (!hasRealWords) {
        auto fallback = LrcParser::merge(lrcFallback, tlyricFallback);
        if (!romalrcFallback.trimmed().isEmpty()) {
            const auto parsedRoma = LrcParser::parse(romalrcFallback);
            attachAnnotationsByTime(fallback.lines, parsedRoma.lines, true);
        }
        return fallback;
    }

    std::stable_sort(lines.begin(), lines.end(), [](const LyricLine &a, const LyricLine &b) {
        return a.startMs < b.startMs;
    });

    if (!ytlrc.trimmed().isEmpty()) {
        attachAnnotationsByTime(lines, LrcParser::parse(ytlrc).lines, false);
    }
    if (!yromalrc.trimmed().isEmpty()) {
        attachAnnotationsByTime(lines, LrcParser::parse(yromalrc).lines, true);
    }

    // Fall back to LRC-aligned translation/romanization when YRC companions are absent.
    if (!tlyricFallback.trimmed().isEmpty()) {
        attachAnnotationsByTime(lines, LrcParser::parse(tlyricFallback).lines, false);
    }
    if (!romalrcFallback.trimmed().isEmpty()) {
        attachAnnotationsByTime(lines, LrcParser::parse(romalrcFallback).lines, true);
    }
    if (!lrcFallback.trimmed().isEmpty()
        && (!tlyricFallback.trimmed().isEmpty() || !romalrcFallback.trimmed().isEmpty())) {
        auto reference = LrcParser::merge(lrcFallback, tlyricFallback);
        if (!romalrcFallback.trimmed().isEmpty()) {
            attachAnnotationsByTime(reference.lines, LrcParser::parse(romalrcFallback).lines, true);
        }
        attachFallbackLrcAnnotations(lines, reference.lines);
    }

    finalizeEndTimes(lines);
    return LyricDocument{.lines = std::move(lines),
                         .offsetMs = 0,
                         .hasWords = true,
                         .metadata = {}};
}

} // namespace PlasmaLyrics
