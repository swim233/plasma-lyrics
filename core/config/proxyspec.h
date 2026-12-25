#pragma once

#include <QString>
#include <optional>

namespace PlasmaLyrics {

// Parses the `network/proxyUrl` ini value into a proxy the daemon can apply
// and the config UI can validate, without either side depending on
// QtNetwork. See DESIGN.md decision 63.
class ProxySpec
{
public:
    enum class Type { Socks5, Http };
    enum class Error {
        None,
        InvalidUrl,
        UnsupportedScheme,
        MissingHost,
        MissingPort,
        UnexpectedPath,
    };

    // Accepts only socks5:// and http://, with a host and an explicit port.
    static std::optional<ProxySpec> parse(const QString &url, Error *error = nullptr);

    // Best-effort, credential-free summary of an arbitrary manual proxy address
    // string, for logging once parse() has already rejected it. It never copies
    // the input's path, query, fragment or userinfo into the result. Returns an
    // empty string when nothing can be shown safely; the caller should fall
    // back to logging only raw.length() in that case.
    static QString redactedForLog(const QString &raw);

    Type type() const { return m_type; }
    QString host() const { return m_host; }
    quint16 port() const { return m_port; }
    QString user() const { return m_user; }
    QString password() const { return m_password; }

    // "scheme://host:port" -- never includes user() or password(), so it is
    // always safe to log or display.
    QString display() const;

private:
    Type m_type = Type::Socks5;
    QString m_host;
    quint16 m_port = 0;
    QString m_user;
    QString m_password;
};

} // namespace PlasmaLyrics
