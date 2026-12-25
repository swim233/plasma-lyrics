#include "providers/deezer/deezerprovider.h"
#include "providers/kugou/kugouprovider.h"
#include "providers/kuwo/kuwoprovider.h"
#include "providers/netease/eapicipher.h"
#include "providers/petitlyrics/petitlyricsprovider.h"
#include "providers/qishui/qishuiprovider.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <zlib.h>

using namespace PlasmaLyrics;

namespace {

QByteArray compressZlib(const QByteArray &plain)
{
    uLongf destLen = compressBound(static_cast<uLong>(plain.size()));
    QByteArray out(static_cast<qsizetype>(destLen), Qt::Uninitialized);
    const int status = compress(reinterpret_cast<Bytef *>(out.data()), &destLen,
                                reinterpret_cast<const Bytef *>(plain.constData()),
                                static_cast<uLong>(plain.size()));
    Q_ASSERT(status == Z_OK);
    out.resize(static_cast<qsizetype>(destLen));
    return out;
}

} // namespace

class ExternalProvidersTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void eapiAes128MatchesFips197AndProducesParamsForm()
    {
        // NIST FIPS-197 Appendix B test vector (first 16-byte block).
        const QByteArray key = QByteArray::fromHex(QByteArrayLiteral("2b7e151628aed2a6abf7158809cf4f3c"));
        const QByteArray plain = QByteArray::fromHex(QByteArrayLiteral("3243f6a8885a308d313198a2e0370734"));
        const QByteArray encrypted = EapiCipher::aes128EcbEncrypt(plain, key);
        QCOMPARE(encrypted.size(), 32); // 16 bytes + 16-byte PKCS#7 padding block
        QCOMPARE(encrypted.left(16).toHex(), QByteArrayLiteral("3925841d02dc09fbdc118597196a0b32"));

        const QByteArray form = EapiCipher::encryptForm(
            QStringLiteral("/api/song/lyric/v1"),
            QJsonObject{{QStringLiteral("id"), QStringLiteral("12345")}});
        QVERIFY(form.startsWith(QByteArrayLiteral("params=")));
        const QByteArray hex = form.mid(7);
        QVERIFY(!hex.isEmpty());
        QCOMPARE(hex.size() % 32, 0);
        QCOMPARE(hex, hex.toUpper());
    }

    void kugouDecodesEncryptedKrcWithTranslation()
    {
        const QByteArray plainKrc = QByteArrayLiteral("[1000,1200]<0,500,0>你<500,700,0>好\n");
        QByteArray compressed = compressZlib(plainKrc);
        const QByteArray key = QByteArray::fromHex(QByteArrayLiteral("404761775e3274475136312dced26e69"));
        for (qsizetype i = 0; i < compressed.size(); ++i) {
            compressed[i] = static_cast<char>(
                static_cast<quint8>(compressed[i]) ^ static_cast<quint8>(key[i % 16]));
        }
        const QByteArray krcBytes = QByteArrayLiteral("krc1") + compressed;
        const QJsonObject payload{
            {QStringLiteral("status"), 200},
            {QStringLiteral("content"), QString::fromLatin1(krcBytes.toBase64())},
        };
        const auto doc = KugouProvider::parseDownloadResponse(QJsonDocument(payload).toJson());
        QVERIFY(doc.has_value());
        QVERIFY(doc->hasWords);
        QCOMPARE(doc->lines.size(), 1);
        QCOMPARE(doc->lines.first().text, QStringLiteral("你好"));
        QCOMPARE(doc->lines.first().words->size(), 2);
        QCOMPARE(doc->lines.first().words->at(1).endMs, 2200);
    }

    void qishuiParsesPlaintextKrcAndSearchCandidates()
    {
        const QByteArray searchJson = QByteArrayLiteral(
            "{\"errno\":0,\"data\":{\"list\":[{\"item_id\":\"9007199254740993\",\"title\":\"Song\","
            "\"author_info\":{\"name\":\"Artist\"},\"duration\":210}]}}");
        const auto candidates = QishuiProvider::parseSearchResponse(searchJson);
        QCOMPARE(candidates.size(), 1);
        QCOMPARE(candidates.first().trackId, QStringLiteral("9007199254740993"));
        QCOMPARE(candidates.first().lengthMs, 210000);

        const QByteArray lyricJson = QByteArrayLiteral(
            "{\"status_info\":{\"status_code\":0},\"lyric\":{\"type\":\"krc\","
            "\"content\":\"[2000,1000]<0,400,0>Hi <400,600,0>there\\n\"}}");
        const auto doc = QishuiProvider::parseLyricResponse(lyricJson);
        QVERIFY(doc.has_value());
        QVERIFY(doc->hasWords);
        QCOMPARE(doc->lines.size(), 1);
        QCOMPARE(doc->lines.first().text, QStringLiteral("Hi there"));
    }

    void kuwoDecodesLrcxWordTimings()
    {
        // Octal 13 -> decimal 11 -> k1 = 1, k2 = 1.
        // a=250, b=-250 -> |a+b|/(2*1)=0ms start offset, |a-b|/(2*1)=250ms duration.
        // a=650, b=-150 -> |a+b|/2=250ms start offset, |a-b|/2=400ms duration.
        const QByteArray rawText = QByteArrayLiteral(
            "[kuwo:13]\n[00:01.000]<250,-250>你<650,-150>好\n");
        QByteArray xored = rawText;
        const QByteArray key = QByteArrayLiteral("yeelion");
        for (qsizetype i = 0; i < xored.size(); ++i) {
            xored[i] = static_cast<char>(
                static_cast<quint8>(xored[i]) ^ static_cast<quint8>(key[i % key.size()]));
        }
        const QByteArray envelope = QByteArrayLiteral("tp=content\r\n\r\n")
            + compressZlib(xored.toBase64());
        const auto doc = KuwoProvider::parseLyricResponse(envelope);
        QVERIFY(doc.has_value());
        QVERIFY(doc->hasWords);
        QCOMPARE(doc->lines.size(), 1);
        QCOMPARE(doc->lines.first().text, QStringLiteral("你好"));
        QCOMPARE(doc->lines.first().words->size(), 2);
        QCOMPARE(doc->lines.first().words->at(0).startMs, 1000);
        QCOMPARE(doc->lines.first().words->at(0).endMs, 1250);
        QCOMPARE(doc->lines.first().words->at(1).startMs, 1250);
        QCOMPARE(doc->lines.first().words->at(1).endMs, 1650);
    }

    void petitLyricsParsesWsyXmlAndMergesLatinTokens()
    {
        const QByteArray wsy = QByteArrayLiteral(
            "<wsy><line>"
            "<word><starttime>1000</starttime><endtime>1300</endtime><wordstring>Hel</wordstring></word>"
            "<word><starttime>1300</starttime><endtime>1600</endtime><wordstring>lo</wordstring></word>"
            "<word><starttime>1600</starttime><endtime>2000</endtime><wordstring>世界</wordstring></word>"
            "</line></wsy>");
        const auto doc = PetitLyricsProvider::parseWsyDocument(wsy);
        QVERIFY(doc.has_value());
        QVERIFY(doc->hasWords);
        QCOMPARE(doc->lines.size(), 1);
        QCOMPARE(doc->lines.first().text, QStringLiteral("Hello世界"));
        QCOMPARE(doc->lines.first().words->size(), 2);
        QCOMPARE(doc->lines.first().words->at(0).text, QStringLiteral("Hello"));
        QCOMPARE(doc->lines.first().words->at(0).endMs, 1600);
        QCOMPARE(doc->lines.first().words->at(1).text, QStringLiteral("世界"));
    }

    void deezerParsesWordByWordAndAlignsTranslation()
    {
        const QByteArray payload = QByteArrayLiteral(
            "{\"track\":{\"lyrics\":{"
            "\"synchronizedLines\":[{\"milliseconds\":1000,\"line\":\"Hello world\",\"lineTranslated\":\"你好世界\"}],"
            "\"synchronizedWordByWordLines\":[{\"start\":1000,\"end\":2500,\"words\":["
            "{\"start\":1000,\"end\":1600,\"word\":\"Hello\"},"
            "{\"start\":1600,\"end\":2500,\"word\":\"world\"}]}]"
            "}}}");
        const QJsonObject data = QJsonDocument::fromJson(payload).object();
        const auto doc = DeezerProvider::parseLyricResponse(data);
        QVERIFY(doc.has_value());
        QVERIFY(doc->hasWords);
        QCOMPARE(doc->lines.size(), 1);
        QCOMPARE(doc->lines.first().text, QStringLiteral("Hello world"));
        QCOMPARE(doc->lines.first().translation, std::optional<QString>(QStringLiteral("你好世界")));
        QCOMPARE(doc->lines.first().words->size(), 2);
        QCOMPARE(doc->lines.first().words->at(0).text, QStringLiteral("Hello "));
    }
};

QTEST_GUILESS_MAIN(ExternalProvidersTest)
#include "tst_externalproviders.moc"
