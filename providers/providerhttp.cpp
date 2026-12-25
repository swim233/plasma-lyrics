#include "providerhttp.h"

#include "core/log/logformat.h"

#include <QElapsedTimer>
#include <QNetworkReply>
#include <QTimer>
#include <memory>
#include <zlib.h>

namespace PlasmaLyrics {
namespace {

constexpr int kMaximumAttempts = 3;

} // namespace

ProviderHttp::ProviderHttp(int timeoutMs, const QLoggingCategory &category)
    : m_timeoutMs(timeoutMs)
    , m_category(category)
{
}

ProviderHttp::~ProviderHttp()
{
    const auto replies = m_replies;
    for (auto *reply : replies) {
        QObject::disconnect(reply, nullptr, nullptr, nullptr);
        reply->abort();
    }
}

int ProviderHttp::timeoutForAttempt(int baseTimeoutMs, int attempt)
{
    if (attempt <= 1) {
        return baseTimeoutMs;
    }
    if (attempt == 2) {
        return baseTimeoutMs * 3 / 2;
    }
    return baseTimeoutMs * 2;
}

void ProviderHttp::send(const QNetworkRequest &request, const QByteArray &body, Callback callback)
{
    sendAttempt(request, body, 1, std::move(callback));
}

void ProviderHttp::sendAttempt(const QNetworkRequest &request, const QByteArray &body,
                               int attempt, Callback callback)
{
    auto *reply = body.isNull() ? m_network.get(request) : m_network.post(request, body);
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
                     [this, request, body, attempt, callback = std::move(callback), reply, timeout,
                      timedOut, timer]() mutable {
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
            ? QStringLiteral("request timed out after %1 ms")
                  .arg(timeoutForAttempt(m_timeoutMs, attempt))
            : reply->errorString();
        const QString method = body.isNull() ? QStringLiteral("GET") : QStringLiteral("POST");
        if (error == QNetworkReply::NoError) {
            qCDebug(m_category).noquote()
                << QStringLiteral("http %1 %2 status=%3 bytes=%4 elapsed=%5ms attempt=%6/%7")
                       .arg(method, request.url().toString(QUrl::EncodeSpaces), statusText)
                       .arg(payload.size()).arg(elapsedMs).arg(attempt).arg(kMaximumAttempts);
        } else {
            qCDebug(m_category).noquote()
                << QStringLiteral("http %1 %2 status=%3 bytes=%4 elapsed=%5ms attempt=%6/%7 error=%8")
                       .arg(method, request.url().toString(QUrl::EncodeSpaces), statusText)
                       .arg(payload.size()).arg(elapsedMs).arg(attempt).arg(kMaximumAttempts)
                       .arg(quoted(errorText));
        }
        m_replies.remove(reply);
        reply->deleteLater();
        if (error == QNetworkReply::NoError) {
            callback({payload, httpStatusCode, {}, false});
            return;
        }
        if (transportFailed && attempt < kMaximumAttempts) {
            qCInfo(m_category).noquote()
                << QStringLiteral("retry %1/%2 status=%3 elapsed=%4ms error=%5")
                       .arg(attempt + 1).arg(kMaximumAttempts).arg(statusText)
                       .arg(elapsedMs).arg(quoted(errorText));
            sendAttempt(request, body, attempt + 1, std::move(callback));
            return;
        }
        callback({payload.isEmpty() ? std::nullopt : std::optional<QByteArray>(payload),
                  httpStatusCode, errorText, transportFailed});
    });
    timeout->start(timeoutForAttempt(m_timeoutMs, attempt));
}

std::optional<QByteArray> inflateZlib(const QByteArray &compressed, qsizetype maxBytes)
{
    if (compressed.isEmpty() || maxBytes <= 0) {
        return std::nullopt;
    }
    z_stream stream{};
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(compressed.constData()));
    stream.avail_in = static_cast<uInt>(compressed.size());
    if (inflateInit(&stream) != Z_OK) {
        return std::nullopt;
    }
    QByteArray output;
    char buffer[16384];
    int status = Z_OK;
    while (status == Z_OK) {
        stream.next_out = reinterpret_cast<Bytef *>(buffer);
        stream.avail_out = sizeof(buffer);
        status = inflate(&stream, Z_NO_FLUSH);
        if (status != Z_OK && status != Z_STREAM_END) {
            inflateEnd(&stream);
            return std::nullopt;
        }
        const qsizetype produced = static_cast<qsizetype>(sizeof(buffer) - stream.avail_out);
        if (output.size() + produced > maxBytes) {
            inflateEnd(&stream);
            return std::nullopt;
        }
        output.append(buffer, produced);
    }
    inflateEnd(&stream);
    if (status != Z_STREAM_END) {
        return std::nullopt;
    }
    return output;
}

} // namespace PlasmaLyrics
