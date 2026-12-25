#pragma once

#include "daemon/src/mpris/mprispolicy.h"

#include <QSettings>
#include <QString>
#include <QStringList>

namespace PlasmaLyrics {

class Config
{
public:
    Config();

    // One-time, idempotent cleanup of a leftover `@Invalid()` literal (see
    // core/config/stringlistsetting.h): players/blacklist and
    // filter/musicUrlPrefixes go back to "unset", filter/platforms becomes
    // "explicitly empty". DESIGN.md decision 67 has the separate ground
    // for each. Call once at startup, before policy(); a second call
    // changes nothing.
    void migrateLegacySettings();

    // The fallback provider order used when providers/order is absent or
    // empty, and (via enabledProviderOrder()'s own fallback) when
    // providers/enabled selects nothing from it. Exposed so tests assert
    // against this list instead of a literal copy, which silently goes
    // stale when a provider is added.
    static const QStringList &builtInProviderOrder();

    PolicyConfig policy() const;
    QUrl neteaseBaseUrl() const;
    int networkTimeoutMs() const;
    // Search and lyrics live on different QQ hosts, so the two are separate
    // settings rather than one base with two paths.
    QUrl qqSearchBaseUrl() const;
    QUrl qqLyricBaseUrl() const;
    int qqTimeoutMs() const;
    // The persisted priority list is independent from the enabled subset so
    // disabling a provider never erases its position from configuration UI.
    QStringList providerOrder() const;
    QStringList enabledProviderOrder() const;
    QString localLyricsDirectory() const;
    QUrl amllIndexUrl() const;
    QUrl amllContentBaseUrl() const;
    int amllTimeoutMs() const;
    qint64 amllIndexMaxAgeSeconds() const;
    bool fileLoggingEnabled() const;
    QString logFilePath() const;
    bool debugLoggingEnabled() const;
    bool filterCredits() const;
    // "none", "system" or "manual"; an unknown stored value reads back as
    // "none" (a qCWarning is logged when that happens).
    QString proxyMode() const;
    QString proxyUrl() const;

private:
    mutable QSettings m_settings;
};

} // namespace PlasmaLyrics
