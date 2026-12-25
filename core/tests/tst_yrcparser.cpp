#include "core/lyric/yrcparser.h"

#include "core/lyric/timeline.h"

#include <QTest>

using namespace PlasmaLyrics;

class YrcParserTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void parsesWordTimedYrcWithCreditsTranslationAndRomanization()
    {
        const QString yrc = QStringLiteral(
            "{\"t\":0,\"c\":[{\"tx\":\"作词: \"},{\"tx\":\"Tester\"}]}\n"
            "[1000,2000](1000,800,0)Hel(1800,1200,0)lo\n"
            "[4000,1500](4000,500,0)世(4500,1000,0)界\n");
        const QString ytlrc = QStringLiteral(
            "[00:01.00]你好\n"
            "[00:04.00]世界译文\n");
        const QString yromalrc = QStringLiteral(
            "[00:01.00]he lo\n"
            "[00:04.00]shi jie\n");

        const LyricDocument doc = YrcParser::assemble(yrc, ytlrc, yromalrc);
        QVERIFY(doc.hasWords);
        QCOMPARE(doc.lines.size(), 3);
        QVERIFY(doc.lines[0].credit);
        QCOMPARE(doc.lines[0].text, QStringLiteral("作词: Tester"));

        QCOMPARE(doc.lines[1].startMs, 1000);
        QCOMPARE(doc.lines[1].endMs, 3000);
        QCOMPARE(doc.lines[1].text, QStringLiteral("Hello"));
        QCOMPARE(doc.lines[1].translation, std::optional<QString>(QStringLiteral("你好")));
        QCOMPARE(doc.lines[1].romanization, std::optional<QString>(QStringLiteral("he lo")));
        QVERIFY(doc.lines[1].words.has_value());
        QCOMPARE(doc.lines[1].words->size(), 2);
        QCOMPARE(doc.lines[1].words->at(0).text, QStringLiteral("Hel"));
        QCOMPARE(doc.lines[1].words->at(0).endMs, 1800);
        QCOMPARE(doc.lines[1].words->at(1).text, QStringLiteral("lo"));
        QCOMPARE(doc.lines[1].words->at(1).endMs, 3000);

        const auto filtered = filterLeadingCredits(doc.lines);
        QCOMPARE(filtered.size(), 2);
        QCOMPARE(filtered.first().text, QStringLiteral("Hello"));
    }

    void fallsBackToLrcAndRomanizationWhenYrcMissing()
    {
        const QString lrc = QStringLiteral("[00:02.00]夜に駆ける\n");
        const QString tlyric = QStringLiteral("[00:02.00]奔向夜晚\n");
        const QString romalrc = QStringLiteral("[00:02.00]yoru ni kakeru\n");

        const LyricDocument doc = YrcParser::assemble({}, {}, {}, lrc, tlyric, romalrc);
        QVERIFY(!doc.hasWords);
        QCOMPARE(doc.lines.size(), 1);
        QCOMPARE(doc.lines.first().text, QStringLiteral("夜に駆ける"));
        QCOMPARE(doc.lines.first().translation, std::optional<QString>(QStringLiteral("奔向夜晚")));
        QCOMPARE(doc.lines.first().romanization, std::optional<QString>(QStringLiteral("yoru ni kakeru")));
    }

    void matchesFallbackLrcTranslationByTextWhenTimestampsDiffer()
    {
        const QString yrc = QStringLiteral("[1500,2000](1500,1000,0)若能(2500,1000,0)再相见\n");
        const QString lrc = QStringLiteral("[00:01.00]若能再相见\n");
        const QString tlyric = QStringLiteral("[00:01.00]If we meet again\n");

        const LyricDocument doc = YrcParser::assemble(yrc, {}, {}, lrc, tlyric, {});
        QVERIFY(doc.hasWords);
        QCOMPARE(doc.lines.size(), 1);
        QCOMPARE(doc.lines.first().translation, std::optional<QString>(QStringLiteral("If we meet again")));
    }
};

QTEST_GUILESS_MAIN(YrcParserTest)
#include "tst_yrcparser.moc"
