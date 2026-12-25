#pragma once

#include <QByteArray>
#include <QString>
#include <array>
#include <optional>

namespace PlasmaLyrics {

/// QQ Music's QRC payload cipher: a deliberately non-standard triple DES
/// followed by a zlib stream. It is emphatically NOT a security primitive.
/// The S-boxes, the PC-2 table and the initial permutations differ from the
/// standard, so a stock DES implementation decrypts every block without
/// complaint and produces rubbish. That rubbish never reaches a caller: it
/// is not a valid zlib stream, so a payload either inflates and is bit-exact
/// or does not inflate at all. See DESIGN.md decision 71 for the enumerated
/// deviations, the verification evidence and its limits; decision 68 is the
/// provider that uses this.
namespace QrcCipher {

/// One DES key schedule: sixteen 48-bit round keys, each held as six bytes.
using KeySchedule = std::array<std::array<quint8, 6>, 16>;

/// The three fixed keys, applied in the order key3/key2/key1.  They are
/// published constants of the format, not secrets.
QByteArray key1();
QByteArray key2();
QByteArray key3();

/// Exposed so the deviations can be tested where they are introduced rather
/// than only through an end-to-end decrypt.
KeySchedule keySchedule(QByteArrayView key, bool decrypt);
std::array<quint8, 8> cryptBlock(const std::array<quint8, 8> &block, const KeySchedule &schedule);

/// Runs the three schedules over one block in the order the format uses.
std::array<quint8, 8> tripleDesBlock(const std::array<quint8, 8> &block);

/// Decrypts a hex-encoded QRC payload into its UTF-8 text.  Returns nullopt
/// and sets *error on malformed hex, a truncated body or a zlib stream that
/// does not inflate.  The UTF-8 BOM the payload carries is stripped.
std::optional<QString> decryptHex(QByteArrayView hex, QString *error = nullptr);

std::optional<QString> decrypt(QByteArrayView cipherText, QString *error = nullptr);

} // namespace QrcCipher

} // namespace PlasmaLyrics
