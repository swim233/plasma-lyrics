#include "config.h"
#include "logging.h"

#include "core/config/stringlistsetting.h"

#include <QStandardPaths>
#include <QDebug>
#include <QUrl>

namespace PlasmaLyrics {

const QStringList &Config::builtInProviderOrder()
{
    // qq goes last: it is a full source, but the existing three keep their
    // established precedence unless the user reorders them.
    static const QStringList order{QStringLiteral("local"), QStringLiteral("netease"),
                                   QStringLiteral("amll"), QStringLiteral("qq")};
    return order;
}

namespace {

// DESIGN.md decision 67. See core/config/stringlistsetting.h for why
// "explicitly empty" needs a companion key rather than the primary key's
// value.
const StringListSetting &blacklistSetting()
{
    static const StringListSetting setting{.key = QStringLiteral("players/blacklist"),
                                           .explicitEmptyKey = QStringLiteral("players/blacklistEmpty")};
    return setting;
}

const StringListSetting &musicUrlPrefixesSetting()
{
    static const StringListSetting setting{.key = QStringLiteral("filter/musicUrlPrefixes"),
                                           .explicitEmptyKey = QStringLiteral("filter/musicUrlPrefixesEmpty")};
    return setting;
}

// Unchecking both platform checkboxes saves an empty list, so this key
// needs the same companion marker. Its migration target differs from
// the two keys above; see migrateLegacySettings().
const StringListSetting &platformsSetting()
{
    static const StringListSetting setting{.key = QStringLiteral("filter/platforms"),
                                           .explicitEmptyKey = QStringLiteral("filter/platformsEmpty")};
    return setting;
}

} // namespace

Config::Config()
    : m_settings(QSettings::IniFormat, QSettings::UserScope,
                 QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"))
{
}

void Config::migrateLegacySettings()
{
    // Each key's target has its own ground (DESIGN.md decision 67). Not a
    // comparison of how severe a wrong target would be, because that ranks
    // filter/platforms the wrong way round.
    //
    // players/blacklist goes back to "unset", restoring the built-in
    // default: there is direct evidence, for this key only, that the
    // corruption was unintended.
    migrateLegacyInvalidEntry(m_settings, blacklistSetting().key);
    // filter/musicUrlPrefixes also goes back to "unset", but the choice is
    // unobservable: the built-in default equals platformRules()'s netease
    // urlPrefixes (mprispolicy.cpp), and MprisPolicy::musicRejectReason()
    // decides through platformFor() before it reaches the musicUrlPrefixes
    // loop.
    migrateLegacyInvalidEntry(m_settings, musicUrlPrefixesSetting().key);
    // filter/platforms becomes "explicitly empty" because of its origin:
    // `@Invalid()` here can only be produced by a user unchecking both
    // platform checkboxes, so it is real user state, not a defect
    // artifact. platformRules() notes what would make that stop holding.
    migrateLegacyInvalidEntryToExplicitEmpty(m_settings, platformsSetting());
    m_settings.sync();
}

PolicyConfig Config::policy() const
{
    PolicyConfig config;
    config.serviceBlacklist = readStringListOrEmpty(
        m_settings, blacklistSetting(),
        QStringList{QStringLiteral("org.mpris.MediaPlayer2.kdeconnect.*")});
    config.musicUrlPrefixes = readStringListOrEmpty(
        m_settings, musicUrlPrefixesSetting(),
        QStringList{QStringLiteral("https://music.163.com/"), QStringLiteral("http://music.163.com/")});
    config.useMetadataHeuristic = m_settings.value(QStringLiteral("filter/metadataHeuristic"), true).toBool();
    config.enabledPlatforms = readStringListOrEmpty(
        m_settings, platformsSetting(),
        QStringList{QStringLiteral("netease"), QStringLiteral("apple")});
    return config;
}

QUrl Config::neteaseBaseUrl() const
{
    return QUrl(m_settings.value(QStringLiteral("providers/netease/baseUrl"),
                                 QStringLiteral("https://music.163.com")).toString());
}

int Config::networkTimeoutMs() const
{
    return m_settings.value(QStringLiteral("providers/netease/timeoutMs"), 4000).toInt();
}

QUrl Config::qqSearchBaseUrl() const
{
    return QUrl(m_settings.value(QStringLiteral("providers/qq/searchBaseUrl"),
                                 QStringLiteral("https://u.y.qq.com")).toString());
}

QUrl Config::qqLyricBaseUrl() const
{
    return QUrl(m_settings.value(QStringLiteral("providers/qq/lyricBaseUrl"),
                                 QStringLiteral("https://c.y.qq.com")).toString());
}

// Its own key rather than borrowing providers/netease/timeoutMs: sharing
// one would mean tuning one source silently retuned another.
int Config::qqTimeoutMs() const
{
    return m_settings.value(QStringLiteral("providers/qq/timeoutMs"), 4000).toInt();
}

QStringList Config::providerOrder() const
{
    QStringList result;
    auto configured = m_settings.value(QStringLiteral("providers/order"),
                                       builtInProviderOrder()).toStringList();
    if (configured.isEmpty()) {
        qCWarning(lcDaemon) << "providers/order is empty; using the built-in provider order";
        configured = builtInProviderOrder();
    }
    // Existing configurations predate the local provider. Put the new,
    // failure-free source first once; the settings UI will persist the full
    // four-source order on its next save.
    bool hasLocal = false;
    for (const auto &provider : configured) {
        hasLocal |= provider.trimmed().compare(QStringLiteral("local"), Qt::CaseInsensitive) == 0;
    }
    if (!hasLocal) configured.prepend(QStringLiteral("local"));
    for (const auto &provider : configured) {
        const QString id = provider.trimmed().toCaseFolded();
        if (!id.isEmpty() && !result.contains(id)) {
            result.append(id);
        }
    }
    return result;
}

QStringList Config::enabledProviderOrder() const
{
    const QStringList order = providerOrder();
    QStringList enabled;
    if (m_settings.contains(QStringLiteral("providers/enabled"))) {
        for (const auto &provider : m_settings.value(QStringLiteral("providers/enabled")).toStringList()) {
            const QString id = provider.trimmed().toCaseFolded();
            if (!id.isEmpty() && !enabled.contains(id)) enabled.append(id);
        }
    } else {
        enabled = order;
    }
    QStringList active;
    for (const auto &provider : order) {
        if (enabled.contains(provider)) active.append(provider);
    }
    if (active.isEmpty()) {
        qCWarning(lcDaemon) << "providers/enabled selects no ordered provider; using built-in defaults";
        return builtInProviderOrder();
    }
    return active;
}

QString Config::localLyricsDirectory() const
{
    return m_settings.value(
        QStringLiteral("providers/local/directory"),
        QString(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + QStringLiteral("/plasma-lyrics/lyrics"))).toString();
}

QUrl Config::amllIndexUrl() const
{
    return QUrl(m_settings.value(
        QStringLiteral("providers/amll/indexUrl"),
        QStringLiteral("https://raw.githubusercontent.com/amll-dev/amll-ttml-db/main/metadata/raw-lyrics-index.jsonl")).toString());
}

QUrl Config::amllContentBaseUrl() const
{
    return QUrl(m_settings.value(
        QStringLiteral("providers/amll/contentBaseUrl"),
        QStringLiteral("https://raw.githubusercontent.com/amll-dev/amll-ttml-db/main/")).toString());
}

int Config::amllTimeoutMs() const
{
    return m_settings.value(QStringLiteral("providers/amll/timeoutMs"), 8000).toInt();
}

qint64 Config::amllIndexMaxAgeSeconds() const
{
    return static_cast<qint64>(m_settings.value(
        QStringLiteral("providers/amll/indexRefreshHours"), 24).toInt()) * 60 * 60;
}

bool Config::fileLoggingEnabled() const
{
    return m_settings.value(QStringLiteral("logging/fileEnabled"), false).toBool();
}

QString Config::logFilePath() const
{
    return m_settings.value(
        QStringLiteral("logging/filePath"),
        QString(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
            + QStringLiteral("/plasma-lyrics/plasma-lyricsd.log"))).toString();
}

bool Config::debugLoggingEnabled() const
{
    return m_settings.value(QStringLiteral("logging/debug"), false).toBool();
}

bool Config::filterCredits() const
{
    return m_settings.value(QStringLiteral("lyrics/filterLeadingCredits"), true).toBool();
}

QString Config::proxyMode() const
{
    const QString mode = m_settings.value(QStringLiteral("network/proxyMode"),
                                          QStringLiteral("none")).toString();
    if (mode == QStringLiteral("none") || mode == QStringLiteral("system")
        || mode == QStringLiteral("manual")) {
        return mode;
    }
    qCWarning(lcDaemon) << "network/proxyMode has an unknown value; treating it as none:" << mode;
    return QStringLiteral("none");
}

QString Config::proxyUrl() const
{
    return m_settings.value(QStringLiteral("network/proxyUrl"), QString()).toString();
}

} // namespace PlasmaLyrics
