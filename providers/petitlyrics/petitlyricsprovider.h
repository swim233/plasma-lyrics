#pragma once

#include "providers/provider.h"
#include "providers/providerhttp.h"

#include <QHash>
#include <QStringList>
#include <QUrl>

namespace PlasmaLyrics {

class PetitLyricsProvider final : public Provider
{
public:
    explicit PetitLyricsProvider(
        QUrl endpointUrl = QUrl(QStringLiteral("https://p1.petitlyrics.com/api/GetPetitLyricsData.php")),
        int timeoutMs = 4000);

    QString id() const override;
    bool isConfigured() const override;
    QString cacheVersion() const override;
    void search(const TrackQuery &query, SearchCallback callback) override;
    void fetch(const QString &trackId, FetchCallback callback) override;

    static QList<Candidate> parseSearchResponse(const QByteArray &payload,
                                                QHash<QString, QByteArray> *inlineLyricsOut = nullptr,
                                                QString *error = nullptr);
    static std::optional<LyricDocument> parseWsyDocument(const QByteArray &xmlBytes);
    static std::optional<LyricDocument> parseFetchResponse(const QByteArray &payload,
                                                           const QString &expectedTrackId,
                                                           QString *error = nullptr);

private:
    QUrl m_endpointUrl;
    ProviderHttp m_http;
    QHash<QString, QByteArray> m_inlineLyrics;
    QStringList m_inlineOrder;
};

} // namespace PlasmaLyrics
