#include "providers/logging.h"

namespace PlasmaLyrics {

// Not split per provider: unreferenced categories cost nothing.
Q_LOGGING_CATEGORY(lcNetease, "plasmalyrics.provider.netease", QtInfoMsg)
Q_LOGGING_CATEGORY(lcAmll, "plasmalyrics.provider.amll", QtInfoMsg)
Q_LOGGING_CATEGORY(lcLocal, "plasmalyrics.provider.local", QtInfoMsg)
Q_LOGGING_CATEGORY(lcQq, "plasmalyrics.provider.qq", QtInfoMsg)

} // namespace PlasmaLyrics
