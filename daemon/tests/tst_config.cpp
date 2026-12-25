#include "daemon/src/config.h"

#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTest>

using namespace PlasmaLyrics;

namespace {

QString settingsFilePath()
{
    const QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                             QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
    return settings.fileName();
}

QString rawSettingsFileContents()
{
    QFile file(settingsFilePath());
    const bool opened = file.open(QIODevice::ReadOnly | QIODevice::Text);
    Q_ASSERT(opened);
    return QString::fromUtf8(file.readAll());
}

// Writes the literal ini text directly, bypassing QSettings entirely, to
// reproduce a leaked `@Invalid()` literal faithfully. Not
// QSettings::setValue(key, QStringList{}), because Qt's in-process
// QConfFile cache hands a later QSettings instance in this same process
// the valid, empty variant instead of reparsing the on-disk text.
void writeRawSettingsFileContents(const QByteArray &content)
{
    QFile file(settingsFilePath());
    const bool opened = file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate);
    Q_ASSERT(opened);
    file.write(content);
}

} // namespace

class ConfigTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void init()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.clear();
        settings.sync();
    }

    void emptyOrderFallsBackToBuiltInOrder()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("providers/order"), QStringList{});
        settings.sync();
        QCOMPARE(Config().providerOrder(),
                 QStringList({QStringLiteral("local"), QStringLiteral("netease"),
                              QStringLiteral("amll"), QStringLiteral("qq")}));
    }

    void oldOrderIsUpgradedWithLocalFirst()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("providers/order"),
                          QStringList({QStringLiteral("netease"), QStringLiteral("amll")}));
        settings.sync();
        QCOMPARE(Config().providerOrder(),
                 QStringList({QStringLiteral("local"), QStringLiteral("netease"),
                              QStringLiteral("amll")}));
    }

    void enabledSetFiltersOnlyTheActiveChainWithoutChangingOrder()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("providers/order"),
                          QStringList({QStringLiteral("netease"), QStringLiteral("amll")}));
        settings.setValue(QStringLiteral("providers/enabled"),
                          QStringList({QStringLiteral("amll")}));
        settings.sync();
        const Config config;
        QCOMPARE(config.providerOrder(),
                 QStringList({QStringLiteral("local"), QStringLiteral("netease"),
                              QStringLiteral("amll")}));
        QCOMPARE(config.enabledProviderOrder(), QStringList({QStringLiteral("amll")}));
    }

    void emptyEnabledSetFallsBackToBuiltInOrder()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("providers/order"),
                          QStringList({QStringLiteral("local"), QStringLiteral("netease"),
                                       QStringLiteral("amll")}));
        settings.setValue(QStringLiteral("providers/enabled"), QStringList{});
        settings.sync();
        const Config config;
        QCOMPARE(config.providerOrder(),
                 QStringList({QStringLiteral("local"), QStringLiteral("netease"),
                              QStringLiteral("amll")}));
        QCOMPARE(config.enabledProviderOrder(),
                 QStringList({QStringLiteral("local"), QStringLiteral("netease"),
                              QStringLiteral("amll"), QStringLiteral("qq")}));
    }

    // A bare `enabled=` is what EmptyStringListPolicy::KeepPresentAsBlank leaves
    // on disk. Written to the file directly, because the test above goes through
    // QSettings in this same process and so does not prove what a fresh reader of
    // the *file* sees.
    void bareEnabledKeyFallsBackToBuiltInOrder()
    {
        // The seeded custom order must differ from
        // Config::builtInProviderOrder(): otherwise "present but drained
        // -> built-in default" (the branch under test) and "present but
        // blank treated as absent -> enabled = order" (what
        // KeepPresentAsBlank exists to avoid) would return the same list.
        // Compared against the accessor, not a literal, which goes stale
        // when a provider is added.
        const QStringList customOrder{QStringLiteral("amll"), QStringLiteral("local"),
                                      QStringLiteral("netease")};
        writeRawSettingsFileContents(
            QByteArrayLiteral("[providers]\norder=amll, local, netease\nenabled=\n"));
        const Config config;
        QCOMPARE(config.providerOrder(), customOrder);
        const QStringList enabled = config.enabledProviderOrder();
        QCOMPARE(enabled, Config::builtInProviderOrder());
        // Not redundant with the QCOMPARE above: it fails if a later
        // reseed makes the custom order equal the built-in one, which
        // would blind this test.
        QVERIFY(enabled != customOrder);
    }

    void disabledProviderKeepsItsConfiguredPosition()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("providers/order"),
                          QStringList({QStringLiteral("amll"), QStringLiteral("local"),
                                       QStringLiteral("netease")}));
        settings.setValue(QStringLiteral("providers/enabled"),
                          QStringList({QStringLiteral("local"), QStringLiteral("netease")}));
        settings.sync();

        const Config config;
        QCOMPARE(config.providerOrder(),
                 QStringList({QStringLiteral("amll"), QStringLiteral("local"),
                              QStringLiteral("netease")}));
        QCOMPARE(config.enabledProviderOrder(),
                 QStringList({QStringLiteral("local"), QStringLiteral("netease")}));
    }

    // DESIGN.md decision 67: players/blacklist and
    // filter/musicUrlPrefixes must distinguish "unset" (-> built-in
    // default), "explicitly emptied" (-> empty, not the default) and
    // "populated" (-> the stored value).

    void blacklistUnsetUsesBuiltInDefault()
    {
        QCOMPARE(Config().policy().serviceBlacklist,
                 QStringList{QStringLiteral("org.mpris.MediaPlayer2.kdeconnect.*")});
    }

    void blacklistExplicitlyEmptyStaysEmptyAcrossRestart()
    {
        {
            QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                               QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
            settings.setValue(QStringLiteral("players/blacklistEmpty"), true);
            settings.sync();
        }
        QVERIFY(Config().policy().serviceBlacklist.isEmpty());
        // A second, independent Config -- simulating a daemon restart --
        // must see the same explicitly-empty state, not fall back to the
        // built-in default.
        QVERIFY(Config().policy().serviceBlacklist.isEmpty());
    }

    void blacklistPopulatedValueIsUsedAsIs()
    {
        {
            QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                               QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
            settings.setValue(QStringLiteral("players/blacklist"),
                              QStringList{QStringLiteral("org.mpris.MediaPlayer2.custom.*")});
            settings.sync();
        }
        QCOMPARE(Config().policy().serviceBlacklist,
                 QStringList{QStringLiteral("org.mpris.MediaPlayer2.custom.*")});
    }

    void migrationRestoresBuiltInBlacklistDefaultAfterLeakedInvalidLiteral()
    {
        // An empty QStringList written through QSettings serializes to the
        // literal `@Invalid()`.
        writeRawSettingsFileContents(QByteArrayLiteral("[players]\nblacklist=@Invalid()\n"));
        Config config;
        config.migrateLegacySettings();
        QCOMPARE(config.policy().serviceBlacklist,
                 QStringList{QStringLiteral("org.mpris.MediaPlayer2.kdeconnect.*")});
        const QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                                 QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        QVERIFY(!settings.contains(QStringLiteral("players/blacklist")));
    }

    void migrationOfAllThreeKeysIsIdempotent()
    {
        writeRawSettingsFileContents(
            QByteArrayLiteral("[players]\nblacklist=@Invalid()\n\n"
                              "[filter]\nmusicUrlPrefixes=@Invalid()\nplatforms=@Invalid()\n"));
        {
            Config config;
            config.migrateLegacySettings();
        }
        const QString afterFirstRun = rawSettingsFileContents();
        {
            Config config;
            config.migrateLegacySettings();
        }
        QCOMPARE(rawSettingsFileContents(), afterFirstRun);
    }

    void musicUrlPrefixesUnsetUsesBuiltInDefault()
    {
        QCOMPARE(Config().policy().musicUrlPrefixes,
                 QStringList({QStringLiteral("https://music.163.com/"),
                              QStringLiteral("http://music.163.com/")}));
    }

    void musicUrlPrefixesExplicitlyEmptyStaysEmptyAcrossRestart()
    {
        {
            QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                               QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
            settings.setValue(QStringLiteral("filter/musicUrlPrefixesEmpty"), true);
            settings.sync();
        }
        QVERIFY(Config().policy().musicUrlPrefixes.isEmpty());
        QVERIFY(Config().policy().musicUrlPrefixes.isEmpty());
    }

    void musicUrlPrefixesPopulatedValueIsUsedAsIs()
    {
        {
            QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                               QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
            settings.setValue(QStringLiteral("filter/musicUrlPrefixes"),
                              QStringList{QStringLiteral("https://example.invalid/")});
            settings.sync();
        }
        QCOMPARE(Config().policy().musicUrlPrefixes,
                 QStringList{QStringLiteral("https://example.invalid/")});
    }

    void migrationRestoresBuiltInMusicUrlPrefixesDefaultAfterLeakedInvalidLiteral()
    {
        writeRawSettingsFileContents(QByteArrayLiteral("[filter]\nmusicUrlPrefixes=@Invalid()\n"));
        Config config;
        config.migrateLegacySettings();
        QCOMPARE(config.policy().musicUrlPrefixes,
                 QStringList({QStringLiteral("https://music.163.com/"),
                              QStringLiteral("http://music.163.com/")}));
        const QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                                 QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        QVERIFY(!settings.contains(QStringLiteral("filter/musicUrlPrefixes")));
    }

    // filter/platforms uses the same three-state marker machinery as the
    // two keys above (DESIGN.md decision 67); its migration target
    // differs, covered separately below.

    void platformsUnsetUsesBuiltInDefault()
    {
        QCOMPARE(Config().policy().enabledPlatforms,
                 QStringList({QStringLiteral("netease"), QStringLiteral("apple")}));
    }

    void platformsExplicitlyEmptyStaysEmptyAcrossRestart()
    {
        {
            QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                               QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
            settings.setValue(QStringLiteral("filter/platformsEmpty"), true);
            settings.sync();
        }
        QVERIFY(Config().policy().enabledPlatforms.isEmpty());
        QVERIFY(Config().policy().enabledPlatforms.isEmpty());
    }

    void platformsPopulatedValueIsUsedAsIs()
    {
        {
            QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                               QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
            settings.setValue(QStringLiteral("filter/platforms"), QStringList{QStringLiteral("netease")});
            settings.sync();
        }
        QCOMPARE(Config().policy().enabledPlatforms, QStringList{QStringLiteral("netease")});
    }

    // Unlike the two free-text keys, filter/platforms' migration target
    // is "explicitly empty", not "unset" -- the only way this key ever
    // holds `@Invalid()` is a user deliberately unchecking both platform
    // checkboxes, so migration must preserve that choice rather than
    // silently re-enabling both platforms.
    void migrationOfLeakedPlatformsInvalidLiteralPreservesExplicitEmptyNotDefault()
    {
        writeRawSettingsFileContents(QByteArrayLiteral("[filter]\nplatforms=@Invalid()\n"));
        Config config;
        config.migrateLegacySettings();
        QVERIFY(config.policy().enabledPlatforms.isEmpty());
        const QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                                 QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        QVERIFY(!settings.contains(QStringLiteral("filter/platforms")));
        QCOMPARE(settings.value(QStringLiteral("filter/platformsEmpty")).toBool(), true);
        // Idempotent, same as the other two keys.
        Config again;
        again.migrateLegacySettings();
        QVERIFY(again.policy().enabledPlatforms.isEmpty());
    }

    // A marker key holding anything other than a real bool literal (e.g.
    // a hand-typo'd value) reads as explicitly empty, because
    // QVariant::toBool() treats any string other than "false"/"0" as
    // true. Defensible: fail toward "nothing blacklisted" rather than
    // resurrecting a filter the user tried to clear. One case per key.

    void garbageBlacklistMarkerValueReadsAsExplicitlyEmpty()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("players/blacklistEmpty"), QStringLiteral("banana"));
        settings.sync();
        QVERIFY(Config().policy().serviceBlacklist.isEmpty());
    }

    void garbageMusicUrlPrefixesMarkerValueReadsAsExplicitlyEmpty()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("filter/musicUrlPrefixesEmpty"), QStringLiteral("banana"));
        settings.sync();
        QVERIFY(Config().policy().musicUrlPrefixes.isEmpty());
    }

    void garbagePlatformsMarkerValueReadsAsExplicitlyEmpty()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("filter/platformsEmpty"), QStringLiteral("banana"));
        settings.sync();
        QVERIFY(Config().policy().enabledPlatforms.isEmpty());
    }

    void debugLoggingDefaultsToFalse()
    {
        QCOMPARE(Config().debugLoggingEnabled(), false);
    }

    void debugLoggingReadsBackWrittenValue()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("logging/debug"), true);
        settings.sync();
        QCOMPARE(Config().debugLoggingEnabled(), true);
    }

    void proxyModeDefaultsToNone()
    {
        QCOMPARE(Config().proxyMode(), QStringLiteral("none"));
    }

    void proxyModeReadsBackWrittenValue()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("network/proxyMode"), QStringLiteral("manual"));
        settings.sync();
        QCOMPARE(Config().proxyMode(), QStringLiteral("manual"));
    }

    void proxyModeFallsBackToNoneForUnknownValue()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("network/proxyMode"), QStringLiteral("bogus"));
        settings.sync();
        QCOMPARE(Config().proxyMode(), QStringLiteral("none"));
    }

    void proxyUrlDefaultsToEmpty()
    {
        QCOMPARE(Config().proxyUrl(), QString());
    }

    void proxyUrlReadsBackWrittenValue()
    {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope,
                           QStringLiteral("plasma-lyrics"), QStringLiteral("plasma-lyricsd"));
        settings.setValue(QStringLiteral("network/proxyUrl"), QStringLiteral("socks5://127.0.0.1:1080"));
        settings.sync();
        QCOMPARE(Config().proxyUrl(), QStringLiteral("socks5://127.0.0.1:1080"));
    }
};

QTEST_GUILESS_MAIN(ConfigTest)
#include "tst_config.moc"
