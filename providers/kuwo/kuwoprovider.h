#pragma once

#include "providers/provider.h"
#include "providers/providerhttp.h"

#include <QUrl>

namespace PlasmaLyrics {

class KuwoProvider final : public Provider
{
public:
    explicit KuwoProvider(QUrl searchBaseUrl = QUrl(QStringLiteral("https://search.kuwo.cn")),
                          QUrl lyricBaseUrl = QUrl(QStringLiteral("https://mlyric.kuwo.cn")),
                          int timeoutMs = 4000);

    QString id() const override;
    bool isConfigured() const override;
    QString cacheVersion() const override;
    void search(const TrackQuery &query, SearchCallback callback) override;
    void fetch(const QString &trackId, FetchCallback callback) override;

    static QList<Candidate> parseSearchResponse(const QByteArray &payload, QString *error = nullptr);
    static std::optional<LyricDocument> parseLyricResponse(const QByteArray &payload,
                                                           QString *error = nullptr);

private:
    QUrl m_searchBaseUrl;
    QUrl m_lyricBaseUrl;
    ProviderHttp m_http;
};

} // namespace PlasmaLyrics
