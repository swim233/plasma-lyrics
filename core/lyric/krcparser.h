#pragma once

#include "lyricmodel.h"

#include <QStringView>

namespace PlasmaLyrics {

class KrcParser
{
public:
    /// Parses plaintext KRC word-timed lyrics (used by Kugou after decryption
    /// and by Qishui/Soda Music directly), including embedded [language:...]
    /// translation and romanization blocks.
    static LyricDocument parse(QStringView source);
};

} // namespace PlasmaLyrics
