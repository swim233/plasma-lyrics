#pragma once

#include <QByteArray>
#include <QLoggingCategory>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QSet>
#include <QString>
#include <functional>
#include <optional>

class QNetworkReply;

namespace PlasmaLyrics {

struct HttpResponse {
    std::optional<QByteArray> body;
    int httpStatus = 0;
    QString error;
    bool transportFailed = false;
};

class ProviderHttp
{
public:
    using Callback = std::function<void(HttpResponse)>;

    explicit ProviderHttp(int timeoutMs, const QLoggingCategory &category);
    ~ProviderHttp();

    ProviderHttp(const ProviderHttp &) = delete;
    ProviderHttp &operator=(const ProviderHttp &) = delete;

    void send(const QNetworkRequest &request, const QByteArray &body, Callback callback);
    static int timeoutForAttempt(int baseTimeoutMs, int attempt);

private:
    void sendAttempt(const QNetworkRequest &request, const QByteArray &body, int attempt,
                     Callback callback);

    int m_timeoutMs;
    const QLoggingCategory &m_category;
    QNetworkAccessManager m_network;
    QSet<QNetworkReply *> m_replies;
};

/// Inflates a zlib-compressed byte buffer with a strict output cap.
std::optional<QByteArray> inflateZlib(const QByteArray &compressed, qsizetype maxBytes = 4 * 1024 * 1024);

} // namespace PlasmaLyrics
