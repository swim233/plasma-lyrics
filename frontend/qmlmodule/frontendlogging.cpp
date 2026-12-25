#include "frontendlogging.h"

namespace PlasmaLyrics {

// DESIGN.md decision 75. This code runs inside plasmashell, so these lines land
// in plasmashell's journal -- `journalctl --user
// QT_CATEGORY=plasmalyrics.config` -- and the daemon repeats each one under
// plasmalyrics.daemon.
Q_LOGGING_CATEGORY(lcConfig, "plasmalyrics.config", QtInfoMsg)

} // namespace PlasmaLyrics
