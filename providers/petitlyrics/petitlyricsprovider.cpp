#include "petitlyricsprovider.h"

#include "core/lyric/timeline.h"
#include "providers/logging.h"

#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrlQuery>
#include <QXmlStreamReader>
#include <algorithm>

namespace PlasmaLyrics {
namespace {

constexpr qsizetype kMaxInlineCache = 32;

struct XmlNode {
    QString name;
    QString text;
    QList<XmlNode> children;
};

XmlNode parseXmlTree(const QByteArray &raw, bool *okOut)
{
    QXmlStreamReader xml(raw);
    QList<XmlNode> stack;
    XmlNode root;
    while (!xml.atEnd()) {
        const auto token = xml.readNext();
        if (token == QXmlStreamReader::DTD || token == QXmlStreamReader::EntityReference) {
            xml.raiseError(QStringLiteral("Unsupported XML entity"));
            break;
        }
        if (token == QXmlStreamReader::StartElement) {
            stack.append(XmlNode{.name = xml.name().toString(), .text = {}, .children = {}});
        } else if (token == QXmlStreamReader::Characters && !stack.isEmpty()) {
            stack.last().text += xml.text().toString();
        } else if (token == QXmlStreamReader::EndElement && !stack.isEmpty()) {
            XmlNode finished = std::move(stack.last());
            stack.removeLast();
            if (stack.isEmpty()) {
                root = std::move(finished);
            } else {
                stack.last().children.append(std::move(finished));
            }
        }
    }
    if (okOut) {
        *okOut = !xml.hasError();
    }
    return xml.hasError() ? XmlNode{} : root;
}

QString childText(const XmlNode &node, QStringView name)
{
    for (const auto &child : node.children) {
        if (child.name == name) {
            return child.text;
        }
    }
    return {};
}

} // namespace

PetitLyricsProvider::PetitLyricsProvider(QUrl endpointUrl, int timeoutMs)
    : m_endpointUrl(std::move(endpointUrl))
    , m_http(timeoutMs, lcPetitLyrics())
{
}

QString PetitLyricsProvider::id() const
{
    return QStringLiteral("petitlyrics");
}

bool PetitLyricsProvider::isConfigured() const
{
    return m_endpointUrl.isValid() && !m_endpointUrl.isEmpty();
}

QString PetitLyricsProvider::cacheVersion() const
{
    return id() + QLatin1Char(':') + m_endpointUrl.toString(QUrl::FullyEncoded);
}

QList<Candidate> PetitLyricsProvider::parseSearchResponse(
    const QByteArray &payload, QHash<QString, QByteArray> *inlineLyricsOut, QString *error)
{
    QXmlStreamReader xml(payload);
    QString status;
    struct ParsedSong {
        Candidate candidate;
        QString official;
        QByteArray inlineData;
    };
    QList<ParsedSong> songs;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isDTD() || xml.isEntityReference()) {
            xml.raiseError(QStringLiteral("Unsupported entity"));
            break;
        }
        if (!xml.isStartElement()) {
            continue;
        }
        if (xml.name() == QStringLiteral("status")) {
            status = xml.readElementText();
        } else if (xml.name() == QStringLiteral("song")) {
            QHash<QString, QString> fields;
            while (xml.readNextStartElement()) {
                const QString key = xml.name().toString();
                fields.insert(key, xml.readElementText());
            }
            const QString id = fields.value(QStringLiteral("lyricsId"));
            if (id.isEmpty() || fields.value(QStringLiteral("lyricsType")) != QStringLiteral("3")) {
                continue;
            }
            Candidate candidate;
            candidate.trackId = id;
            candidate.title = fields.value(QStringLiteral("title"));
            const QString artist = fields.value(QStringLiteral("artist"));
            if (!artist.isEmpty()) {
                candidate.artists = {artist};
            }
            candidate.album = fields.value(QStringLiteral("album"));
            candidate.lengthMs = fields.value(QStringLiteral("duration")).toLongLong();
            songs.append({std::move(candidate),
                          fields.value(QStringLiteral("isOfficial")),
                          fields.value(QStringLiteral("lyricsData")).toLatin1()});
        }
    }
    if (xml.hasError() || status != QStringLiteral("00000000")) {
        if (error) {
            *error = xml.hasError() ? xml.errorString()
                                    : QStringLiteral("petitlyrics search failed (status=%1)").arg(status);
        }
        return {};
    }
    std::stable_sort(songs.begin(), songs.end(), [](const ParsedSong &a, const ParsedSong &b) {
        return a.official > b.official;
    });
    QList<Candidate> result;
    result.reserve(songs.size());
    for (auto &song : songs) {
        if (inlineLyricsOut && !song.inlineData.isEmpty()) {
            inlineLyricsOut->insert(song.candidate.trackId, song.inlineData);
        }
        result.append(std::move(song.candidate));
    }
    return result;
}

