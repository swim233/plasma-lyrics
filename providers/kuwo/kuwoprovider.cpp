#include "kuwoprovider.h"

#include "core/lyric/lrcparser.h"
#include "core/lyric/timeline.h"
#include "providers/logging.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>

namespace PlasmaLyrics {
namespace {

constexpr qsizetype kMaxLyricBytes = 2 * 1024 * 1024;

QString unescapeEntities(QString value)
{
    value.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
    value.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    value.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    value.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    value.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    value.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    return value;
}

qint64 parseTimestampMs(QStringView value)
{
    const auto parts = value.toString().split(QLatin1Char(':'));
    if (parts.size() != 2) {
        return -1;
    }
    bool minOk = false;
    bool secOk = false;
    const qint64 minutes = parts[0].toLongLong(&minOk);
    const double seconds = parts[1].toDouble(&secOk);
    if (!minOk || !secOk || minutes < 0 || !std::isfinite(seconds) || seconds < 0.0) {
        return -1;
    }
    return static_cast<qint64>(std::llround((static_cast<double>(minutes) * 60.0 + seconds) * 1000.0));
}

} // namespace

KuwoProvider::KuwoProvider(QUrl searchBaseUrl, QUrl lyricBaseUrl, int timeoutMs)
    : m_searchBaseUrl(std::move(searchBaseUrl))
    , m_lyricBaseUrl(std::move(lyricBaseUrl))
    , m_http(timeoutMs, lcKuwo())
{
}

QString KuwoProvider::id() const
{
    return QStringLiteral("kuwo");
}

bool KuwoProvider::isConfigured() const
{
    return m_searchBaseUrl.isValid() && !m_searchBaseUrl.isEmpty()
        && m_lyricBaseUrl.isValid() && !m_lyricBaseUrl.isEmpty();
}

QString KuwoProvider::cacheVersion() const
{
    return id() + QLatin1Char(':') + m_searchBaseUrl.toString(QUrl::FullyEncoded)
        + QLatin1Char('|') + m_lyricBaseUrl.toString(QUrl::FullyEncoded);
}

QList<Candidate> KuwoProvider::parseSearchResponse(const QByteArray &payload, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) {
            *error = parseError.errorString();
        }
        return {};
    }
    const QJsonValue absList = doc.object().value(QStringLiteral("abslist"));
    if (!absList.isArray()) {
        if (error) {
            *error = QStringLiteral("kuwo search response has no abslist array");
        }
        return {};
    }
    QList<Candidate> candidates;
    for (const QJsonValue &entry : absList.toArray()) {
        const QJsonObject item = entry.toObject();
        const QString rid = item.value(QStringLiteral("MUSICRID")).toString().section(QLatin1Char('_'), -1);
        if (rid.isEmpty()) {
            continue;
        }
        const QString durationText = item.value(QStringLiteral("DURATION")).toString();
        double seconds = durationText.toDouble();
        if (durationText.contains(QLatin1Char(':'))) {
            seconds = durationText.section(QLatin1Char(':'), 0, 0).toDouble() * 60.0
                + durationText.section(QLatin1Char(':'), 1).toDouble();
        }
        Candidate candidate;
        candidate.trackId = rid;
        candidate.title = unescapeEntities(item.value(QStringLiteral("SONGNAME")).toString());
        const QString artist = unescapeEntities(item.value(QStringLiteral("ARTIST")).toString());
        if (!artist.isEmpty()) {
            candidate.artists = artist.split(QLatin1Char('&'), Qt::SkipEmptyParts);
            for (auto &name : candidate.artists) {
                name = name.trimmed();
            }
        }
        candidate.album = unescapeEntities(item.value(QStringLiteral("ALBUM")).toString());
        candidate.lengthMs = static_cast<qint64>(std::llround(seconds * 1000.0));
        candidates.append(std::move(candidate));
    }
    return candidates;
}

