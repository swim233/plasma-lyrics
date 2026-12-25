#include "neteaseprovider.h"

#include "eapicipher.h"

#include "core/log/logformat.h"
#include "core/lyric/lrcparser.h"
#include "core/lyric/timeline.h"
#include "core/lyric/yrcparser.h"
#include "providers/logging.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDebug>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QTimer>
#include <QUrlQuery>
#include <QUuid>

namespace PlasmaLyrics {

NeteaseProvider::NeteaseProvider(QUrl baseUrl, int timeoutMs)
    : m_baseUrl(std::move(baseUrl))
    , m_timeoutMs(timeoutMs)
    , m_deviceId(QUuid::createUuid().toString(QUuid::WithoutBraces))
{
}

NeteaseProvider::~NeteaseProvider()
{
    const auto replies = m_replies;
    for (auto *reply : replies) {
        QObject::disconnect(reply, nullptr, nullptr, nullptr);
        reply->abort();
    }
}

QString NeteaseProvider::id() const
{
    return QStringLiteral("netease");
}

bool NeteaseProvider::isConfigured() const
{
    return m_baseUrl.isValid() && !m_baseUrl.isEmpty();
}

QString NeteaseProvider::cacheVersion() const
{
    return id() + QLatin1Char(':') + m_baseUrl.toString(QUrl::FullyEncoded);
}

int NeteaseProvider::timeoutForAttempt(int baseTimeoutMs, int attempt)
{
    if (attempt <= 1) {
        return baseTimeoutMs;
    }
    if (attempt == 2) {
        return baseTimeoutMs * 3 / 2;
    }
    return baseTimeoutMs * 2;
}

void NeteaseProvider::get(const QUrl &url, GetCallback callback)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("plasma-lyricsd/0.1"));
    request.setRawHeader("Referer", "https://music.163.com/");
    sendAttempt(request, {}, 1, std::move(callback));
}

void NeteaseProvider::postEapi(const QUrl &url, const QByteArray &body, const QByteArray &cookie,
                               GetCallback callback)
{
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded"));
    request.setRawHeader("User-Agent",
                         "Mozilla/5.0 (Windows NT 10.0; WOW64) AppleWebKit/537.36 "
                         "(KHTML, like Gecko) Safari/537.36 Chrome/91.0.4472.164 "
                         "NeteaseMusicDesktop/3.1.25");
    request.setRawHeader("Referer", "https://music.163.com/");
    request.setRawHeader("Cookie", cookie);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    sendAttempt(request, body, 1, std::move(callback));
}

void NeteaseProvider::sendAttempt(const QNetworkRequest &request, const QByteArray &body,
                                  int attempt, GetCallback callback)
{
    auto *reply = body.isNull() ? m_network.get(request) : m_network.post(request, body);
    const QUrl url = request.url();
    const QString method = body.isNull() ? QStringLiteral("GET") : QStringLiteral("POST");
    m_replies.insert(reply);
    QElapsedTimer timer;
    timer.start();
    auto *timeout = new QTimer(reply);
    timeout->setSingleShot(true);
    const auto timedOut = std::make_shared<bool>(false);
    QObject::connect(timeout, &QTimer::timeout, reply, [reply, timedOut] {
        *timedOut = true;
        reply->abort();
    });
    QObject::connect(reply, &QNetworkReply::finished, reply,
                     [this, request, body, url, method, attempt, callback = std::move(callback),
                      reply, timeout, timedOut, timer]() mutable {
        timeout->stop();
        const auto error = reply->error();
        const auto payload = reply->readAll();
        const auto httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        const int httpStatusCode = httpStatus.toInt();
        const bool transportFailed = !httpStatus.isValid()
            || (httpStatusCode >= 200 && httpStatusCode < 300);
        const qint64 elapsedMs = timer.elapsed();
        const QString statusText = httpStatus.isValid() ? QString::number(httpStatusCode)
                                                          : QStringLiteral("-");
        const QString errorText = *timedOut
            ? QStringLiteral("request timed out after %1 ms").arg(timeoutForAttempt(m_timeoutMs, attempt))
            : reply->errorString();
        if (error == QNetworkReply::NoError) {
            qCDebug(lcNetease).noquote()
                << QStringLiteral("http %1 %2 status=%3 bytes=%4 elapsed=%5ms attempt=%6/3")
                       .arg(method, url.toString(QUrl::EncodeSpaces), statusText)
                       .arg(payload.size()).arg(elapsedMs).arg(attempt);
        } else {
            qCDebug(lcNetease).noquote()
                << QStringLiteral("http %1 %2 status=%3 bytes=%4 elapsed=%5ms attempt=%6/3 error=%7")
                       .arg(method, url.toString(QUrl::EncodeSpaces), statusText)
                       .arg(payload.size()).arg(elapsedMs).arg(attempt)
                       .arg(quoted(errorText));
        }
        m_replies.remove(reply);
        reply->deleteLater();
        if (error == QNetworkReply::NoError) {
            callback(payload, {}, false);
            return;
        }
        // A response can have received its 2xx headers and still fail at the
        // transport layer (for example, a truncated body reports
        // RemoteHostClosedError).  That remains retryable.  Conversely,
        // QNetworkReply also represents non-success HTTP responses as
        // NetworkError values; those are server answers, not transient
        // transport failures.
        if (transportFailed && attempt < 3) {
            qCInfo(lcNetease).noquote()
                << QStringLiteral("retry %1/3 status=%2 elapsed=%3ms error=%4")
                       .arg(attempt + 1).arg(statusText).arg(elapsedMs).arg(quoted(errorText));
            sendAttempt(request, body, attempt + 1, std::move(callback));
            return;
        }
        callback(std::nullopt, errorText, transportFailed);
    });
    timeout->start(timeoutForAttempt(m_timeoutMs, attempt));
}