std::optional<LyricDocument> PetitLyricsProvider::parseWsyDocument(const QByteArray &xmlBytes)
{
    bool xmlOk = false;
    const XmlNode root = parseXmlTree(xmlBytes, &xmlOk);
    if (!xmlOk || root.name != QStringLiteral("wsy")) {
        return std::nullopt;
    }
    static const QRegularExpression latinRe(QStringLiteral(R"(^[A-Za-z0-9'’]+$)"));
    LyricLines lines;
    bool hasWords = false;

    for (const auto &lineNode : root.children) {
        if (lineNode.name != QStringLiteral("line")) {
            continue;
        }
        QList<LyricWord> words;
        bool validWords = true;
        bool lineHasDuration = false;
        for (const auto &wordNode : lineNode.children) {
            if (wordNode.name != QStringLiteral("word")) {
                continue;
            }
            bool startOk = false;
            bool endOk = false;
            const qint64 startMs = childText(wordNode, QStringLiteral("starttime")).toLongLong(&startOk);
            const qint64 endMs = childText(wordNode, QStringLiteral("endtime")).toLongLong(&endOk);
            const QString body = childText(wordNode, QStringLiteral("wordstring"));
            if (body.isEmpty()) {
                continue;
            }
            if (!startOk || !endOk || startMs < 0 || endMs < startMs) {
                validWords = false;
                break;
            }
            if (!words.isEmpty()) {
                if (startMs < words.last().startMs) {
                    validWords = false;
                    break;
                }
                words.last().endMs = std::min(words.last().endMs, startMs);
                if (latinRe.match(words.last().text).hasMatch() && latinRe.match(body).hasMatch()) {
                    words.last().text += body;
                    words.last().endMs = std::max(words.last().startMs, endMs);
                    if (words.last().endMs > words.last().startMs) {
                        lineHasDuration = true;
                    }
                    continue;
                }
            }
            if (endMs > startMs) {
                lineHasDuration = true;
            }
            words.append(LyricWord{.startMs = startMs,
                                   .endMs = endMs,
                                   .text = body,
                                   .romanization = std::nullopt});
        }
        if (validWords && lineHasDuration && !words.isEmpty()) {
            QString text;
            for (const auto &w : words) {
                text += w.text;
            }
            if (!text.trimmed().isEmpty()) {
                hasWords = true;
                lines.append(LyricLine{.startMs = words.first().startMs,
                                       .endMs = words.last().endMs,
                                       .text = text.trimmed(),
                                       .translation = std::nullopt,
                                       .romanization = std::nullopt,
                                       .words = std::move(words),
                                       .credit = false});
                continue;
            }
        }
        const QString lineString = childText(lineNode, QStringLiteral("linestring")).trimmed();
        bool startOk = false;
        const qint64 startMs = childText(lineNode, QStringLiteral("starttime")).toLongLong(&startOk);
        if (!lineString.isEmpty() && startOk && startMs >= 0) {
            lines.append(LyricLine{.startMs = startMs,
                                   .endMs = 0,
                                   .text = lineString,
                                   .translation = std::nullopt,
                                   .romanization = std::nullopt,
                                   .words = std::nullopt,
                                   .credit = false});
        }
    }
    if (lines.isEmpty()) {
        return LyricDocument{};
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

std::optional<LyricDocument> PetitLyricsProvider::parseFetchResponse(
    const QByteArray &payload, const QString &expectedTrackId, QString *error)
{
    QXmlStreamReader xml(payload);
    QString status;
    QString lyricsData;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isDTD() || xml.isEntityReference()) {
            xml.raiseError(QStringLiteral("Unsupported entity"));
            break;
        }
        if (!xml.isStartElement()) {
            continue;
        }
        if (xml.name() == QStringLiteral("status")) {
            status = xml.readElementText();
        } else if (xml.name() == QStringLiteral("song")) {
            QString id;
            QString data;
            QString type;
            while (xml.readNextStartElement()) {
                const QString key = xml.name().toString();
                const QString val = xml.readElementText();
                if (key == QStringLiteral("lyricsId")) id = val;
                else if (key == QStringLiteral("lyricsData")) data = val;
                else if (key == QStringLiteral("lyricsType")) type = val;
            }
            if ((expectedTrackId.isEmpty() || id == expectedTrackId)
                && type == QStringLiteral("3") && !data.isEmpty()) {
                lyricsData = data;
                break;
            }
        }
    }
    if (xml.hasError() || status != QStringLiteral("00000000")) {
        if (error) {
            *error = xml.hasError() ? xml.errorString()
                                    : QStringLiteral("petitlyrics fetch failed (status=%1)").arg(status);
        }
        return std::nullopt;
    }
    if (lyricsData.isEmpty()) {
        return LyricDocument{};
    }
    auto parsed = parseWsyDocument(QByteArray::fromBase64(lyricsData.toLatin1()));
    if (!parsed) {
        if (error) {
            *error = QStringLiteral("failed to parse PetitLyrics WSY payload");
        }
        return std::nullopt;
    }
    return parsed;
}

