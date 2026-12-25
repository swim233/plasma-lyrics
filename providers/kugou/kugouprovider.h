#pragma once

#include "providers/provider.h"
#include "providers/providerhttp.h"

#include <QByteArray>
#include <QUrl>

namespace PlasmaLyrics {

class KugouProvider final : public Provider
{
public:
    explicit KugouProvider(QUrl baseUrl = QUrl(QStringLiteral("https://lyrics.kugou.com")),
                           int timeoutMs = 4000);

    QString id() const override;
    bool isConfigured() const override;
    QString cacheVersion() const override;
    void search(const TrackQuery &query, SearchCallback callback) override;
    void fetch(const QString &contentId, FetchCallback callback) override;

    static QByteArray decodeKrc(const QByteArray &encoded);
    static QList<Candidate> parseSearchResponse(const QByteArray &payload, QString *error = nullptr);
    static std::optional<LyricDocument> parseDownloadResponse(const QByteArray &payload,
                                                              QString *error = nullptr);

private:
    QUrl m_baseUrl;
    ProviderHttp m_http;
};

} // namespace PlasmaLyrics