void NeteaseProvider::search(const TrackQuery &query, SearchCallback callback)
{
    QUrl url = m_baseUrl.resolved(QUrl(QStringLiteral("/api/search/get")));
    QUrlQuery urlQuery;
    urlQuery.addQueryItem(QStringLiteral("s"), searchKeywords(query));
    urlQuery.addQueryItem(QStringLiteral("type"), QStringLiteral("1"));
    urlQuery.addQueryItem(QStringLiteral("limit"), QStringLiteral("10"));
    url.setQuery(urlQuery);
    get(url, [callback = std::move(callback)](std::optional<QByteArray> payload, QString error,
                                               bool transportFailed) mutable {
        if (!payload) {
            callback({.candidates = {}, .error = std::move(error), .transportFailed = transportFailed, .cacheVersion = QString()});
            return;
        }
        QString parseError;
        auto candidates = parseSearchResponse(*payload, &parseError);
        callback({.candidates = std::move(candidates), .error = std::move(parseError), .transportFailed = false, .cacheVersion = QString()});
    });
}

void NeteaseProvider::fetch(const QString &trackId, FetchCallback callback)
{
    // Anonymous Windows desktop EAPI /eapi/song/lyric/v1 returns word-timed YRC,
    // ytlrc, and yromalrc alongside the line-level LRC fields without requiring
    // any account login or MUSIC_U cookie.
    const QJsonObject header{
        {QStringLiteral("os"), QStringLiteral("pc")},
        {QStringLiteral("appver"), QStringLiteral("3.1.25.204883")},
        {QStringLiteral("osver"), QStringLiteral("Microsoft-Windows-10-Professional-build-19045-64bit")},
        {QStringLiteral("channel"), QStringLiteral("netease")},
        {QStringLiteral("deviceId"), m_deviceId},
        {QStringLiteral("requestId"),
         QStringLiteral("%1_%2")
             .arg(QDateTime::currentMSecsSinceEpoch())
             .arg(QRandomGenerator::global()->bounded(1000), 4, 10, QLatin1Char('0'))},
    };
    const QJsonObject payload{
        {QStringLiteral("id"), trackId},
        {QStringLiteral("os"), QStringLiteral("pc")},
        {QStringLiteral("cp"), QStringLiteral("false")},
        {QStringLiteral("lv"), QStringLiteral("0")},
        {QStringLiteral("kv"), QStringLiteral("0")},
        {QStringLiteral("tv"), QStringLiteral("0")},
        {QStringLiteral("rv"), QStringLiteral("0")},
        {QStringLiteral("yv"), QStringLiteral("0")},
        {QStringLiteral("ytv"), QStringLiteral("0")},
        {QStringLiteral("yrv"), QStringLiteral("0")},
        {QStringLiteral("e_r"), false},
        {QStringLiteral("header"),
         QString::fromUtf8(QJsonDocument(header).toJson(QJsonDocument::Compact))},
    };
    const QByteArray form = EapiCipher::encryptForm(QStringLiteral("/api/song/lyric/v1"), payload);
    const QByteArray cookie = QStringLiteral(
        "os=pc; appver=3.1.25.204883; "
        "osver=Microsoft-Windows-10-Professional-build-19045-64bit; "
        "channel=netease; deviceId=%1").arg(m_deviceId).toUtf8();
    const QUrl eapiUrl = m_baseUrl.resolved(QUrl(QStringLiteral("/eapi/song/lyric/v1")));
    postEapi(eapiUrl, form, cookie,
             [callback = std::move(callback)](std::optional<QByteArray> payloadData, QString error,
                                              bool transportFailed) mutable {
        if (!payloadData) {
            callback({std::nullopt, std::move(error), transportFailed});
            return;
        }
        QString parseError;
        auto document = parseLyricResponse(*payloadData, &parseError);
        callback({std::move(document), std::move(parseError), false});
    });
}