void PetitLyricsProvider::search(const TrackQuery &query, SearchCallback callback)
{
    if (query.title.trimmed().isEmpty() || query.artists.isEmpty()) {
        callback({{}, {}, false, QString()});
        return;
    }
    QUrlQuery form;
    form.addQueryItem(QStringLiteral("key_title"), query.title);
    form.addQueryItem(QStringLiteral("key_artist"), query.artists.join(QStringLiteral(" / ")));
    if (query.lengthMs > 0) {
        form.addQueryItem(QStringLiteral("key_duration"), QString::number(query.lengthMs));
    }
    form.addQueryItem(QStringLiteral("lyricsType"), QStringLiteral("3"));
    form.addQueryItem(QStringLiteral("maxCount"), QStringLiteral("20"));
    form.addQueryItem(QStringLiteral("clientAppId"), QStringLiteral("p1110417"));
    form.addQueryItem(QStringLiteral("terminalType"), QStringLiteral("10"));

    QNetworkRequest request(m_endpointUrl);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded"));
    request.setRawHeader("User-Agent", "Mozilla/5.0");
    m_http.send(request, form.toString(QUrl::FullyEncoded).toUtf8(),
                [this, callback = std::move(callback)](HttpResponse response) mutable {
        if (!response.error.isEmpty() || !response.body) {
            callback({{}, std::move(response.error), response.transportFailed, QString()});
            return;
        }
        QHash<QString, QByteArray> inlineData;
        QString parseError;
        auto candidates = parseSearchResponse(*response.body, &inlineData, &parseError);
        for (auto it = inlineData.cbegin(); it != inlineData.cend(); ++it) {
            m_inlineLyrics.insert(it.key(), it.value());
            m_inlineOrder.removeAll(it.key());
            m_inlineOrder.append(it.key());
        }
        while (m_inlineOrder.size() > kMaxInlineCache) {
            m_inlineLyrics.remove(m_inlineOrder.takeFirst());
        }
        callback({std::move(candidates), std::move(parseError), false, QString()});
    });
}

void PetitLyricsProvider::fetch(const QString &trackId, FetchCallback callback)
{
    if (const auto it = m_inlineLyrics.find(trackId); it != m_inlineLyrics.end()) {
        const QByteArray raw = QByteArray::fromBase64(it.value());
        if (auto parsed = parseWsyDocument(raw)) {
            callback({std::move(*parsed), {}, false});
            return;
        }
    }
    QUrlQuery form;
    form.addQueryItem(QStringLiteral("key_lyricsId"), trackId);
    form.addQueryItem(QStringLiteral("lyricsType"), QStringLiteral("3"));
    form.addQueryItem(QStringLiteral("clientAppId"), QStringLiteral("p1110417"));
    form.addQueryItem(QStringLiteral("terminalType"), QStringLiteral("10"));

    QNetworkRequest request(m_endpointUrl);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      QStringLiteral("application/x-www-form-urlencoded"));
    request.setRawHeader("User-Agent", "Mozilla/5.0");
    m_http.send(request, form.toString(QUrl::FullyEncoded).toUtf8(),
                [trackId, callback = std::move(callback)](HttpResponse response) mutable {
        if (!response.error.isEmpty() || !response.body) {
            callback({std::nullopt, std::move(response.error), response.transportFailed});
            return;
        }
        QString parseError;
        auto document = parseFetchResponse(*response.body, trackId, &parseError);
        callback({std::move(document), std::move(parseError), false});
    });
}

} // namespace PlasmaLyrics
