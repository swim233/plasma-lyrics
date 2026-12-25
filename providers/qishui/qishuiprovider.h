#pragma once

#include "providers/provider.h"
#include "providers/providerhttp.h"

#include <QUrl>

namespace PlasmaLyrics {

class QishuiProvider final : public Provider
{
public:
    explicit QishuiProvider(
        QUrl searchBaseUrl = QUrl(QStringLiteral("https://api-vehicle.volcengine.com")),
        QUrl lyricBaseUrl = QUrl(QStringLiteral("https://beta-luna.douyin.com")),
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
