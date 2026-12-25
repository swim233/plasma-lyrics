#include "deezerprovider.h"

#include "core/lyric/timeline.h"
#include "providers/logging.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <utility>

namespace PlasmaLyrics {
namespace {

QString canonicalText(QString value)
{
    static const QRegularExpression nonAlnum(QStringLiteral(R"([^\p{L}\p{N}]+)"));
    value = value.normalized(QString::NormalizationForm_KC).toCaseFolded();
    value.remove(nonAlnum);
    return value;
}

} // namespace

DeezerProvider::DeezerProvider(QUrl authUrl, QUrl pipeUrl, int timeoutMs)
    : m_authUrl(std::move(authUrl))
    , m_pipeUrl(std::move(pipeUrl))
    , m_http(timeoutMs, lcDeezer())
{
}

QString DeezerProvider::id() const
{
    return QStringLiteral("deezer");
}

bool DeezerProvider::isConfigured() const
{
    return m_authUrl.isValid() && !m_authUrl.isEmpty()
        && m_pipeUrl.isValid() && !m_pipeUrl.isEmpty();
}

QString DeezerProvider::cacheVersion() const
{
    return id() + QLatin1Char(':') + m_pipeUrl.toString(QUrl::FullyEncoded);
}

QList<Candidate> DeezerProvider::parseSearchResponse(const QJsonObject &data)
{
    QList<Candidate> candidates;
    const QJsonArray edges = data.value(QStringLiteral("search")).toObject()
                                 .value(QStringLiteral("results")).toObject()
                                 .value(QStringLiteral("tracks")).toObject()
                                 .value(QStringLiteral("edges")).toArray();
    for (const QJsonValue &entry : edges) {
        const QJsonObject node = entry.toObject().value(QStringLiteral("node")).toObject();
        const QString id = node.value(QStringLiteral("id")).toVariant().toString();
        if (id.isEmpty() || !node.value(QStringLiteral("hasSynchronizedLyrics")).toBool()) {
            continue;
        }
        QStringList artists;
        for (const QJsonValue &contrib :
             node.value(QStringLiteral("contributors")).toObject().value(QStringLiteral("edges")).toArray()) {
            const QString name = contrib.toObject().value(QStringLiteral("node")).toObject()
                                     .value(QStringLiteral("name")).toString();
            if (!name.isEmpty()) {
                artists.append(name);
            }
        }
        Candidate candidate;
        candidate.trackId = id;
        candidate.title = node.value(QStringLiteral("title")).toString();
        candidate.artists = artists;
        candidate.album = node.value(QStringLiteral("album")).toObject()
                              .value(QStringLiteral("displayTitle")).toString();
        candidate.lengthMs = static_cast<qint64>(
            std::llround(node.value(QStringLiteral("duration")).toDouble() * 1000.0));
        candidates.append(std::move(candidate));
    }
    return candidates;
}

std::optional<LyricDocument> DeezerProvider::parseLyricResponse(const QJsonObject &data)
{
    const QJsonObject lyrics = data.value(QStringLiteral("track")).toObject()
                                   .value(QStringLiteral("lyrics")).toObject();
    const QJsonArray syncLines = lyrics.value(QStringLiteral("synchronizedLines")).toArray();
    const QJsonArray wordLines = lyrics.value(QStringLiteral("synchronizedWordByWordLines")).toArray();

    LyricLines wordTimed;
    bool wordsValid = !wordLines.isEmpty();
    int agreed = 0;
    QSet<qsizetype> usedSync;

    for (const QJsonValue &entry : wordLines) {
        const QJsonObject lineObj = entry.toObject();
        const qint64 startMs = lineObj.value(QStringLiteral("start")).toInteger(-1);
        const qint64 endMs = lineObj.value(QStringLiteral("end")).toInteger(-1);
        if (startMs < 0 || endMs < startMs) {
            wordsValid = false;
            break;
        }
        const QJsonArray items = lineObj.value(QStringLiteral("words")).toArray();
        QList<LyricWord> words;
        QString text;
        bool lineHasDuration = false;
        qint64 prevStart = -1;
        for (qsizetype i = 0; i < items.size(); ++i) {
            const QJsonObject wObj = items[i].toObject();
            QString body = wObj.value(QStringLiteral("word")).toString().trimmed();
            if (body.isEmpty()) {
                continue;
            }
            if (i + 1 < items.size()) {
                body += QLatin1Char(' ');
            }
            const qint64 wStart = wObj.value(QStringLiteral("start")).toInteger(-1);
            const qint64 wEnd = wObj.value(QStringLiteral("end")).toInteger(-1);
            if (wStart < 0 || wEnd < wStart || wStart < prevStart
                || wStart < startMs - 1 || wEnd > endMs + 1) {
                wordsValid = false;
                break;
            }
            prevStart = wStart;
            if (wEnd > wStart) {
                lineHasDuration = true;
            }
            text += body;
            words.append(LyricWord{.startMs = wStart,
                                   .endMs = wEnd,
                                   .text = body,
                                   .romanization = std::nullopt});
        }
        if (!wordsValid || !lineHasDuration || words.isEmpty()) {
            wordsValid = false;
            break;
        }
        LyricLine line;
        line.startMs = startMs;
        line.endMs = endMs;
        line.text = text.trimmed();
        line.words = std::move(words);

        const QString key = canonicalText(line.text);
        for (qsizetype i = 0; i < syncLines.size(); ++i) {
            const QJsonObject syncObj = syncLines[i].toObject();
            if (usedSync.contains(i) || key.isEmpty()) {
                continue;
            }
            if (key == canonicalText(syncObj.value(QStringLiteral("line")).toString())
                && std::abs(syncObj.value(QStringLiteral("milliseconds")).toInteger(-10000) - startMs) <= 1500) {
                ++agreed;
                usedSync.insert(i);
                const QString tr = syncObj.value(QStringLiteral("lineTranslated")).toString().trimmed();
                if (!tr.isEmpty()) {
                    line.translation = tr;
                }
                break;
            }
        }
        wordTimed.append(std::move(line));
    }

    if (wordsValid && !wordTimed.isEmpty()
        && (syncLines.isEmpty() || static_cast<double>(agreed) >= static_cast<double>(wordTimed.size()) * 0.8)) {
        std::stable_sort(wordTimed.begin(), wordTimed.end(), [](const LyricLine &a, const LyricLine &b) {
            return a.startMs < b.startMs;
        });
        finalizeEndTimes(wordTimed);
        return LyricDocument{.lines = std::move(wordTimed),
                             .offsetMs = 0,
                             .hasWords = true,
                             .metadata = {}};
    }

    LyricLines lineTimed;
    for (const QJsonValue &entry : syncLines) {
        const QJsonObject row = entry.toObject();
        const QString text = row.value(QStringLiteral("line")).toString().trimmed();
        const qint64 startMs = row.value(QStringLiteral("milliseconds")).toInteger(-1);
        if (text.isEmpty() || startMs < 0) {
            continue;
        }
        LyricLine line;
        line.startMs = startMs;
        line.text = text;
        const QString tr = row.value(QStringLiteral("lineTranslated")).toString().trimmed();
        if (!tr.isEmpty()) {
            line.translation = tr;
        }
        lineTimed.append(std::move(line));
    }
    if (lineTimed.isEmpty()) {
        return LyricDocument{};
    }
    std::stable_sort(lineTimed.begin(), lineTimed.end(), [](const LyricLine &a, const LyricLine &b) {
        return a.startMs < b.startMs;
    });
    finalizeEndTimes(lineTimed);
    return LyricDocument{.lines = std::move(lineTimed),
                         .offsetMs = 0,
                         .hasWords = false,
                         .metadata = {}};
}

void DeezerProvider::ensureToken(std::function<void(QString, bool)> callback)
{
    if (!m_jwt.isEmpty() && m_jwtExpiresAt > QDateTime::currentSecsSinceEpoch() + 30) {
        callback({}, false);
        return;
    }
    m_tokenWaiters.append(std::move(callback));
    if (m_tokenWaiters.size() > 1) {
        return;
    }
    QNetworkRequest request(m_authUrl);
    request.setRawHeader("User-Agent", "Mozilla/5.0");
    m_http.send(request, {}, [this](HttpResponse response) {
        QString error = response.error;
        bool transportFailed = response.transportFailed;
        if (error.isEmpty() && response.body) {
            m_jwt = QJsonDocument::fromJson(*response.body).object()
                        .value(QStringLiteral("jwt")).toString();
            if (m_jwt.isEmpty()) {
                error = QStringLiteral("deezer anonymous authentication returned no jwt");
            } else {
                const QByteArray payload = QByteArray::fromBase64(
                    m_jwt.section(QLatin1Char('.'), 1, 1).toLatin1(),
                    QByteArray::Base64UrlEncoding);
                m_jwtExpiresAt = QJsonDocument::fromJson(payload).object()
                                     .value(QStringLiteral("exp")).toInteger(0);
                if (m_jwtExpiresAt <= 0) {
                    m_jwtExpiresAt = QDateTime::currentSecsSinceEpoch() + 300;
                }
            }
        }
        const auto waiters = std::exchange(m_tokenWaiters, {});
        for (const auto &done : waiters) {
            done(error, transportFailed);
        }
    });
}

void DeezerProvider::graphQl(const QString &operation, const QString &query,
                             const QJsonObject &variables, GraphQlCallback callback,
                             bool allowRefresh)
{
    ensureToken([this, operation, query, variables, callback = std::move(callback),
                 allowRefresh](QString authError, bool transportFailed) mutable {
        if (!authError.isEmpty()) {
            callback({}, std::move(authError), transportFailed);
            return;
        }
        const QJsonObject post{{QStringLiteral("operationName"), operation},
                               {QStringLiteral("query"), query},
                               {QStringLiteral("variables"), variables}};
        QNetworkRequest request(m_pipeUrl);
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        request.setRawHeader("User-Agent", "Mozilla/5.0");
        request.setRawHeader("Authorization", QByteArrayLiteral("Bearer ") + m_jwt.toUtf8());
        request.setRawHeader("Accept-Language",
                             operation == QStringLiteral("SearchTracks")
                                 ? QByteArrayLiteral("en")
                                 : QByteArrayLiteral("zh-CN"));
        m_http.send(request, QJsonDocument(post).toJson(QJsonDocument::Compact),
                    [this, operation, query, variables, callback = std::move(callback),
                     allowRefresh](HttpResponse response) mutable {
            QJsonParseError parseError;
            const QJsonObject root = response.body
                ? QJsonDocument::fromJson(*response.body, &parseError).object()
                : QJsonObject{};
            const QByteArray errorsJson =
                QJsonDocument(root.value(QStringLiteral("errors")).toArray()).toJson();
            if (allowRefresh
                && (response.httpStatus == 401
                    || errorsJson.contains(QByteArrayLiteral("JwtTokenExpiredError"))
                    || errorsJson.contains(QByteArrayLiteral("JwtTokenMissingError")))) {
                m_jwt.clear();
                m_jwtExpiresAt = 0;
                graphQl(operation, query, variables, std::move(callback), false);
                return;
            }
            if (!response.error.isEmpty() || !response.body) {
                callback({}, std::move(response.error), response.transportFailed);
                return;
            }
            if (parseError.error != QJsonParseError::NoError
                || root.value(QStringLiteral("data")).isNull()) {
                callback({}, QStringLiteral("malformed deezer GraphQL response"), false);
                return;
            }
            if (!root.value(QStringLiteral("errors")).toArray().isEmpty()
                && !errorsJson.contains(QByteArrayLiteral("LyricsNotFoundError"))) {
                callback({}, QStringLiteral("deezer GraphQL query failed"), false);
                return;
            }
            callback(root.value(QStringLiteral("data")).toObject(), {}, false);
        });
    });
}

void DeezerProvider::search(const TrackQuery &query, SearchCallback callback)
{
    static const QString gql = QStringLiteral(
        R"(query SearchTracks($query: String!, $first: Int!) {
  search(query: $query) { results { tracks(first: $first) { edges { node {
    id title duration hasSynchronizedLyrics
    contributors(first: 10) { edges { node { ... on Artist { name } } } }
    album { displayTitle }
  } } } } }
})");
    graphQl(QStringLiteral("SearchTracks"), gql,
            {{QStringLiteral("query"), searchKeywords(query)}, {QStringLiteral("first"), 10}},
            [callback = std::move(callback)](QJsonObject data, QString error,
                                             bool transportFailed) mutable {
        if (!error.isEmpty()) {
            callback({{}, std::move(error), transportFailed, QString()});
            return;
        }
        callback({parseSearchResponse(data), {}, false, QString()});
    });
}

void DeezerProvider::fetch(const QString &trackId, FetchCallback callback)
{
    static const QString gql = QStringLiteral(
        R"(query SynchronizedTrackLyrics($trackId: String!) {
  track(trackId: $trackId) { id lyrics { synchronizedLines { milliseconds line lineTranslated }
  synchronizedWordByWordLines { start end words { start end word } } } }
})");
    graphQl(QStringLiteral("SynchronizedTrackLyrics"), gql,
            {{QStringLiteral("trackId"), trackId}},
            [callback = std::move(callback)](QJsonObject data, QString error,
                                             bool transportFailed) mutable {
        if (!error.isEmpty()) {
            callback({std::nullopt, std::move(error), transportFailed});
            return;
        }
        callback({parseLyricResponse(data), {}, false});
    });
}

} // namespace PlasmaLyrics
