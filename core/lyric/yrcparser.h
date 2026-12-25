#pragma once

#include "lyricmodel.h"

#include <QStringView>

namespace PlasmaLyrics {

class YrcParser
{
public:
    /// Parses NetEase YRC word-timed lyrics and merges companion translation
    /// and romanization streams. Falls back to LRC when YRC carries no valid
    /// word timings.
    static LyricDocument assemble(QStringView yrc,
                                  QStringView ytlrc = {},
                                  QStringView yromalrc = {},
                                  QStringView lrcFallback = {},
                                  QStringView tlyricFallback = {},
                                  QStringView romalrcFallback = {});
};

} // namespace PlasmaLyrics
