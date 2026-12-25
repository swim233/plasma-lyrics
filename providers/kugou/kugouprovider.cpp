#include "kugouprovider.h"

#include "core/lyric/krcparser.h"
#include "core/lyric/lrcparser.h"
#include "providers/logging.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QUrlQuery>

namespace PlasmaLyrics {
namespace {

constexpr qsizetype kMaxKrcBytes = 2 * 1024 * 1024;

QStringList splitArtists(const QString &raw)
{
    QString normalized = raw;
    normalized.replace(QStringLiteral("、"), QStringLiteral("/"));
    normalized.replace(QStringLiteral(" / "), QStringLiteral("/"));
    QStringList artists;
    for (const QString &part : normalized.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty()) {
            artists.append(trimmed);
        }
    }
    return artists;
}

} // namespace

KugouProvider::KugouProvider(QUrl baseUrl, int timeoutMs)
    : m_baseUrl(std::move(baseUrl))
    , m_http(timeoutMs, lcKugou())
{
}

QString KugouProvider::id() const
{
    return QStringLiteral("kugou");
}

bool KugouProvider::isConfigured() const
{
    return m_baseUrl.isValid() && !m_baseUrl.isEmpty();
}

QString KugouProvider::cacheVersion() const
{
    return id() + QLatin1Char(':') + m_baseUrl.toString(QUrl::FullyEncoded);
}

QByteArray KugouProvider::decodeKrc(const QByteArray &encoded)
{
    if (!encoded.startsWith(QByteArrayLiteral("krc1")) || encoded.size() > kMaxKrcBytes) {
        return {};
    }
    QByteArray data = encoded.mid(4);
    static const QByteArray key = QByteArray::fromHex(QByteArrayLiteral("404761775e3274475136312dced26e69"));
    for (qsizetype i = 0; i < data.size(); ++i) {
        data[i] = static_cast<char>(static_cast<quint8>(data[i]) ^ static_cast<quint8>(key[i % 16]));
    }
    return inflateZlib(data, kMaxKrcBytes).value_or(QByteArray{});
}

QList<Candidate> KugouProvider::parseSearchResponse(const QByteArray &payload, QString *error)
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
    const int status = root.value(QStringLiteral("status")).toInt(0);
    if (status != 200 || !root.value(QStringLiteral("candidates")).isArray()) {
        if (error) {
            *error = QStringLiteral("kugou search failed (status=%1)").arg(status);
        }
        return {};
    }
    QList<Candidate> candidates;
    for (const QJsonValue &entry : root.value(QStringLiteral("candidates")).toArray()) {
        const QJsonObject item = entry.toObject();
        const QString id = item.value(QStringLiteral("id")).toString();
        const QString accessKey = item.value(QStringLiteral("accesskey")).toString();
        if (id.isEmpty() || accessKey.isEmpty()) {
            continue;
        }
        Candidate candidate;
        candidate.trackId = id;
        candidate.contentId = id + QLatin1Char('\x1f') + accessKey;
        candidate.title = item.value(QStringLiteral("song")).toString();
        candidate.artists = splitArtists(item.value(QStringLiteral("singer")).toString());
        candidate.lengthMs = item.value(QStringLiteral("duration")).toInteger();
        candidates.append(std::move(candidate));
    }
    return candidates;
}

std::optional<LyricDocument> KugouProvider::parseDownloadResponse(const QByteArray &payload,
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
    if (root.contains(QStringLiteral("status")) && root.value(QStringLiteral("status")).toInt() != 200) {
        if (error) {
            *error = QStringLiteral("kugou download failed (status=%1)")
                         .arg(root.value(QStringLiteral("status")).toInt());
        }
        return std::nullopt;
    }
    const QString contentB64 = root.value(QStringLiteral("content")).toString();
    if (contentB64.isEmpty()) {
        return LyricDocument{};
    }
    const QByteArray raw = QByteArray::fromBase64(contentB64.toLatin1());
    const QByteArray plain = decodeKrc(raw);
    if (!plain.isEmpty()) {
        return KrcParser::parse(QString::fromUtf8(plain));
    }
    // Fallback if server returned plain LRC bytes instead of encrypted KRC.
    if (!raw.startsWith(QByteArrayLiteral("krc1"))) {
        auto fallback = LrcParser::parseBilingual(QString::fromUtf8(raw));
        if (!fallback.lines.isEmpty()) {
            return fallback;
        }
    }
    if (error) {
        *error = QStringLiteral("failed to decode KRC payload");
    }
    return std::nullopt;
}

void KugouProvider::search(const TrackQuery &query, SearchCallback callback)
{
    QUrl url = m_baseUrl.resolved(QUrl(QStringLiteral("/search")));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("ver"), QStringLiteral("1"));
    params.addQueryItem(QStringLiteral("man"), QStringLiteral("yes"));
    params.addQueryItem(QStringLiteral("client"), QStringLiteral("pc"));
    const QString keyword = query.artists.isEmpty()
        ? query.title
        : query.artists.join(QStringLiteral(" / ")) + QStringLiteral(" - ") + query.title;
    params.addQueryItem(QStringLiteral("keyword"), keyword);
    if (query.lengthMs > 0) {
        params.addQueryItem(QStringLiteral("duration"), QString::number(query.lengthMs));
    }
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

void KugouProvider::fetch(const QString &contentId, FetchCallback callback)
{
    const qsizetype sep = contentId.indexOf(QLatin1Char('\x1f'));
    if (sep <= 0 || sep + 1 >= contentId.size()) {
        callback({std::nullopt, QStringLiteral("missing Kugou access key"), false});
        return;
    }
    QUrl url = m_baseUrl.resolved(QUrl(QStringLiteral("/download")));
    QUrlQuery params;
    params.addQueryItem(QStringLiteral("ver"), QStringLiteral("1"));
    params.addQueryItem(QStringLiteral("client"), QStringLiteral("pc"));
    params.addQueryItem(QStringLiteral("id"), contentId.left(sep));
    params.addQueryItem(QStringLiteral("accesskey"), contentId.mid(sep + 1));
    params.addQueryItem(QStringLiteral("fmt"), QStringLiteral("krc"));
    params.addQueryItem(QStringLiteral("charset"), QStringLiteral("utf8"));
    url.setQuery(params);

    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Mozilla/5.0");
    m_http.send(request, {}, [callback = std::move(callback)](HttpResponse response) mutable {
        if (!response.error.isEmpty() || !response.body) {
            callback({std::nullopt, std::move(response.error), response.transportFailed});
            return;
        }
        QString parseError;
        auto document = parseDownloadResponse(*response.body, &parseError);
        callback({std::move(document), std::move(parseError), false});
    });
}

} // namespace PlasmaLyrics
