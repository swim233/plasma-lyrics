#include "core/lyric/krcparser.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>

using namespace PlasmaLyrics;

class KrcParserTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parsesKrcWordsTranslationAndRomanization()
    {
        const QJsonObject langDoc{
            {QStringLiteral("content"),
             QJsonArray{
                 QJsonObject{{QStringLiteral("type"), 1},
                             {QStringLiteral("lyricContent"),
                              QJsonArray{QJsonArray{QStringLiteral("你好")},
                                         QJsonArray{QStringLiteral("//")}}}},
                 QJsonObject{{QStringLiteral("type"), 0},
                             {QStringLiteral("lyricContent"),
                              QJsonArray{QJsonArray{QStringLiteral("ni "), QStringLiteral("hao")},
                                         QJsonArray{QStringLiteral("shi "), QStringLiteral("jie")}}}},
             }}};
        const QString langTag = QString::fromLatin1(
            QJsonDocument(langDoc).toJson(QJsonDocument::Compact).toBase64());
        const QString krc = QStringLiteral(
            "[language:%1]\n"
            "[1000,1500]<0,600,0>你<600,900,0>好\n"
            "[3000,1200]<0,500,0>世<500,700,0>界\n").arg(langTag);

        const LyricDocument doc = KrcParser::parse(krc);
        QVERIFY(doc.hasWords);
        QCOMPARE(doc.lines.size(), 2);

        QCOMPARE(doc.lines[0].startMs, 1000);
        QCOMPARE(doc.lines[0].endMs, 2500);
        QCOMPARE(doc.lines[0].text, QStringLiteral("你好"));
        QCOMPARE(doc.lines[0].translation, std::optional<QString>(QStringLiteral("你好")));
        QCOMPARE(doc.lines[0].romanization, std::optional<QString>(QStringLiteral("ni hao")));
        QVERIFY(doc.lines[0].words.has_value());
        QCOMPARE(doc.lines[0].words->size(), 2);
        QCOMPARE(doc.lines[0].words->at(0).startMs, 1000);
        QCOMPARE(doc.lines[0].words->at(0).endMs, 1600);
        QCOMPARE(doc.lines[0].words->at(1).startMs, 1600);
        QCOMPARE(doc.lines[0].words->at(1).endMs, 2500);

        // "//" placeholder translation must be ignored.
        QVERIFY(!doc.lines[1].translation.has_value());
        QCOMPARE(doc.lines[1].romanization, std::optional<QString>(QStringLiteral("shi jie")));
    }

    void rejectsNonWordTimedInput()
    {
        const LyricDocument doc = KrcParser::parse(QStringLiteral("[00:01.00]Plain LRC\n"));
        QVERIFY(doc.lines.isEmpty());
        QVERIFY(!doc.hasWords);
    }
};

QTEST_GUILESS_MAIN(KrcParserTest)
#include "tst_krcparser.moc"