QList<Candidate> NeteaseProvider::parseSearchResponse(const QByteArray &payload, QString *error)
{
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error) {
            *error = parseError.errorString();
        }
        return {};
    }
    QList<Candidate> candidates;
    const auto songs = document.object().value(QStringLiteral("result")).toObject()
                           .value(QStringLiteral("songs")).toArray();
    for (const auto &value : songs) {
        const auto song = value.toObject();
        QStringList artists;
        const auto artistValues = song.contains(QStringLiteral("artists"))
            ? song.value(QStringLiteral("artists")).toArray()
            : song.value(QStringLiteral("ar")).toArray();
        for (const auto &artist : artistValues) {
            artists.append(artist.toObject().value(QStringLiteral("name")).toString());
        }
        const auto albumObject = song.contains(QStringLiteral("album"))
            ? song.value(QStringLiteral("album")).toObject()
            : song.value(QStringLiteral("al")).toObject();
        // transNames carries the storefront's localized title (e.g. "偶像" for
        // "アイドル"); alias is deliberately not read here -- it's anime/show
        // tie-in text (e.g. "TV动画《我推的孩子》片头曲"), not a title translation.
        QStringList alternateTitles;
        for (const auto &alternate : song.value(QStringLiteral("transNames")).toArray()) {
            const auto text = alternate.toString();
            if (!text.isEmpty()) {
                alternateTitles.append(text);
            }
        }
        candidates.append({.trackId = QString::number(song.value(QStringLiteral("id")).toInteger()),
                           .title = song.value(QStringLiteral("name")).toString(),
                           .artists = artists,
                           .album = albumObject.value(QStringLiteral("name")).toString(),
                           .lengthMs = song.contains(QStringLiteral("duration"))
                               ? song.value(QStringLiteral("duration")).toInteger()
                               : song.value(QStringLiteral("dt")).toInteger(),
                           .alternateTitles = alternateTitles,
                           .contentId = QString(),
                           .platformIds = {},
                           .authors = {}});
    }
    return candidates;
}

std::optional<LyricDocument> NeteaseProvider::parseLyricResponse(const QByteArray &payload, QString *error)
{
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error) {
            *error = parseError.errorString();
        }
        return std::nullopt;
    }
    const auto root = document.object();
    if (root.value(QStringLiteral("nolyric")).toBool()
        || root.value(QStringLiteral("uncollected")).toBool()
        || root.value(QStringLiteral("pureMusic")).toBool()) {
        return LyricDocument{};
    }
    const auto origin = root.value(QStringLiteral("lrc")).toObject().value(QStringLiteral("lyric")).toString();
    const auto translation = root.value(QStringLiteral("tlyric")).toObject().value(QStringLiteral("lyric")).toString();
    const auto romanization = root.value(QStringLiteral("romalrc")).toObject().value(QStringLiteral("lyric")).toString();
    const auto yrc = root.value(QStringLiteral("yrc")).toObject().value(QStringLiteral("lyric")).toString();
    const auto ytlrc = root.value(QStringLiteral("ytlrc")).toObject().value(QStringLiteral("lyric")).toString();
    const auto yromalrc = root.value(QStringLiteral("yromalrc")).toObject().value(QStringLiteral("lyric")).toString();
    if (origin.isEmpty() && yrc.isEmpty()
        && !root.contains(QStringLiteral("lrc")) && !root.contains(QStringLiteral("yrc"))) {
        if (error) {
            *error = QStringLiteral("response has no lrc field");
        }
        return std::nullopt;
    }
    return YrcParser::assemble(yrc, ytlrc, yromalrc, origin, translation, romanization);
}

} // namespace PlasmaLyrics