std::optional<LyricDocument> KuwoProvider::parseLyricResponse(const QByteArray &payload,
                                                              QString *error)
{
    if (payload.isEmpty()) {
        return LyricDocument{};
    }
    if (payload.size() > kMaxLyricBytes
        || !payload.left(10).toLower().startsWith(QByteArrayLiteral("tp=content"))) {
        if (error) {
            *error = QStringLiteral("unexpected kuwo lyric header");
        }
        return std::nullopt;
    }
    const qsizetype sep = payload.indexOf(QByteArrayLiteral("\r\n\r\n"));
    if (sep < 0) {
        if (error) {
            *error = QStringLiteral("malformed kuwo lyric envelope");
        }
        return std::nullopt;
    }
    const auto inflated = inflateZlib(payload.mid(sep + 4), kMaxLyricBytes);
    if (!inflated) {
        if (error) {
            *error = QStringLiteral("failed to inflate kuwo lyric payload");
        }
        return std::nullopt;
    }
    const auto decoded = QByteArray::fromBase64Encoding(
        inflated->trimmed(), QByteArray::AbortOnBase64DecodingErrors);
    if (decoded.decodingStatus != QByteArray::Base64DecodingStatus::Ok) {
        if (error) {
            *error = QStringLiteral("failed to decode base64 kuwo lyric payload");
        }
        return std::nullopt;
    }
    QByteArray data = decoded.decoded;
    static const QByteArray key = QByteArrayLiteral("yeelion");
    for (qsizetype i = 0; i < data.size(); ++i) {
        data[i] = static_cast<char>(
            static_cast<quint8>(data[i]) ^ static_cast<quint8>(key[i % key.size()]));
    }
    const QString content = QString::fromUtf8(data);

    auto lineTimedFallback = [&content] {
        static const QRegularExpression kuwoMarks(QStringLiteral(R"(<[-0-9,]+>)"));
        QString plain = content;
        plain.remove(kuwoMarks);
        return LrcParser::parseBilingual(plain);
    };

    static const QRegularExpression kuwoHeader(QStringLiteral(R"(\[kuwo:([0-7]+)\])"));
    const auto headerMatch = kuwoHeader.match(content);
    if (!headerMatch.hasMatch()) {
        return lineTimedFallback();
    }
    bool octalOk = false;
    const int value = headerMatch.captured(1).toInt(&octalOk, 8);
    const int k1 = value / 10;
    const int k2 = value % 10;
    if (!octalOk || k1 == 0 || k2 == 0) {
        return lineTimedFallback();
    }

    static const QRegularExpression rowRe(QStringLiteral(R"(^\[(\d{1,3}:\d{2}\.\d{1,3})\](.*)$)"));
    static const QRegularExpression markerRe(QStringLiteral(R"(<(-?\d+),(-?\d+)(?:,-?\d+)?>)"));

    LyricLines lines;
    bool hasWords = false;
    for (QString rawLine : content.split(QLatin1Char('\n'))) {
        const auto match = rowRe.match(rawLine.trimmed());
        if (!match.hasMatch()) {
            continue;
        }
        const qint64 lineStartMs = parseTimestampMs(match.capturedView(1));
        if (lineStartMs < 0) {
            continue;
        }
        const QString body = match.captured(2);
        QList<QRegularExpressionMatch> marks;
        auto it = markerRe.globalMatch(body);
        while (it.hasNext()) {
            marks.append(it.next());
        }
        if (marks.isEmpty()) {
            continue;
        }
        QList<LyricWord> words;
        QString plain;
        bool valid = true;
        for (qsizetype i = 0; i < marks.size(); ++i) {
            bool okA = false;
            bool okB = false;
            const double a = marks[i].capturedView(1).toDouble(&okA);
            const double b = marks[i].capturedView(2).toDouble(&okB);
            if (!okA || !okB || !std::isfinite(a) || !std::isfinite(b)) {
                valid = false;
                break;
            }
            const qint64 wordStartMs = lineStartMs
                + static_cast<qint64>(std::llround(std::abs(a + b) / (2.0 * k1)));
            const qint64 wordEndMs = wordStartMs
                + static_cast<qint64>(std::llround(std::abs(a - b) / (2.0 * k2)));
            const qsizetype endPos = i + 1 < marks.size() ? marks[i + 1].capturedStart() : body.size();
            const QString piece = body.mid(marks[i].capturedEnd(), endPos - marks[i].capturedEnd());
            plain += piece;
            if (!piece.isEmpty()) {
                words.append(LyricWord{.startMs = wordStartMs,
                                       .endMs = std::max(wordStartMs, wordEndMs),
                                       .text = piece,
                                       .romanization = std::nullopt});
            }
        }
        if (!valid || words.isEmpty() || plain.trimmed().isEmpty()) {
            continue;
        }
        for (qsizetype i = 0; i + 1 < words.size(); ++i) {
            if (words[i + 1].startMs >= words[i].startMs) {
                words[i].endMs = std::min(words[i].endMs, words[i + 1].startMs);
            }
        }
        const bool lineHasDuration = std::any_of(words.cbegin(), words.cend(), [](const LyricWord &w) {
            return w.endMs > w.startMs;
        });
        if (!lineHasDuration) {
            continue;
        }
        hasWords = true;
        lines.append(LyricLine{.startMs = lineStartMs,
                               .endMs = std::max(lineStartMs, words.last().endMs),
                               .text = plain.trimmed(),
                               .translation = std::nullopt,
                               .romanization = std::nullopt,
                               .words = std::move(words),
                               .credit = false});
    }

    if (!hasWords || lines.isEmpty()) {
        return lineTimedFallback();
    }

    std::stable_sort(lines.begin(), lines.end(), [](const LyricLine &a, const LyricLine &b) {
        return a.startMs < b.startMs;
    });
    finalizeEndTimes(lines);
    return LyricDocument{.lines = std::move(lines),
                         .offsetMs = 0,
                         .hasWords = true,
                         .metadata = {}};
}

