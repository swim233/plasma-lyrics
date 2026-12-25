#pragma once

#include "providers/provider.h"
#include "providers/providerhttp.h"

#include <QJsonObject>
#include <QList>
#include <QUrl>
#include <functional>

namespace PlasmaLyrics {

class DeezerProvider final : public Provider
{
public:
    explicit DeezerProvider(
        QUrl authUrl = QUrl(QStringLiteral("https://auth.deezer.com/login/anonymous?jo=p&rto=c&i=c")),
        QUrl pipeUrl = QUrl(QStringLiteral("https://pipe.deezer.com/api")),
        int timeoutMs = 4000);

    QString id() const override;
    bool isConfigured() const override;
    QString cacheVersion() const override;
    void search(const TrackQuery &query, SearchCallback callback) override;
    void fetch(const QString &trackId, FetchCallback callback) override;

    static QList<Candidate> parseSearchResponse(const QJsonObject &data);
    static std::optional<LyricDocument> parseLyricResponse(const QJsonObject &data);

private:
    using GraphQlCallback = std::function<void(QJsonObject, QString, bool)>;
    void ensureToken(std::function<void(QString, bool)> callback);
    void graphQl(const QString &operation, const QString &query, const QJsonObject &variables,
                 GraphQlCallback callback, bool allowRefresh = true);

    QUrl m_authUrl;
    QUrl m_pipeUrl;
    ProviderHttp m_http;
    QString m_jwt;
    qint64 m_jwtExpiresAt = 0;
    QList<std::function<void(QString, bool)>> m_tokenWaiters;
};

} // namespace PlasmaLyrics
