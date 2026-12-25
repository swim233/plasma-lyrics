#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QQmlPropertyMap>
#include <QString>
#include <QVariant>

namespace PlasmaLyrics {

// Observes one plasmoid instance's kcfg-backed configuration and reports every
// change as store="applet" (DESIGN.md decision 75 / configlog.h).
//
// One hook on the property map rather than one per settings page:
// Plasmoid.configuration is shared by all the config pages and both form
// factors, and TextPolicy.migrateConfiguration() (run from main.qml's
// Component.onCompleted) writes keys programmatically.
//
// Plasmoid.configuration is a KConfigPropertyMap (KF6 KConfigQml), a
// QQmlPropertyMap subclass whose valueChanged(key, value) signal carries only
// the new value. The snapshot below supplies the old one: it is filled from
// configuration->keys() when configuration is set and updated on every
// valueChanged.
class ConfigChangeLogger : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QQmlPropertyMap *configuration READ configuration WRITE setConfiguration
                   NOTIFY configurationChanged)
    Q_PROPERTY(uint appletId READ appletId WRITE setAppletId NOTIFY appletIdChanged)
    Q_PROPERTY(QString form READ form WRITE setForm NOTIFY formChanged)

public:
    explicit ConfigChangeLogger(QObject *parent = nullptr);

    QQmlPropertyMap *configuration() const;
    void setConfiguration(QQmlPropertyMap *configuration);

    uint appletId() const;
    void setAppletId(uint appletId);

    QString form() const;
    void setForm(const QString &form);

Q_SIGNALS:
    void configurationChanged();
    void appletIdChanged();
    void formChanged();

private:
    void onValueChanged(const QString &key, const QVariant &value);

    // QPointer rather than a raw pointer: Plasmoid.configuration outlives the
    // applet today, but no ownership contract guarantees it. Once the map is
    // destroyed this reads back as null, i.e. "no configuration", instead of
    // dangling.
    QPointer<QQmlPropertyMap> m_configuration;
    uint m_appletId = 0;
    QString m_form;
    // Config key -> already-rendered value (renderConfigValue()), never the
    // raw QVariant: two QVariants that render the same text (e.g. int 34 vs
    // QString "34") must not be treated as a change.
    QHash<QString, QString> m_snapshot;
};

} // namespace PlasmaLyrics