void KuwoProvider::search(const TrackQuery &query, SearchCallback callback)
{
    QUrl url = m_searchBaseUrl.resolved(QUrl(QStringLiteral("/r.s")));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("all"), searchKeywords(query));
    params.addQueryItem(QStringLiteral("ft"), QStringLiteral("music"));
    params.addQueryItem(QStringLiteral("itemset"), QStringLiteral("web_2013"));
    params.addQueryItem(QStringLiteral("client"), QStringLiteral("kt"));
    params.addQueryItem(QStringLiteral("pn"), QStringLiteral("0"));
    params.addQueryItem(QStringLiteral("rn"), QStringLiteral("10"));
    params.addQueryItem(QStringLiteral("rformat"), QStringLiteral("json"));
    params.addQueryItem(QStringLiteral("encoding"), QStringLiteral("utf8"));
    params.addQueryItem(QStringLiteral("pcjson"), QStringLiteral("1"));
    params.addQueryItem(QStringLiteral("vipver"), QStringLiteral("1"));
    url.setQuery(params);

    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Mozilla/5.0");
    request.setRawHeader("Referer", "https://www.kuwo.cn/");
    m_http.send(request, {}, [callback = std::move(callback)](HttpResponse response) mutable {
        if (!response.error.isEmpty() || !response.body) {
            callback({{}, std::move(response.error), response.transportFailed, QString()});
            return;
        }
        QString parseError;
        auto candidates = parseSearchResponse(*response.body, &parseError);
        callback({std::move(candidates), std::move(parseError), false, QString()});
    });
}

void KuwoProvider::fetch(const QString &trackId, FetchCallback callback)
{
    QUrl url = m_lyricBaseUrl.resolved(QUrl(QStringLiteral("/mobi.s")));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("f"), QStringLiteral("web"));
    params.addQueryItem(QStringLiteral("type"), QStringLiteral("lyric"));
    params.addQueryItem(QStringLiteral("lrcx"), QStringLiteral("1"));
    params.addQueryItem(QStringLiteral("encode"), QStringLiteral("utf8"));
    params.addQueryItem(QStringLiteral("rid"), trackId);
    url.setQuery(params);

    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Mozilla/5.0");
    m_http.send(request, {}, [callback = std::move(callback)](HttpResponse response) mutable {
        if (!response.error.isEmpty() || !response.body) {
            callback({std::nullopt, std::move(response.error), response.transportFailed});
            return;
        }
        QString parseError;
        auto document = parseLyricResponse(*response.body, &parseError);
        callback({std::move(document), std::move(parseError), false});
    });
}

} // namespace PlasmaLyrics
