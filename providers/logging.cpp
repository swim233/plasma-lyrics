#include "providers/logging.h"

namespace PlasmaLyrics {

// Unreferenced categories cost nothing, so splitting these definitions per
// provider would only add an #if in CMake and here without buying anything.
Q_LOGGING_CATEGORY(lcNetease, "plasmalyrics.provider.netease", QtInfoMsg)
Q_LOGGING_CATEGORY(lcAmll, "plasmalyrics.provider.amll", QtInfoMsg)
Q_LOGGING_CATEGORY(lcLocal, "plasmalyrics.provider.local", QtInfoMsg)
Q_LOGGING_CATEGORY(lcQq, "plasmalyrics.provider.qq", QtInfoMsg)
Q_LOGGING_CATEGORY(lcKugou, "plasmalyrics.provider.kugou", QtInfoMsg)
Q_LOGGING_CATEGORY(lcQishui, "plasmalyrics.provider.qishui", QtInfoMsg)
Q_LOGGING_CATEGORY(lcKuwo, "plasmalyrics.provider.kuwo", QtInfoMsg)
Q_LOGGING_CATEGORY(lcPetitLyrics, "plasmalyrics.provider.petitlyrics", QtInfoMsg)
Q_LOGGING_CATEGORY(lcDeezer, "plasmalyrics.provider.deezer", QtInfoMsg)

} // namespace PlasmaLyrics
