#include "qishuiprovider.h"

#include "core/lyric/krcparser.h"
#include "core/lyric/lrcparser.h"
#include "providers/logging.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QUrlQuery>
#include <cmath>

namespace PlasmaLyrics {
namespace {

constexpr qsizetype kMaxLyricBytes = 2 * 1024 * 1024;

} // namespace

QishuiProvider::QishuiProvider(QUrl searchBaseUrl, QUrl lyricBaseUrl, int timeoutMs)
    : m_searchBaseUrl(std::move(searchBaseUrl))
    , m_lyricBaseUrl(std::move(lyricBaseUrl))
    , m_http(timeoutMs, lcQishui())
{
}

QString QishuiProvider::id() const
{
    return QStringLiteral("qishui");
}

bool QishuiProvider::isConfigured() const
{
    return m_searchBaseUrl.isValid() && !m_searchBaseUrl.isEmpty()
        && m_lyricBaseUrl.isValid() && !m_lyricBaseUrl.isEmpty();
}

QString QishuiProvider::cacheVersion() const
{
    return id() + QLatin1Char(':') + m_searchBaseUrl.toString(QUrl::FullyEncoded)
        + QLatin1Char('|') + m_lyricBaseUrl.toString(QUrl::FullyEncoded);
}

QList<Candidate> QishuiProvider::parseSearchResponse(const QByteArray &payload, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) {
            *error = parseError.errorString();
        }
        return {};
    }
    const QJsonObject root = doc.object();
    if (root.contains(QStringLiteral("errno")) && root.value(QStringLiteral("errno")).toInt() != 0) {
        if (error) {
            *error = QStringLiteral("qishui search failed (errno=%1)")
                         .arg(root.value(QStringLiteral("errno")).toInt());
        }
        return {};
    }
    const QJsonValue listVal = root.value(QStringLiteral("data")).toObject()
                                   .value(QStringLiteral("list"));
    if (!listVal.isArray()) {
        if (error) {
            *error = QStringLiteral("qishui search response has no data.list array");
        }
        return {};
    }
    QList<Candidate> candidates;
    for (const QJsonValue &entry : listVal.toArray()) {
        const QJsonObject item = entry.toObject();
        const QString id = item.value(QStringLiteral("item_id")).toString();
        if (id.isEmpty()) {
            continue;
        }
        const QString author = item.value(QStringLiteral("author_info")).toObject()
                                   .value(QStringLiteral("name"))
                                   .toString(item.value(QStringLiteral("author")).toString());
        Candidate candidate;
        candidate.trackId = id;
        candidate.title = item.value(QStringLiteral("title")).toString();
        if (!author.isEmpty()) {
            candidate.artists = {author};
        }
        candidate.lengthMs = static_cast<qint64>(
            std::llround(item.value(QStringLiteral("duration")).toDouble() * 1000.0));
        candidates.append(std::move(candidate));
    }
    return candidates;
}

std::optional<LyricDocument> QishuiProvider::parseLyricResponse(const QByteArray &payload,
                                                                QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error) {
            *error = parseError.errorString();
        }
        return std::nullopt;
    }
    const QJsonObject root = doc.object();
    const QJsonObject statusInfo = root.value(QStringLiteral("status_info")).toObject();
    if (statusInfo.contains(QStringLiteral("status_code"))
        && statusInfo.value(QStringLiteral("status_code")).toInt() != 0) {
        if (error) {
            *error = QStringLiteral("qishui lyric failed (status_code=%1)")
                         .arg(statusInfo.value(QStringLiteral("status_code")).toInt());
        }
        return std::nullopt;
    }
    if (!root.value(QStringLiteral("lyric")).isObject()) {
        if (error) {
            *error = QStringLiteral("qishui response has no lyric object");
        }
        return std::nullopt;
    }
    const QJsonObject lyric = root.value(QStringLiteral("lyric")).toObject();
    const QString content = lyric.value(QStringLiteral("content")).toString();
    if (content.isEmpty() || content.toUtf8().size() > kMaxLyricBytes) {
        return LyricDocument{};
    }
    const QString type = lyric.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("krc")) {
        return KrcParser::parse(content);
    }
    if (type == QStringLiteral("lrc")) {
        return LrcParser::parseBilingual(content);
    }
    return LyricDocument{};
}

void QishuiProvider::search(const TrackQuery &query, SearchCallback callback)
{
    QUrl url = m_searchBaseUrl.resolved(QUrl(QStringLiteral("/v2/search/type")));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("keyword"), searchKeywords(query));
    params.addQueryItem(QStringLiteral("search_type"), QStringLiteral("music"));
    params.addQueryItem(QStringLiteral("limit"), QStringLiteral("20"));
    params.addQueryItem(QStringLiteral("real_offset"), QStringLiteral("0"));
    params.addQueryItem(QStringLiteral("search_source"), QStringLiteral("qishui"));
    params.addQueryItem(QStringLiteral("aid"), QStringLiteral("386088"));
    url.setQuery(params);

    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Mozilla/5.0");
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

void QishuiProvider::fetch(const QString &trackId, FetchCallback callback)
{
    QUrl url = m_lyricBaseUrl.resolved(QUrl(QStringLiteral("/luna/h5/seo_track")));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("track_id"), trackId);
    params.addQueryItem(QStringLiteral("device_platform"), QStringLiteral("web"));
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
