#pragma once

#include "core/log/configlog.h"

#include <QString>
#include <QVariant>

namespace PlasmaLyrics {

// How a stored settings value is spelled inside a `config changed` line before
// quoted() wraps it. The frontend renders because only it knows the value's
// type; the daemon receives the rendered text and quotes it.
QString renderConfigValue(const QVariant &value);

// network/proxyUrl may carry credentials, so only what can be shown safely is
// rendered.
QString renderProxyUrlForLog(const QString &raw);

// Each report* logs the line locally under plasmalyrics.config and hands the
// same fields to the daemon's matching Note* Control method with
// QDBus::NoBlock, which never blocks plasmashell. A daemon that is not running,
// or one that predates these methods, simply has no copy of the line.
void reportConfigChange(const ConfigChange &change);
void reportSaveFailed(const QString &store, const QString &reason);
void reportRestartRequested();
void reportRestartFinished(bool success, const QString &error);

} // namespace PlasmaLyrics
