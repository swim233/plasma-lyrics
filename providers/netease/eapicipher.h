#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QJsonObject>
#include <QStringView>

namespace PlasmaLyrics {

class EapiCipher
{
public:
    /// Encrypts plaintext using AES-128-ECB with PKCS#7 padding.
    /// Returns an empty byte array if key is not 16 bytes.
    static QByteArray aes128EcbEncrypt(QByteArrayView plaintext, QByteArrayView key);

    /// Encodes a NetEase EAPI request payload into an application/x-www-form-urlencoded
    /// "params=<UPPERCASE_HEX>" body.
    static QByteArray encryptForm(QStringView apiPath, const QJsonObject &payload);
};

} // namespace PlasmaLyrics
