#include "core/match/matcher.h"

#include <QRegularExpression>
#include <QTest>
#include <algorithm>

using namespace PlasmaLyrics;

class MatcherTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void splitsBrowserArtist()
    {
        QCOMPARE(cleanArtists({QStringLiteral("闹闹丶/FFF君/欧Ωhm/洛天依Official")}).size(), 4);
    }

    void splitsTrailingNativeScriptAlias()
    {
        // netease stores some performers as "primary name (native-script
        // alias)", e.g. the literal string "BTS (防弹少年团)" -- both halves
        // name the same group, so this must become two entries, not one
        // merged blob that matches neither name well (DESIGN.md decision 44).
        const auto artists = cleanArtists({QStringLiteral("BTS (防弹少年团)")});
        QCOMPARE(artists.size(), 2);
        QVERIFY(artists.contains(QStringLiteral("bts")));
        QVERIFY(artists.contains(normalizeSearchText(QStringLiteral("防弹少年团"))));
    }

    void doesNotSplitParensThatAreNotTrailing()
    {
        // Only a *trailing* parenthetical is an alias; anywhere else it is part
        // of the performer's own name. The mid-string shape is the one that
        // distinguishes "anchored to the end" from "anchored only at the open
        // paren", which would silently drop the " G" that follows.
        const auto atStart = cleanArtists({QStringLiteral("(Sandy) Alex G")});
        QCOMPARE(atStart.size(), 1);
        QCOMPARE(atStart.first(), normalizeSearchText(QStringLiteral("(Sandy) Alex G")));

        const auto inMiddle = cleanArtists({QStringLiteral("Alex (Sandy) G")});
        QCOMPARE(inMiddle.size(), 1);
        QCOMPARE(inMiddle.first(), normalizeSearchText(QStringLiteral("Alex (Sandy) G")));
    }

    void compoundCandidateNameNoLongerUndercountsArtistSimilarity()
    {
        // One concrete instance, NOT a general monotonicity guarantee: there is
        // none, because cleanArtists replaces a merged token rather than only
        // adding to it (DESIGN.md decision 44). The shape is Resolver's real
        // one: a bare query artist against a candidate that carries the same
        // name plus a native-script alias.
        const TrackQuery query{QStringLiteral("Spring Day"), {QStringLiteral("BTS")}, QString(), 0};
        const Candidate plain{QStringLiteral("1"), QStringLiteral("Spring Day"), {QStringLiteral("BTS")}, QString(), 0};
        const Candidate withAlias{QStringLiteral("2"), QStringLiteral("Spring Day"),
                                  {QStringLiteral("BTS (防弹少年团)")}, QString(), 0};
        QVERIFY(scoreCandidate(query, withAlias).artists >= scoreCandidate(query, plain).artists);
    }

    void compoundArtistAliasNoLongerUndercountsArtistSimilarity()
    {
        // Merged into one token, the compound name would only score through
        // textSimilarity's containment branch, fall below decision 45's alias
        // artist bar and wrongly reject a genuine match.
        const TrackQuery query{QStringLiteral("Spring Day"), {QStringLiteral("BTS")}, QString(), 0};
        const Candidate candidate{QStringLiteral("2626124904"), QStringLiteral("Spring Day"),
                                  {QStringLiteral("BTS (防弹少年团)")}, QString(), 0};
        const auto score = scoreCandidate(query, candidate);
        QCOMPARE(score.artists, 1.0);
    }

    void choosesCorrectDurationVersion()
    {
        const TrackQuery query{QStringLiteral("魔法厨娘"), {QStringLiteral("洛天依")}, QString(), 286100};
        const QList<Candidate> candidates{
            {QStringLiteral("33497601"), QStringLiteral("魔法厨娘"), {QStringLiteral("洛天依")}, QString(), 284328},
            {QStringLiteral("1418713342"), QStringLiteral("魔法厨娘"), {QStringLiteral("洛天依")}, QString(), 286289},
            {QStringLiteral("423776453"), QStringLiteral("魔法厨娘"), {QStringLiteral("洛天依")}, QString(), 286066}};
        const auto ranked = rankCandidates(query, candidates);
        QCOMPARE(ranked.first().candidate.trackId, QStringLiteral("423776453"));
        QVERIFY(isAcceptableMatch(ranked.first()));
    }

    void alternateTitleRescuesLocalizedTitle()
    {
        // 偶像 is the Mandarin storefront's localized title for YOASOBI's
        // アイドル; without transNames as evidence this is a not-found.
        const TrackQuery query{QStringLiteral("偶像"), {QStringLiteral("YOASOBI")}, QString(), 213234};
        const Candidate candidate{QStringLiteral("2034742057"), QStringLiteral("アイドル"),
                                  {QStringLiteral("YOASOBI")}, QString(), 213233,
                                  {QStringLiteral("偶像")}};
        const auto score = scoreCandidate(query, candidate);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.titleViaAlternate);
        const QList<RankedCandidate> ranked{{candidate, score}};
        QVERIFY(isAcceptableMatch(ranked.first()));
    }

    void emptyAlternateTitlesScoreIdenticallyToBeforeTheFeature()
    {
        // A candidate with no alternateTitles must score exactly as if the
        // feature did not exist.
        const TrackQuery query{QStringLiteral("魔法厨娘"), {QStringLiteral("洛天依")}, QString(), 286100};
        const Candidate candidate{QStringLiteral("423776453"), QStringLiteral("魔法厨娘"),
                                  {QStringLiteral("洛天依")}, QString(), 286066};
        QVERIFY(candidate.alternateTitles.isEmpty());
        const auto score = scoreCandidate(query, candidate);
        QCOMPARE(score.title, 1.0);
        QVERIFY(!score.titleViaAlternate);
        // The weights are pinned too: alternate titles may only affect
        // score.title.
        QCOMPARE(score.total, score.title * 0.5 + score.artists * 0.2 + score.album * 0.1 + score.duration * 0.2);
    }

    void unrelatedAlternateTitleDoesNotInflateScore()
    {
        // An alternate title that doesn't match the query must not add any
        // score, and must not pull an unrelated candidate over the threshold.
        const TrackQuery query{QStringLiteral("偶像"), {QStringLiteral("YOASOBI")}, QString(), 213234};
        const Candidate candidate{QStringLiteral("9999999"), QStringLiteral("完全不相关的歌名"),
                                  {QStringLiteral("某人")}, QString(), 213233,
                                  {QStringLiteral("另一个不相关的别名")}};
        const auto score = scoreCandidate(query, candidate);
        QCOMPARE(score.title, 0.0);
        QVERIFY(!score.titleViaAlternate);
        const QList<RankedCandidate> ranked{{candidate, score}};
        QVERIFY(!isAcceptableMatch(ranked.first()));
    }

    void romanizedTitleRescuedByLocalizedFallback()
    {
        // us storefront romanizes 群青 as "Gunjou"; netease never romanizes
        // Japanese titles, so transNames is None here and the primary title
        // path can't see it -- only chooseMatch's fallback path (decision 45)
        // can. The pool is a real search response.
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const QList<Candidate> candidates{
            {QStringLiteral("1875383422"), QStringLiteral("Gunjou (Yoasobi)"), {QStringLiteral("Vangakuz")}, QString(), 243941},
            {QStringLiteral("2042876595"), QStringLiteral("Gunjou (8-Bit YOASOBI Emulation)"), {QStringLiteral("8-Bit Arcade")}, QString(), 246061},
            {QStringLiteral("1472480890"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("3389005906"), QStringLiteral("オリオン"), {QStringLiteral("YOASOBI")}, QString(), 206586},
            {QStringLiteral("1459343252"), QStringLiteral("たぶん"), {QStringLiteral("YOASOBI")}, QString(), 258666,
             {QStringLiteral("大概")}},
            {QStringLiteral("2042879549"), QStringLiteral("Gunjou (Originally Performed by YOASOBI)"),
             {QStringLiteral("Backing Business")}, QString(), 249324},
            {QStringLiteral("3323596738"), QStringLiteral("GUNJOU (Cover)"), {QStringLiteral("Omnixor")}, QString(), 262153},
            {QStringLiteral("2083182016"), QStringLiteral("勇者"), {QStringLiteral("YOASOBI")}, QString(), 194164},
            {QStringLiteral("2034742057"), QStringLiteral("アイドル"), {QStringLiteral("YOASOBI")}, QString(), 213233,
             {QStringLiteral("偶像")}},
            {QStringLiteral("1803908863"), QStringLiteral("怪物"), {QStringLiteral("YOASOBI")}, QString(), 206000}};
        const auto ranked = rankCandidates(query, candidates);
        // Rank-1 is the "Originally Performed by YOASOBI" backing track: its
        // title strips to an exact match and only decision 70's artist floor
        // rejects it (see
        // candidateGlossArtistFloorDoesNotDisturbTheRomanizedFallback). It must
        // stay unacceptable, or the fallback below would not run at all.
        QVERIFY(!isAcceptableMatch(ranked.first()));
        const auto chosen = chooseMatch(ranked, true);
        QVERIFY(chosen.has_value());
        QCOMPARE(chosen->candidate.trackId, QStringLiteral("1472480890"));
    }

    void localizedTitleStillCaughtByPrimaryPath()
    {
        // Same 偶像/アイドル pair, through chooseMatch with the full real
        // candidate pool: the primary path must win outright through
        // transNames, without needing the fallback at all.
        const TrackQuery query{QStringLiteral("偶像"), {QStringLiteral("YOASOBI")}, QString(), 213234};
        const QList<Candidate> candidates{
            {QStringLiteral("2034742057"), QStringLiteral("アイドル"), {QStringLiteral("YOASOBI")}, QString(), 213233,
             {QStringLiteral("偶像")}},
            {QStringLiteral("2083870325"), QStringLiteral("アイドル"), {QStringLiteral("YOASOBI")}, QString(), 211733,
             {QStringLiteral("偶像")}},
            {QStringLiteral("2599476826"), QStringLiteral("アイドル Yoasobi"), {QStringLiteral("Get A Better Beat")},
             QString(), 170666, {QStringLiteral("偶像 Yoasobi")}},
            {QStringLiteral("1472480890"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("2049587772"), QStringLiteral("アイドル (偶像)"), {QStringLiteral("Cherry酱")}, QString(), 213233},
            {QStringLiteral("2048049634"), QStringLiteral("YOASOBI - アイドル（YunFuCola remix）"),
             {QStringLiteral("YunFu")}, QString(), 213241, {QStringLiteral("偶像")}},
            {QStringLiteral("2041800151"), QStringLiteral("偶像(アイドル)【Cvoer：YOASOBI】"), {QStringLiteral("兰音Reine")},
             QString(), 215421},
            {QStringLiteral("2042621628"), QStringLiteral("偶像"), {QStringLiteral("カンザキイオリ")}, QString(), 292633},
            {QStringLiteral("3389005906"), QStringLiteral("オリオン"), {QStringLiteral("YOASOBI")}, QString(), 206586},
            {QStringLiteral("1459343252"), QStringLiteral("たぶん"), {QStringLiteral("YOASOBI")}, QString(), 258666,
             {QStringLiteral("大概")}}};
        const auto ranked = rankCandidates(query, candidates);
        QVERIFY(isAcceptableMatch(ranked.first()));
        QCOMPARE(ranked.first().candidate.trackId, QStringLiteral("2034742057"));
        // Prove it's the primary path, not the fallback, that wins: disabling
        // the fallback must not change the outcome.
        const auto chosen = chooseMatch(ranked, false);
        QVERIFY(chosen.has_value());
        QCOMPARE(chosen->candidate.trackId, QStringLiteral("2034742057"));
    }

    void bilingualGlossParentheticalRescuesCorrectCandidate()
    {
        // The untranslated bracket keeps the plain title just under the
        // title-threshold although everything else lines up; the query variant
        // without it is an exact match. The fixture is constructed, not a real
        // response: both sides share lengthMs and album, so score.title is all
        // that differs between the two candidates. The Instrumental one must
        // stay rejected, with the plain title's score.
        const TrackQuery query{QStringLiteral("青さは止んだ (青春已逝)"),
                               {QStringLiteral("ナナツカゼ")}, QStringLiteral("青さは止んだ"), 213233};
        const QList<Candidate> candidates{
            {QStringLiteral("3363002263"), QStringLiteral("青さは止んだ"),
             {QStringLiteral("ナナツカゼ")}, QStringLiteral("青さは止んだ"), 213233},
            {QStringLiteral("3363001374"), QStringLiteral("青さは止んだ (Instrumental)"),
             {QStringLiteral("ナナツカゼ")}, QStringLiteral("青さは止んだ"), 213233}};

        const auto ranked = rankCandidates(query, candidates);

        QCOMPARE(ranked.first().candidate.trackId, QStringLiteral("3363002263"));
        QCOMPARE(ranked.first().score.title, 1.0);
        QCOMPARE(ranked.first().score.artists, 1.0);
        QCOMPARE(ranked.first().score.album, 1.0);
        QCOMPARE(ranked.first().score.duration, 1.0);
        QCOMPARE(ranked.first().score.total, 1.0);
        // This win depends on the gloss strip, so passesGlossVariantGate must
        // let it through on the matching durations.
        // glossVariantDurationGateRejectsATooShortSameArtistTrack is the same
        // shape with durations far apart, and must reject.
        QVERIFY(ranked.first().score.titleViaGlossVariant);
        QVERIFY(isAcceptableMatch(ranked.first()));

        const auto instrumental = std::find_if(ranked.cbegin(), ranked.cend(), [](const auto &item) {
            return item.candidate.trackId == QStringLiteral("3363001374");
        });
        QVERIFY(instrumental != ranked.cend());
        QCOMPARE(instrumental->score.title, 7.0 / 19.0);
        QCOMPARE(instrumental->score.total, 0.5 * (7.0 / 19.0) + 0.2 + 0.1 + 0.2);
        // Pin the mechanism, not just the score: the stripped variant is not an
        // exact match here and so must not count, which leaves the
        // title-threshold as the only thing that blocks this candidate.
        QVERIFY(!instrumental->score.titleViaGlossVariant);
        QVERIFY(!isAcceptableMatch(*instrumental));
        QCOMPARE(candidateRejectionReason(*instrumental), QStringLiteral("title-threshold"));
    }

    void preserveVersionsGlossStrippingNeverAppliesToVersionMarkers()
    {
        // A bracket that carries a version marker must never be treated as a
        // strippable gloss, or a query for the live version would exact-match
        // the studio recording (DESIGN.md decision 54). The pinned value is the
        // unstripped titles' similarity; any change means the bracket started
        // getting stripped.
        const TrackQuery query{QStringLiteral("Example Song (Live)"),
                               {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidate{QStringLiteral("studio"), QStringLiteral("Example Song"),
                                  {QStringLiteral("Singer")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate, MatchPolicy::PreserveVersions);

        QCOMPARE(score.versionTier, VersionTier::OneSided);
        QCOMPARE(score.title, 12.0 / 17.0);
    }

    void preserveVersionsGlossStrippingNeverAppliesToCleanTitleOnlyMarkers()
    {
        // "版" and "ver" are markers cleanTitle's own regex recognizes but
        // versionEvidence()'s table does not carry on their own, so the guard
        // has to be the union of both. Otherwise these brackets would read as
        // localized aliases, and a query for one version would exact-match a
        // different, unversioned recording. The pinned values are the unstripped
        // titles' similarity.
        const TrackQuery queryVer{QStringLiteral("歌名 (2024版)"), {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidateVer{QStringLiteral("plain-ver"), QStringLiteral("歌名"),
                                     {QStringLiteral("Singer")}, QString(), 0};
        const auto scoreVer = scoreCandidate(queryVer, candidateVer, MatchPolicy::PreserveVersions);
        QCOMPARE(scoreVer.title, 2.0 / 8.0);

        const TrackQuery queryEn{QStringLiteral("Song (Ver. 2)"), {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidateEn{QStringLiteral("plain-en"), QStringLiteral("Song"),
                                    {QStringLiteral("Singer")}, QString(), 0};
        const auto scoreEn = scoreCandidate(queryEn, candidateEn, MatchPolicy::PreserveVersions);
        QCOMPARE(scoreEn.title, 4.0 / 10.0);
    }

    void splitTrailingGlossStripsAHarmlessLocalizedAlias()
    {
        QString main;
        QVERIFY(splitTrailingGloss(QStringLiteral("青さは止んだ (青春已逝)"), &main));
        QCOMPARE(main, QStringLiteral("青さは止んだ"));
    }

    void splitTrailingGlossNeverStripsVersionEvidenceMarkers()
    {
        QString main;
        QVERIFY(!splitTrailingGloss(QStringLiteral("Example Song (Live)"), &main));
        QVERIFY(!splitTrailingGloss(QStringLiteral("青さは止んだ (Instrumental)"), &main));
    }

    void splitTrailingGlossNeverStripsCleanTitleOnlyMarkers()
    {
        // Markers only cleanTitle's regex knows, not versionEvidence()'s table:
        // the guard must be the union of both.
        QString main;
        QVERIFY(!splitTrailingGloss(QStringLiteral("歌名 (2024版)"), &main));
        QVERIFY(!splitTrailingGloss(QStringLiteral("Song (Ver. 2)"), &main));
    }

    void splitTrailingGlossHasNothingToStripWithoutATrailingBracket()
    {
        QString main;
        QVERIFY(!splitTrailingGloss(QStringLiteral("Plain Title"), &main));
    }

    // splitTrailingGloss's fast-reject is equivalent to a regex no-match only as
    // long as its trim loop's QChar::isSpace() covers whatever the pattern's
    // `\s` can match, which without UseUnicodePropertiesOption is ASCII
    // whitespace only. One case per direction a future edit could break that:
    void splitTrailingGlossAcceptsATrailingAsciiTabAfterTheCloseParen()
    {
        // Trimming only a literal space would stop at this tab and return false
        // before the regex runs, although the regex's own `\s*$` accepts it.
        QString main;
        const QString tabTail = QStringLiteral("Foo (Bar)") + QChar(0x0009);
        QVERIFY(splitTrailingGloss(tabTail, &main));
        QCOMPARE(main, QStringLiteral("Foo"));
    }

    void splitTrailingGlossRejectsATrailingIdeographicSpaceAfterTheCloseParen()
    {
        // U+3000 passes the isSpace() trim, but the pattern's `\s` cannot
        // consume it, so this is not a gloss. Adding UseUnicodePropertiesOption
        // to the pattern would flip the answer.
        QString main;
        const QString ideographicTail = QStringLiteral("Foo (Bar)") + QChar(0x3000);
        QVERIFY(!splitTrailingGloss(ideographicTail, &main));
    }

    // The two cases above pin one code point each. An edit that drops another
    // ASCII whitespace from the trim loop, or adds a single code point such as
    // NBSP to the regex's class, would slip past both.
    //
    // The expected answer is derived at run time by asking a bare `\s`, not
    // hardcoded as a list: isSpace() comes from Qt's Unicode tables and `\s`
    // from PCRE2's, and either can shift between versions. The scan stops at
    // U+FFFF because all Unicode whitespace is in the Basic Multilingual Plane,
    // which also keeps every code point a single QChar.
    void splitTrailingGlossFastRejectAgreesWithTheBareRegexForEveryWhitespaceCodepoint_data()
    {
        QTest::addColumn<uint>("codepoint");
        QTest::addColumn<bool>("bareRegexMatches");

        // Deliberately not matcher.cpp's `pattern`, so that a change there
        // cannot also change what this test expects.
        static const QRegularExpression bareWhitespace(QStringLiteral(R"(^\s$)"));

        for (uint c = 0x0000; c <= 0xFFFF; ++c) {
            const QChar ch(static_cast<char16_t>(c));
            if (!ch.isSpace()) {
                continue;
            }
            const bool bareMatches = bareWhitespace.match(QString(ch)).hasMatch();
            QTest::newRow(qPrintable(QStringLiteral("U+%1").arg(c, 4, 16, QLatin1Char('0')).toUpper()))
                << c << bareMatches;
        }
    }

    void splitTrailingGlossFastRejectAgreesWithTheBareRegexForEveryWhitespaceCodepoint()
    {
        QFETCH(uint, codepoint);
        QFETCH(bool, bareRegexMatches);

        const QString title = QStringLiteral("Foo (Bar)") + QChar(static_cast<char16_t>(codepoint));
        QString main;
        const bool stripped = splitTrailingGloss(title, &main);

        QCOMPARE(stripped, bareRegexMatches);
        if (stripped) {
            QCOMPARE(main, QStringLiteral("Foo"));
        }
    }

    void unrelatedBracketedAsideCannotDragAWrongSongOverThreshold()
    {
        // splitTrailingGloss strips any bracket without a version marker, so a
        // completely unrelated aside also produces a query variant. That variant
        // must not drag an unrelated candidate over the title-threshold.
        const TrackQuery query{QStringLiteral("真正的歌 (完全无关的备注文字)"),
                               {QStringLiteral("对的人")}, QString(), 0};
        const Candidate candidate{QStringLiteral("wrong"), QStringLiteral("Unrelated English Title"),
                                  {QStringLiteral("Nobody")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.title < 0.55);
        QVERIFY(!isAcceptableMatch({candidate, score}));
    }

    void glossVariantDurationGateRejectsATooShortSameArtistTrack()
    {
        // The reason passesGlossVariantGate exists: "心跳 (跳动的心)" strips to
        // "心跳", an exact match for a different, much shorter recording by the
        // same artist. Title and artist alone clear both thresholds, because
        // duration's weight is too small to block them (DESIGN.md decision 45:
        // no lyrics rather than wrong lyrics).
        const TrackQuery query{QStringLiteral("心跳 (跳动的心)"), {QStringLiteral("歌手A")}, QString(), 200000};
        const Candidate candidate{QStringLiteral("wrong"), QStringLiteral("心跳"),
                                  {QStringLiteral("歌手A")}, QString(), 15000};

        const auto score = scoreCandidate(query, candidate);

        QCOMPARE(score.title, 1.0);
        QCOMPARE(score.artists, 1.0);
        QCOMPARE(score.duration, 0.0);
        QCOMPARE(score.total, 0.7);
        QVERIFY(score.titleViaGlossVariant);
        QVERIFY(!isAcceptableMatch({candidate, score}));
        QCOMPARE(candidateRejectionReason({candidate, score}), QStringLiteral("gloss-duration-threshold"));
    }

    void glossVariantMustMatchExactlyToCount()
    {
        // The stripped "心跳" is a strict prefix of "心跳吧", a different song by
        // the same artist, and textSimilarity's containment fast-path would put
        // it over the title-threshold. A stripped variant only counts on an
        // exact match, so this is scored on the plain title alone.
        const TrackQuery query{QStringLiteral("心跳 (跳动的心)"), {QStringLiteral("歌手A")}, QString(), 0};
        const Candidate candidate{QStringLiteral("wrong"), QStringLiteral("心跳吧"),
                                  {QStringLiteral("歌手A")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(!score.titleViaGlossVariant);
        QCOMPARE(score.title, 2.0 / 7.0);
        QVERIFY(!isAcceptableMatch({candidate, score}));
        QCOMPARE(candidateRejectionReason({candidate, score}), QStringLiteral("title-threshold"));
    }

    void glossVariantDurationGateBoundaryIsInclusiveOf2000ms()
    {
        // The gate's window is scoreCandidate's own duration breakpoint
        // (decision 12), boundary included.
        const TrackQuery query{QStringLiteral("Song (Alt Title)"),
                               {QStringLiteral("Artist")}, QString(), 200000};
        const Candidate atBoundary{QStringLiteral("at-boundary"), QStringLiteral("Song"),
                                  {QStringLiteral("Artist")}, QString(), 202000};
        const Candidate overBoundary{QStringLiteral("over-boundary"), QStringLiteral("Song"),
                                     {QStringLiteral("Artist")}, QString(), 202001};

        const auto atScore = scoreCandidate(query, atBoundary);
        QVERIFY(atScore.titleViaGlossVariant);
        QCOMPARE(atScore.durationDifferenceMs, qint64(2000));
        QVERIFY(isAcceptableMatch({atBoundary, atScore}));

        const auto overScore = scoreCandidate(query, overBoundary);
        QVERIFY(overScore.titleViaGlossVariant);
        QCOMPARE(overScore.durationDifferenceMs, qint64(2001));
        QVERIFY(!isAcceptableMatch({overBoundary, overScore}));
        QCOMPARE(candidateRejectionReason({overBoundary, overScore}), QStringLiteral("gloss-duration-threshold"));
    }

    void glossVariantDurationGateRejectsWhenEitherSideDurationIsUnknown()
    {
        // An unknown duration cannot pass this gate: erring toward rejection
        // only costs a not-found (DESIGN.md decision 45). It has its own reason,
        // because unlike a known duration outside the window it is actionable. A
        // missing candidate length is what a local .lrc with no [length:] tag
        // gives; a missing query length hits the same path.
        const TrackQuery queryWithDuration{QStringLiteral("Song (Alt Title)"),
                                           {QStringLiteral("Artist")}, QString(), 200000};
        const Candidate candidateNoDuration{QStringLiteral("no-duration"), QStringLiteral("Song"),
                                            {QStringLiteral("Artist")}, QString(), 0};
        const auto candidateSideScore = scoreCandidate(queryWithDuration, candidateNoDuration);
        QVERIFY(candidateSideScore.titleViaGlossVariant);
        QVERIFY(!candidateSideScore.durationComparable);
        QVERIFY(!isAcceptableMatch({candidateNoDuration, candidateSideScore}));
        QCOMPARE(candidateRejectionReason({candidateNoDuration, candidateSideScore}),
                 QStringLiteral("gloss-duration-unknown"));

        const TrackQuery queryNoDuration{QStringLiteral("Song (Alt Title)"),
                                         {QStringLiteral("Artist")}, QString(), 0};
        const Candidate candidateWithDuration{QStringLiteral("with-duration"), QStringLiteral("Song"),
                                              {QStringLiteral("Artist")}, QString(), 200000};
        const auto querySideScore = scoreCandidate(queryNoDuration, candidateWithDuration);
        QVERIFY(querySideScore.titleViaGlossVariant);
        QVERIFY(!querySideScore.durationComparable);
        QVERIFY(!isAcceptableMatch({candidateWithDuration, querySideScore}));
        QCOMPARE(candidateRejectionReason({candidateWithDuration, querySideScore}),
                 QStringLiteral("gloss-duration-unknown"));
    }

    void dedupeGuardTreatsSameSongUnderDifferentIdsAsOne()
    {
        // netease commonly lists the same song under several track ids
        // (decision 45); the fallback's uniqueness check must dedupe by
        // (title, artists) before counting, or a genuine match gets rejected
        // as ambiguous against itself.
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const QList<Candidate> candidates{
            {QStringLiteral("1472480890"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("1472480891"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("2042879549"), QStringLiteral("Gunjou (Originally Performed by YOASOBI)"),
             {QStringLiteral("Backing Business")}, QString(), 249324}};
        const auto ranked = rankCandidates(query, candidates);
        // Rank-1 is the backing track, not either 群青 row, for the reason given
        // in romanizedTitleRescuedByLocalizedFallback. It must stay
        // unacceptable, or the dedupe fallback below would not run at all.
        QVERIFY(!isAcceptableMatch(ranked.first()));
        const auto chosen = chooseMatch(ranked, true);
        QVERIFY(chosen.has_value());
        QVERIFY(chosen->candidate.trackId == QStringLiteral("1472480890")
                || chosen->candidate.trackId == QStringLiteral("1472480891"));
    }

    void genuineAmbiguityIsRejected()
    {
        // Same artist, two genuinely different songs both inside the
        // fallback's duration window (DESIGN.md decision 45) -- this must stay
        // rejected, not just deduped away.
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const QList<Candidate> candidates{
            {QStringLiteral("A1"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("B1"), QStringLiteral("怪物"), {QStringLiteral("YOASOBI")}, QString(), 248500},
            {QStringLiteral("C1"), QStringLiteral("Filler"), {QStringLiteral("Nobody")}, QString(), 100000}};
        const auto ranked = rankCandidates(query, candidates);
        QVERIFY(!isAcceptableMatch(ranked.first()));
        QVERIFY(!chooseMatch(ranked, true).has_value());
    }

    void unfilteredNeighborCannotImpersonateAFilteredOutRealSong()
    {
        // The real song's duration falls outside the fallback's window, while a
        // different song by the same artist is closer: "unique" among survivors
        // doesn't mean "unique among candidates", and with a wider window the
        // wrong song would pass every fallback check (artists, duration, pool
        // size, uniqueness). The narrow window (DESIGN.md decision 45) filters
        // both out, so chooseMatch must return nullopt rather than confidently
        // pick the wrong one.
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 200000};
        const QList<Candidate> candidates{
            {QStringLiteral("real"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 210500},
            {QStringLiteral("wrong"), QStringLiteral("アイドル"), {QStringLiteral("YOASOBI")}, QString(), 201000},
            {QStringLiteral("filler"), QStringLiteral("Filler"), {QStringLiteral("Nobody")}, QString(), 100000}};
        const auto ranked = rankCandidates(query, candidates);
        QVERIFY(!isAcceptableMatch(ranked.first()));
        QVERIFY(!chooseMatch(ranked, true).has_value());
    }

    void dedupeKeyUsesNormalizedTitleAndArtists()
    {
        // Decision 45's dedupe key must be built from normalized fields: rows
        // for the same song that merely differ in case or whitespace, both
        // realistic netease noise, must merge into one group and not be rejected
        // as a false ambiguity.
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const QList<Candidate> candidates{
            {QStringLiteral("1"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("2"), QStringLiteral(" 群青 "), {QStringLiteral("yoasobi")}, QString(), 248444},
            {QStringLiteral("3"), QStringLiteral("Filler"), {QStringLiteral("Nobody")}, QString(), 100000}};
        const auto ranked = rankCandidates(query, candidates);
        QVERIFY(!isAcceptableMatch(ranked.first()));
        const auto chosen = chooseMatch(ranked, true);
        QVERIFY(chosen.has_value());
        QVERIFY(chosen->candidate.trackId == QStringLiteral("1") || chosen->candidate.trackId == QStringLiteral("2"));
    }

    void fallbackRequiresPlatformFlag()
    {
        // Same romanized-title input as romanizedTitleRescuedByLocalizedFallback,
        // but without the fallback, which Resolver only allows for the apple
        // platform -- must come back empty.
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const QList<Candidate> candidates{
            {QStringLiteral("1875383422"), QStringLiteral("Gunjou (Yoasobi)"), {QStringLiteral("Vangakuz")}, QString(), 243941},
            {QStringLiteral("1472480890"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("3323596738"), QStringLiteral("GUNJOU (Cover)"), {QStringLiteral("Omnixor")}, QString(), 262153}};
        const auto ranked = rankCandidates(query, candidates);
        QVERIFY(!chooseMatch(ranked, false).has_value());
    }

    void diagnosticReflectsActualNonAppleDecision()
    {
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const QList<Candidate> candidates{
            {QStringLiteral("1875383422"), QStringLiteral("Gunjou (Yoasobi)"), {QStringLiteral("Vangakuz")}, QString(), 243941},
            {QStringLiteral("1472480890"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("3323596738"), QStringLiteral("GUNJOU (Cover)"), {QStringLiteral("Omnixor")}, QString(), 262153}};

        const QString actual = explainMatch(query, candidates, false, true);
        QVERIFY(actual.contains(QStringLiteral("selected: none\n")));
        QVERIFY(actual.contains(QStringLiteral("would-select-with-fallback: 1472480890\n")));

        const QString platformUnknown = explainMatch(query, candidates, true, false);
        QVERIFY(!platformUnknown.contains(QStringLiteral("\nselected:")));
        QVERIFY(platformUnknown.contains(QStringLiteral("would-select-with-fallback: 1472480890\n")));
    }

    void poolGateRejectsTooFewCandidates()
    {
        // Only two candidates in the pool -- "unique" would be free even
        // though both otherwise clear the survivor bar (decision 45's pool >= 3 gate).
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const QList<Candidate> candidates{
            {QStringLiteral("1472480890"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("1803908863"), QStringLiteral("怪物"), {QStringLiteral("YOASOBI")}, QString(), 206000}};
        const auto ranked = rankCandidates(query, candidates);
        QVERIFY(!isAcceptableMatch(ranked.first()));
        QVERIFY(!chooseMatch(ranked, true).has_value());
    }

    void missingDurationCannotPassTheDurationGate()
    {
        // scoreCandidate sets durationDifferenceMs to 0 whenever either side
        // is missing a length; without checking durationComparable a
        // candidate that has no known length at all would sail through the
        // fallback's duration gate for free.
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const QList<Candidate> candidates{
            {QStringLiteral("Z1"), QStringLiteral("怪物"), {QStringLiteral("YOASOBI")}, QString(), 0},
            {QStringLiteral("Z2"), QStringLiteral("Filler"), {QStringLiteral("Nobody")}, QString(), 100000},
            {QStringLiteral("Z3"), QStringLiteral("Filler2"), {QStringLiteral("Nobody2")}, QString(), 100000}};
        const auto ranked = rankCandidates(query, candidates);
        QVERIFY(!isAcceptableMatch(ranked.first()));
        QVERIFY(!chooseMatch(ranked, true).has_value());
    }

    void aliasArtistGateBlocksWrongArtistCover()
    {
        // Decision 45: netease propagates alternate titles onto covers and
        // remixes, so a wrong-artist cover can reach an exact title and clear
        // both isAcceptableMatch thresholds. Real data: the remix carries the
        // same transNames as the original.
        const TrackQuery query{QStringLiteral("偶像"), {QStringLiteral("YOASOBI")}, QString(), 213234};
        const Candidate candidate{QStringLiteral("2048049634"), QStringLiteral("YOASOBI - アイドル（YunFuCola remix）"),
                                  {QStringLiteral("YunFu")}, QString(), 213241, {QStringLiteral("偶像")}};
        const auto score = scoreCandidate(query, candidate);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.titleViaAlternate);
        QVERIFY(score.artists < 0.5);
        QVERIFY(isAcceptableMatch({candidate, score}));
        // isAcceptableMatch alone would accept this; chooseMatch's decision 45 gate
        // on its return points must reject it regardless of the fallback flag.
        const QList<RankedCandidate> ranked{{candidate, score}};
        QVERIFY(!chooseMatch(ranked, false).has_value());
    }

    void aliasArtistGateDoesNotRejectTheRealSong()
    {
        // Same alternate-title mechanism, but the real song: artists=1.0
        // must still be accepted through the decision 45 gate.
        const TrackQuery query{QStringLiteral("偶像"), {QStringLiteral("YOASOBI")}, QString(), 213234};
        const Candidate candidate{QStringLiteral("2034742057"), QStringLiteral("アイドル"),
                                  {QStringLiteral("YOASOBI")}, QString(), 213233, {QStringLiteral("偶像")}};
        const auto score = scoreCandidate(query, candidate);
        QVERIFY(score.titleViaAlternate);
        QCOMPARE(score.artists, 1.0);
        const QList<RankedCandidate> ranked{{candidate, score}};
        const auto chosen = chooseMatch(ranked, false);
        QVERIFY(chosen.has_value());
        QCOMPARE(chosen->candidate.trackId, QStringLiteral("2034742057"));
    }

    void defaultPolicyChooseMatchSkipsADisqualifiedTopRankToTheNextAcceptable()
    {
        // A gate disqualifies a candidate; it does not mean "lower quality", so
        // the acceptable one further down must still be found. "top" fails the
        // alias gate (wrong artist via an alternate title) but ranks first on
        // its exact album and duration; "second" is the real song with a looser
        // duration.
        const TrackQuery query{QStringLiteral("Song"), {QStringLiteral("Real Artist")},
                               QStringLiteral("Album"), 200000};
        const Candidate top{QStringLiteral("wrong-artist-cover"), QStringLiteral("Other Title"),
                            {QStringLiteral("Nobody")}, QStringLiteral("Album"), 200000,
                            {QStringLiteral("Song")}};
        const Candidate second{QStringLiteral("real-song"), QStringLiteral("Song"),
                               {QStringLiteral("Real Artist")}, QString(), 210000};

        const auto ranked = rankCandidates(query, {top, second});

        QCOMPARE(ranked.first().candidate.trackId, QStringLiteral("wrong-artist-cover"));
        QVERIFY(isAcceptableMatch(ranked.first()));
        // passesAliasArtistGate's own condition (decision 45), spelled out since
        // the gate itself isn't exported.
        QVERIFY(ranked.first().score.titleViaAlternate);
        QVERIFY(ranked.first().score.artists < 0.5);
        QVERIFY(isAcceptableMatch(ranked.last()));

        const auto chosen = chooseMatch(ranked, false);
        QVERIFY(chosen.has_value());
        QCOMPARE(chosen->candidate.trackId, QStringLiteral("real-song"));
    }

    void defaultPolicyStopsAtATopRankThatFailsThresholdsEvenWithNoGatesInvolved()
    {
        // The counterpart: no gate is involved. Ranking is by total, so the
        // top-ranked candidate can still fail the title-threshold on its own.
        // That must not be treated like a gate disqualification, or "not-found"
        // turns into a same-artist neighbor with a far-off duration, the wrong
        // lyrics decision 45 exists to prevent. "top" has a weak title but a
        // perfect artist, album and duration; "second" has an exact title, no
        // album and a large enough duration gap to rank below it.
        const TrackQuery query{QStringLiteral("AAAABBBB"), {QStringLiteral("Artist")},
                               QStringLiteral("Album"), 200000};
        const Candidate topLowTitle{QStringLiteral("top-lowtitle"), QStringLiteral("AAAA"),
                                    {QStringLiteral("Artist")}, QStringLiteral("Album"), 200000};
        const Candidate secondOk{QStringLiteral("second-ok"), QStringLiteral("AAAABBBB"),
                                 {QStringLiteral("Artist")}, QString(), 220000};

        const auto ranked = rankCandidates(query, {topLowTitle, secondOk});

        QCOMPARE(ranked.first().candidate.trackId, QStringLiteral("top-lowtitle"));
        QCOMPARE(ranked.first().score.title, 0.5);
        QCOMPARE(ranked.first().score.total, 0.75);
        QVERIFY(!isAcceptableMatch(ranked.first()));
        // Neither gate disqualifies "top"; only the plain threshold does.
        QVERIFY(!ranked.first().score.titleViaAlternate);
        QVERIFY(!ranked.first().score.titleViaGlossVariant);
        QVERIFY(isAcceptableMatch(ranked.last()));

        QVERIFY(!chooseMatch(ranked, false).has_value());
    }

    void considerTitlePrefersNonGlossVariantOnATie()
    {
        // The primary title, visited first, matches only via the gloss-stripped
        // variant, while an alternateTitle equals the unmodified query. The tie
        // must go to the plain path: passesGlossVariantGate's premise is "this
        // match only holds because a bracket got stripped", which is not true
        // once an equally good plain path exists.
        const TrackQuery query{QStringLiteral("Song (Alt Title)"), {QStringLiteral("Artist")}, QString(), 0};
        const Candidate candidate{QStringLiteral("id"), QStringLiteral("Song"),
                                  {QStringLiteral("Artist")}, QString(), 0,
                                  {QStringLiteral("Song (Alt Title)")}};

        const auto score = scoreCandidate(query, candidate);

        QCOMPARE(score.title, 1.0);
        QVERIFY(!score.titleViaGlossVariant);
        QVERIFY(score.titleViaAlternate);
    }

    void preserveVersionsRanksEveryNormalCandidateBeforeOneSidedCandidates()
    {
        const TrackQuery query{QStringLiteral("Example Song (Live)"),
                               {QStringLiteral("Singer")}, QStringLiteral("Album"), 0};
        const QList<Candidate> candidates{
            {QStringLiteral("studio"), QStringLiteral("Example Song"),
             {QStringLiteral("Singer")}, QStringLiteral("Album"), 0},
            {QStringLiteral("live"), QStringLiteral("Example Song - Live"),
             {QStringLiteral("Singer")}, QStringLiteral("Other Album"), 0}};

        const auto ranked = rankCandidates(query, candidates,
                                           MatchPolicy::PreserveVersions);

        QCOMPARE(ranked.first().candidate.trackId, QStringLiteral("live"));
        QCOMPARE(ranked.first().score.versionTier, VersionTier::Normal);
        QCOMPARE(ranked.last().score.versionTier, VersionTier::OneSided);
        const auto chosen = chooseMatch(ranked, false);
        QVERIFY(chosen.has_value());
        QCOMPARE(chosen->candidate.trackId, QStringLiteral("live"));
    }

    void preserveVersionsAllowsOneSidedOnlyWhenNoNormalMatchExists()
    {
        const TrackQuery query{QStringLiteral("Example Song"),
                               {QStringLiteral("Singer")}, QString(), 0};
        const QList<Candidate> candidates{
            {QStringLiteral("live"), QStringLiteral("Example Song (Live)"),
             {QStringLiteral("Singer")}, QString(), 0}};

        const auto ranked = rankCandidates(query, candidates,
                                           MatchPolicy::PreserveVersions);

        QCOMPARE(ranked.first().score.versionTier, VersionTier::OneSided);
        QVERIFY(isAcceptableMatch(ranked.first()));
        const auto chosen = chooseMatch(ranked, false);
        QVERIFY(chosen.has_value());
        QCOMPARE(chosen->candidate.trackId, QStringLiteral("live"));
    }

    void preserveVersionsRejectsConflictingVersionMarkers()
    {
        const TrackQuery query{QStringLiteral("Example Song (Live)"),
                               {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidate{QStringLiteral("remix"),
                                  QStringLiteral("Example Song (Remix)"),
                                  {QStringLiteral("Singer")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate,
                                          MatchPolicy::PreserveVersions);

        QCOMPARE(score.versionTier, VersionTier::Conflict);
        QCOMPARE(score.rejectionReason, QStringLiteral("version-conflict"));
        QVERIFY(!isAcceptableMatch({candidate, score}));
        QVERIFY(!chooseMatch({{candidate, score}}, false).has_value());
        const auto explanation = explainMatch(query, {candidate}, false, true,
                                              MatchPolicy::PreserveVersions);
        QVERIFY(explanation.contains(QStringLiteral("versionTier=conflict")));
        QVERIFY(explanation.contains(QStringLiteral("rejected=version-conflict")));
        QVERIFY(explanation.contains(QStringLiteral("selected: none")));
    }

    void localizedFallbackCannotSelectAConflictingVersion()
    {
        const TrackQuery query{QStringLiteral("Gunjou (Live)"),
                               {QStringLiteral("YOASOBI")}, QString(), 248444};
        const QList<Candidate> candidates{
            {QStringLiteral("conflict"), QStringLiteral("群青 (Remix)"),
             {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("filler-1"), QStringLiteral("Unrelated One"),
             {QStringLiteral("Nobody")}, QString(), 100000},
            {QStringLiteral("filler-2"), QStringLiteral("Unrelated Two"),
             {QStringLiteral("Somebody")}, QString(), 300000}};

        const auto ranked = rankCandidates(query, candidates,
                                           MatchPolicy::PreserveVersions);
        const auto conflict = std::find_if(ranked.cbegin(), ranked.cend(), [](const auto &item) {
            return item.candidate.trackId == QStringLiteral("conflict");
        });
        QVERIFY(conflict != ranked.cend());
        QCOMPARE(conflict->score.versionTier, VersionTier::Conflict);
        QVERIFY(!chooseMatch(ranked, true).has_value());
    }

    void unversionedAliasCannotWashOutExplicitVersionConflict()
    {
        const TrackQuery query{QStringLiteral("Example Song (Remix)"),
                               {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidate{QStringLiteral("live"),
                                  QStringLiteral("Example Song (Live)"),
                                  {QStringLiteral("Singer")}, QString(), 0,
                                  {QStringLiteral("Example Song")}};

        const auto score = scoreCandidate(query, candidate,
                                          MatchPolicy::PreserveVersions);

        QCOMPARE(score.versionTier, VersionTier::Conflict);
        QCOMPARE(score.rejectionReason, QStringLiteral("version-conflict"));
        QVERIFY(!chooseMatch({{candidate, score}}, false).has_value());
    }

    void differentRemasterYearsAreConflictingVersions()
    {
        const TrackQuery query{QStringLiteral("Example Song (2020 Remaster)"),
                               {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidate{QStringLiteral("2021"),
                                  QStringLiteral("Example Song (2021 Remastered)"),
                                  {QStringLiteral("Singer")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate,
                                          MatchPolicy::PreserveVersions);

        QCOMPARE(score.versionTier, VersionTier::Conflict);
        QVERIFY(!isAcceptableMatch({candidate, score}));
    }

    void differentNamedEditionsAreConflictingVersions()
    {
        const TrackQuery query{QStringLiteral("Example Song (Deluxe Edition)"),
                               {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidate{QStringLiteral("special"),
                                  QStringLiteral("Example Song (Special Edition)"),
                                  {QStringLiteral("Singer")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate,
                                          MatchPolicy::PreserveVersions);

        QCOMPARE(score.versionTier, VersionTier::Conflict);
        QVERIFY(!chooseMatch({{candidate, score}}, false).has_value());
    }

    void differentAnniversaryOrdinalsAreConflictingVersions()
    {
        const TrackQuery query{QStringLiteral("Example Song (20th Anniversary Edition)"),
                               {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidate{QStringLiteral("25th"),
                                  QStringLiteral("Example Song (25th Anniversary Edition)"),
                                  {QStringLiteral("Singer")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate,
                                          MatchPolicy::PreserveVersions);

        QCOMPARE(score.versionTier, VersionTier::Conflict);
        QVERIFY(!chooseMatch({{candidate, score}}, true).has_value());
    }

    void multilingualTitlesForTheSameAnniversaryOrdinalRemainCompatible()
    {
        const TrackQuery query{QStringLiteral("Example Song (20th Anniversary Edition)"),
                               {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidate{QStringLiteral("20th-localized"),
                                  QStringLiteral("Example Song (20周年記念版)"),
                                  {QStringLiteral("Singer")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate,
                                          MatchPolicy::PreserveVersions);

        QCOMPARE(score.versionTier, VersionTier::Normal);
    }

    void multilingualTitlesForTheSameVersionRemainCompatible()
    {
        const TrackQuery query{QStringLiteral("Example Song (2020 Remaster)"),
                               {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidate{QStringLiteral("localized"),
                                  QStringLiteral("別名 (2020年重制)"),
                                  {QStringLiteral("Singer")}, QString(), 0,
                                  {QStringLiteral("Example Song (2020年リマスター)")}};

        const auto score = scoreCandidate(query, candidate,
                                          MatchPolicy::PreserveVersions);

        QCOMPARE(score.versionTier, VersionTier::Normal);
        QVERIFY(score.titleViaAlternate);
        QVERIFY(isAcceptableMatch({candidate, score}));
    }

    void explainIncludesThresholdRejectionReason()
    {
        const TrackQuery query{QStringLiteral("Expected Song"),
                               {QStringLiteral("Expected Artist")}, {}, 0};
        const Candidate candidate{QStringLiteral("other"),
                                  QStringLiteral("Unrelated"),
                                  {QStringLiteral("Someone Else")}, {}, 0};

        const QString explanation = explainMatch(query, {candidate}, false, true);

        QVERIFY(explanation.contains(QStringLiteral("versionTier=normal")));
        QVERIFY(explanation.contains(QStringLiteral("rejected=title-threshold")));
        QVERIFY(explanation.contains(QStringLiteral("selected: none")));
    }

    void explainListsEveryQueryTitleVariantActuallyScored()
    {
        // The diagnostic must list every query-side title variant that was
        // scored (see queryTitleVariants), not just cleanTitle's output. Both
        // lengths are unknown on purpose: the rejection reason and the
        // --length-ms hint must show up too.
        const TrackQuery query{QStringLiteral("青さは止んだ (青春已逝)"),
                               {QStringLiteral("ナナツカゼ")}, QString(), 0};
        const Candidate candidate{QStringLiteral("3363002263"), QStringLiteral("青さは止んだ"),
                                  {QStringLiteral("ナナツカゼ")}, QString(), 0};

        const QString explanation = explainMatch(query, {candidate}, false, true);

        QVERIFY(explanation.contains(QStringLiteral("title variants: 青さは止んだ (青春已逝) | 青さは止んだ")));
        QVERIFY(!explanation.contains(QStringLiteral("clean title:")));
        QVERIFY(explanation.contains(QStringLiteral("query length: unknown")));
        QVERIFY(explanation.contains(QStringLiteral("rejected=gloss-duration-unknown")));
        QVERIFY(explanation.contains(QStringLiteral("note:")));
        QVERIFY(explanation.contains(QStringLiteral("--length-ms")));
    }

    void preserveVersionsUsesAliasesWithoutStrippingTheirSuffixes()
    {
        const TrackQuery query{QStringLiteral("Example Song (Acoustic)"),
                               {QStringLiteral("Singer")}, QString(), 0};
        const Candidate candidate{QStringLiteral("alias"),
                                  QStringLiteral("别名"),
                                  {QStringLiteral("Singer")}, QString(), 0,
                                  {QStringLiteral("Example Song (Acoustic)")}};

        const auto score = scoreCandidate(query, candidate,
                                          MatchPolicy::PreserveVersions);

        QCOMPARE(score.versionTier, VersionTier::Normal);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.titleViaAlternate);
    }

    // candidateRejectionReason mirrors explainMatch's per-candidate listing
    // classification (used by Resolver's "search ... rejected=" log field);
    // these fixtures drive it directly through ScoreBreakdown rather than a
    // full search so each threshold is isolated.
    void rejectionReasonReportsVersionConflictFromScore()
    {
        RankedCandidate candidate;
        candidate.score.rejectionReason = QStringLiteral("version-conflict");
        candidate.score.title = 0.9;
        candidate.score.total = 0.9;
        QCOMPARE(candidateRejectionReason(candidate), QStringLiteral("version-conflict"));
    }

    void rejectionReasonReportsTitleThreshold()
    {
        RankedCandidate candidate;
        candidate.score.title = 0.3;
        candidate.score.total = 0.9;
        QCOMPARE(candidateRejectionReason(candidate), QStringLiteral("title-threshold"));
    }

    void rejectionReasonReportsTotalThreshold()
    {
        RankedCandidate candidate;
        candidate.score.title = 0.6;
        candidate.score.total = 0.3;
        QCOMPARE(candidateRejectionReason(candidate), QStringLiteral("total-threshold"));
    }

    void rejectionReasonReportsAliasArtistThreshold()
    {
        RankedCandidate candidate;
        candidate.score.title = 0.6;
        candidate.score.total = 0.6;
        candidate.score.titleViaAlternate = true;
        candidate.score.artists = 0.1;
        QCOMPARE(candidateRejectionReason(candidate), QStringLiteral("alias-artist-threshold"));
    }

    void rejectionReasonIsEmptyForAnAcceptableCandidate()
    {
        RankedCandidate candidate;
        candidate.score.title = 0.9;
        candidate.score.total = 0.9;
        candidate.score.artists = 1.0;
        QVERIFY(candidateRejectionReason(candidate).isEmpty());
    }

    // The player concatenates an artist name onto the title field; the titles
    // and artists come from a real report. Driven through
    // rankCandidates/chooseMatch/explainMatch, the path a resolver takes, not
    // scoreCandidate alone.
    void artistAppendedToTitleIsStrippedAndAccepted()
    {
        const TrackQuery query{QStringLiteral("浴火者 被遗忘者的哀伤"), {QStringLiteral("北山薇")}, QString(), 200000};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("浴火者"),
                                  {QStringLiteral("被遗忘者的哀伤"), QStringLiteral("北山薇")}, QString(), 200500};

        const auto score = scoreCandidate(query, candidate);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.titleViaArtistStrip);
        QVERIFY(!score.titleViaGlossVariant);
        QCOMPARE(score.artists, 1.0);

        const auto ranked = rankCandidates(query, {candidate});
        QVERIFY(isAcceptableMatch(ranked.first()));
        const auto chosen = chooseMatch(ranked, false);
        QVERIFY(chosen.has_value());
        QCOMPARE(chosen->candidate.trackId, QStringLiteral("real"));

        const QString explanation = explainMatch(query, {candidate}, false, true);
        QVERIFY(explanation.contains(QStringLiteral("titleVia=artist-strip")));
        QVERIFY(explanation.contains(QStringLiteral("selected: real")));
    }

    void artistAppendedToTitleRejectedWhenDurationUnknown()
    {
        // Same pair, but neither side has a known length. A candidate that only
        // matches through this strip needs independent duration evidence, so it
        // must not pass.
        const TrackQuery query{QStringLiteral("浴火者 被遗忘者的哀伤"), {QStringLiteral("北山薇")}, QString(), 0};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("浴火者"),
                                  {QStringLiteral("被遗忘者的哀伤"), QStringLiteral("北山薇")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);
        QVERIFY(score.titleViaArtistStrip);
        QVERIFY(!score.durationComparable);
        const RankedCandidate ranked{candidate, score};
        QVERIFY(!isAcceptableMatch(ranked));
        QCOMPARE(candidateRejectionReason(ranked), QStringLiteral("artist-strip-duration-unknown"));

        const QString explanation = explainMatch(query, {candidate}, false, true);
        QVERIFY(explanation.contains(QStringLiteral("rejected=artist-strip-duration-unknown")));
        QVERIFY(explanation.contains(QStringLiteral("selected: none")));
        QVERIFY(explanation.contains(QStringLiteral("--length-ms")));
    }

    void artistAppendedToTitleRejectedWhenDurationTooDifferent()
    {
        const TrackQuery query{QStringLiteral("浴火者 被遗忘者的哀伤"), {QStringLiteral("北山薇")}, QString(), 200000};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("浴火者"),
                                  {QStringLiteral("被遗忘者的哀伤"), QStringLiteral("北山薇")}, QString(), 100000};

        const auto score = scoreCandidate(query, candidate);
        QVERIFY(score.titleViaArtistStrip);
        QVERIFY(score.durationComparable);
        QVERIFY(score.durationDifferenceMs > 2000);
        const RankedCandidate ranked{candidate, score};
        QVERIFY(!isAcceptableMatch(ranked));
        QCOMPARE(candidateRejectionReason(ranked), QStringLiteral("artist-strip-duration-threshold"));
    }

    void artistAppendedToTitleGateBoundaryIsInclusiveOf2000ms()
    {
        const TrackQuery query{QStringLiteral("Song Artist Name"), {QStringLiteral("Someone Else")}, QString(), 200000};
        const Candidate atBoundary{QStringLiteral("at-boundary"), QStringLiteral("Song"),
                                   {QStringLiteral("Artist Name")}, QString(), 202000};
        const Candidate overBoundary{QStringLiteral("over-boundary"), QStringLiteral("Song"),
                                     {QStringLiteral("Artist Name")}, QString(), 202001};

        const auto atScore = scoreCandidate(query, atBoundary);
        QVERIFY(atScore.titleViaArtistStrip);
        QVERIFY(isAcceptableMatch({atBoundary, atScore}));

        const auto overScore = scoreCandidate(query, overBoundary);
        QVERIFY(overScore.titleViaArtistStrip);
        QVERIFY(!isAcceptableMatch({overBoundary, overScore}));
        QCOMPARE(candidateRejectionReason({overBoundary, overScore}), QStringLiteral("artist-strip-duration-threshold"));
    }

    void artistStripCounterexampleSameArtistUnrelatedTitleNotAccepted()
    {
        // The artist matches, but the candidate's own title has nothing to do
        // with the query once the tail is stripped -- "Intro" is exactly the
        // short, common track name decisions 65 and 66 both worry about.
        const TrackQuery query{QStringLiteral("浴火者 被遗忘者的哀伤"), {QStringLiteral("北山薇")}, QString(), 200000};
        const Candidate candidate{QStringLiteral("wrong"), QStringLiteral("Intro"),
                                  {QStringLiteral("被遗忘者的哀伤"), QStringLiteral("北山薇")}, QString(), 200000};

        const auto score = scoreCandidate(query, candidate);
        QVERIFY(!score.titleViaArtistStrip);
        QVERIFY(score.title < 0.55);
        QVERIFY(!isAcceptableMatch({candidate, score}));
    }

    void artistStripCounterexamplePartialArtistOverlapNotAccepted()
    {
        // The trailing token "浴火" only partially overlaps the candidate's
        // artist "浴火者乐队"; the strip requires a full match after
        // normalizeSearchText, not containment.
        const TrackQuery query{QStringLiteral("Song 浴火"), {QStringLiteral("Someone")}, QString(), 0};
        const Candidate candidate{QStringLiteral("wrong"), QStringLiteral("Song"),
                                  {QStringLiteral("浴火者乐队")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);
        QVERIFY(!score.titleViaArtistStrip);
    }

    void artistStripHandlesAMultiTokenTrailingArtistName()
    {
        const TrackQuery query{QStringLiteral("Song Full Artist Name"), {QStringLiteral("Someone Else")}, QString(), 0};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("Song"),
                                  {QStringLiteral("Full Artist Name")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.titleViaArtistStrip);
    }

    void artistStripDiscardsAnEmptyRemainder()
    {
        // The query title is nothing but the artist name itself: stripping it
        // would leave an empty title, so the variant must be discarded.
        const TrackQuery query{QStringLiteral("被遗忘者的哀伤"), {QStringLiteral("北山薇")}, QString(), 0};
        const Candidate candidate{QStringLiteral("wrong"), QStringLiteral("浴火者"),
                                  {QStringLiteral("被遗忘者的哀伤"), QStringLiteral("北山薇")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);
        QVERIFY(!score.titleViaArtistStrip);
    }

    void artistStripDoesNotTriggerWhenQueryTitleAlreadyEqualsCandidateTitle()
    {
        // The query's trailing token names one of the candidate's artists, but
        // the plain title already matches outright, so the strip must not win.
        // The exact-match-only restriction alone ensures that here;
        // artistStripTieBreakPrefersThePlainMatchOverAnEquallyGoodStrip covers
        // the tie-break.
        const TrackQuery query{QStringLiteral("信 张三"), {QStringLiteral("张三")}, QString(), 0};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("信 张三"),
                                  {QStringLiteral("张三")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);
        QCOMPARE(score.title, 1.0);
        QVERIFY(!score.titleViaArtistStrip);
    }

    void artistStripTieBreakPrefersThePlainMatchOverAnEquallyGoodStrip()
    {
        // Mirrors considerTitlePrefersNonGlossVariantOnATie: the primary title
        // matches only via the artist strip, an alternateTitle equals the
        // unmodified query, and the tie must go to the plain path.
        const TrackQuery query{QStringLiteral("Song Artist Name"), {QStringLiteral("Artist Name")}, QString(), 0};
        const Candidate candidate{QStringLiteral("id"), QStringLiteral("Song"),
                                  {QStringLiteral("Artist Name")}, QString(), 0,
                                  {QStringLiteral("Song Artist Name")}};

        const auto score = scoreCandidate(query, candidate);

        QCOMPARE(score.title, 1.0);
        QVERIFY(!score.titleViaArtistStrip);
        QVERIFY(score.titleViaAlternate);
    }

    void chooseMatchSkipsArtistStripGateFailureToTheNextAcceptableCandidate()
    {
        // Mirrors
        // defaultPolicyChooseMatchSkipsADisqualifiedTopRankToTheNextAcceptable
        // for this gate: "top" wins only via the artist strip and has no known
        // duration, so passesArtistStripGate rejects it, but its artist and
        // album rank it above "second", the real song with no album and a looser
        // duration.
        const TrackQuery query{QStringLiteral("Song Artist Name"), {QStringLiteral("Real Artist")},
                               QStringLiteral("Album"), 200000};
        const Candidate top{QStringLiteral("top-unknown-duration"), QStringLiteral("Song"),
                            {QStringLiteral("Real Artist"), QStringLiteral("Artist Name")},
                            QStringLiteral("Album"), 0};
        const Candidate second{QStringLiteral("second-ok"), QStringLiteral("Song Artist Name"),
                               {QStringLiteral("Real Artist")}, QString(), 210000};

        const auto ranked = rankCandidates(query, {top, second});

        QCOMPARE(ranked.first().candidate.trackId, QStringLiteral("top-unknown-duration"));
        QVERIFY(ranked.first().score.titleViaArtistStrip);
        QVERIFY(!ranked.first().score.durationComparable);
        QCOMPARE(ranked.first().score.total, 0.9);
        QVERIFY(!isAcceptableMatch(ranked.first()));
        QVERIFY(isAcceptableMatch(ranked.last()));

        const auto chosen = chooseMatch(ranked, false);
        QVERIFY(chosen.has_value());
        QCOMPARE(chosen->candidate.trackId, QStringLiteral("second-ok"));
    }

    // Decision 66: the duration gates must bind only when a stripped variant is
    // the reason a candidate cleared the acceptance bars *at all*, not merely
    // the reason it scored highest. The tests below cover both halves for each
    // strip kind: a plain match that already clears both bars bypasses the gate,
    // an insufficient one does not.

    void nonStrippedGlossVariantAlreadyAcceptableBypassesTheDurationGate()
    {
        const TrackQuery query{QStringLiteral("Bohemian Rhapsody (Queen)"), {QStringLiteral("Queen")}, QString(), 0};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("Bohemian Rhapsody"),
                                  {QStringLiteral("Queen")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaGlossVariant);
        QCOMPARE(score.title, 1.0);
        QCOMPARE(score.titleWithoutStrip, 17.0 / 23.0);
        QVERIFY(!score.durationComparable);
        QVERIFY(isAcceptableMatch({candidate, score}));
    }

    void nonStrippedArtistStripVariantAlreadyAcceptableBypassesTheDurationGate()
    {
        // Same shape with no bracket, so the win comes through
        // titleViaArtistStrip instead.
        const TrackQuery query{QStringLiteral("Bohemian Rhapsody Queen"), {QStringLiteral("Queen")}, QString(), 0};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("Bohemian Rhapsody"),
                                  {QStringLiteral("Queen")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaArtistStrip);
        QCOMPARE(score.title, 1.0);
        QCOMPARE(score.titleWithoutStrip, 17.0 / 23.0);
        QVERIFY(!score.durationComparable);
        QVERIFY(isAcceptableMatch({candidate, score}));
    }

    // The pair above has both durations unknown, which cannot tell the `&&` in
    // score.durationComparable apart from `||` or from a check of one side only.
    // These two set exactly one side each. They also catch a hatch narrowed to
    // "both sides unknown", which would break the main path: AMLL never supplies
    // a candidate duration while MPRIS almost always supplies the query's, so one
    // known side is the common case.
    void nonStrippedArtistStripVariantBypassesTheDurationGateWhenOnlyQueryDurationIsKnown()
    {
        const TrackQuery query{QStringLiteral("Bohemian Rhapsody Queen"), {QStringLiteral("Queen")}, QString(),
                               355000};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("Bohemian Rhapsody"),
                                  {QStringLiteral("Queen")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaArtistStrip);
        QCOMPARE(score.titleWithoutStrip, 17.0 / 23.0);
        QVERIFY(!score.durationComparable);
        QVERIFY(isAcceptableMatch({candidate, score}));
    }

    void nonStrippedArtistStripVariantBypassesTheDurationGateWhenOnlyCandidateDurationIsKnown()
    {
        const TrackQuery query{QStringLiteral("Bohemian Rhapsody Queen"), {QStringLiteral("Queen")}, QString(), 0};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("Bohemian Rhapsody"),
                                  {QStringLiteral("Queen")}, QString(), 355000};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaArtistStrip);
        QCOMPARE(score.titleWithoutStrip, 17.0 / 23.0);
        QVERIFY(!score.durationComparable);
        QVERIFY(isAcceptableMatch({candidate, score}));
    }

    void nonStrippedGlossVariantInsufficientStillEntersTheDurationGate()
    {
        // Contrast case: the plain variant does NOT clear the bars. The duration
        // is known here, so the gate rejects on it;
        // glossVariantDurationGateRejectsWhenEitherSideDurationIsUnknown covers
        // the unknown one.
        const TrackQuery query{QStringLiteral("心跳 (跳动的心)"), {QStringLiteral("歌手A")}, QString(), 200000};
        const Candidate candidate{QStringLiteral("wrong"), QStringLiteral("心跳"),
                                  {QStringLiteral("歌手A")}, QString(), 15000};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaGlossVariant);
        QVERIFY(score.titleWithoutStrip < 0.55);
        QVERIFY(!isAcceptableMatch({candidate, score}));
        QCOMPARE(candidateRejectionReason({candidate, score}), QStringLiteral("gloss-duration-threshold"));
    }

    void nonStrippedArtistStripVariantInsufficientStillEntersTheDurationGate()
    {
        // Same contrast, for the artist-strip kind, but with an unknown duration.
        const TrackQuery query{QStringLiteral("浴火者 被遗忘者的哀伤"), {QStringLiteral("北山薇")}, QString(), 0};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("浴火者"),
                                  {QStringLiteral("被遗忘者的哀伤"), QStringLiteral("北山薇")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaArtistStrip);
        QVERIFY(score.titleWithoutStrip < 0.55);
        QVERIFY(!isAcceptableMatch({candidate, score}));
        QCOMPARE(candidateRejectionReason({candidate, score}), QStringLiteral("artist-strip-duration-unknown"));
    }

    // The escape hatch must not credit a plain path that itself only qualified
    // through an alternateTitle on a wrong-artist candidate. passesAliasArtistGate
    // (decision 45) only looks at the winner, and a strip on the *primary* title
    // that scores even higher flips the winner's titleViaAlternate to false. One
    // case per strip kind.
    void artistStripEscapeHatchDoesNotResurrectAWrongArtistAlternateTitleCover()
    {
        // The candidate's artist doesn't match the query's. Its alternateTitle
        // is the query title minus the last letter, a near-exact plain match,
        // while the primary title matches exactly through the strip and wins.
        const TrackQuery query{QStringLiteral("Song Artist Name"), {QStringLiteral("Nobody")},
                               QStringLiteral("Album"), 0};
        const Candidate candidate{QStringLiteral("cover"), QStringLiteral("Song"),
                                  {QStringLiteral("Artist Name")}, QStringLiteral("Album"), 0,
                                  {QStringLiteral("Song Artist Nam")}};

        const auto score = scoreCandidate(query, candidate);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.titleViaArtistStrip);
        QVERIFY(!score.titleViaAlternate);
        QCOMPARE(score.titleWithoutStrip, 15.0 / 16.0);
        QVERIFY(score.titleWithoutStripViaAlternate);
        QVERIFY(score.artists < 0.5);

        const auto ranked = rankCandidates(query, {candidate});
        QVERIFY(!isAcceptableMatch(ranked.first()));
        QVERIFY(!chooseMatch(ranked, false).has_value());
    }

    void glossEscapeHatchDoesNotResurrectAWrongArtistAlternateTitleCover()
    {
        // Same fixture and reasoning as above, through the bracket gloss.
        const TrackQuery query{QStringLiteral("Song (Artist Name)"), {QStringLiteral("Nobody")},
                               QStringLiteral("Album"), 0};
        const Candidate candidate{QStringLiteral("cover"), QStringLiteral("Song"),
                                  {QStringLiteral("Artist Name")}, QStringLiteral("Album"), 0,
                                  {QStringLiteral("Song Artist Nam")}};

        const auto score = scoreCandidate(query, candidate);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.titleViaGlossVariant);
        QVERIFY(!score.titleViaAlternate);
        QCOMPARE(score.titleWithoutStrip, 15.0 / 16.0);
        QVERIFY(score.titleWithoutStripViaAlternate);
        QVERIFY(score.artists < 0.5);

        const auto ranked = rankCandidates(query, {candidate});
        QVERIFY(!isAcceptableMatch(ranked.first()));
        QVERIFY(!chooseMatch(ranked, false).has_value());
    }

    // Decision 66: without plainTitle=/durationGate=, an accepted
    // "titleVia=artist-strip" line gives no visible reason why an unknown
    // duration didn't block it, which is the kind of gap decision 46 rules out.
    void explainShowsWhyTheDurationGateDidNotBindWhenTheStripWasNotNeeded()
    {
        const TrackQuery query{QStringLiteral("Bohemian Rhapsody Queen"), {QStringLiteral("Queen")}, QString(), 0};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("Bohemian Rhapsody"),
                                  {QStringLiteral("Queen")}, QString(), 0};

        const QString explanation = explainMatch(query, {candidate}, false, true);

        QVERIFY(explanation.contains(QStringLiteral("titleVia=artist-strip plainTitle=0.739 durationGate=bypassed")));
        QVERIFY(explanation.contains(QStringLiteral("selected: real")));
    }

    void explainShowsTheDurationGateStillRequiredWhenThePlainMatchWasInsufficient()
    {
        const TrackQuery query{QStringLiteral("浴火者 被遗忘者的哀伤"), {QStringLiteral("北山薇")}, QString(), 0};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("浴火者"),
                                  {QStringLiteral("被遗忘者的哀伤"), QStringLiteral("北山薇")}, QString(), 0};

        const QString explanation = explainMatch(query, {candidate}, false, true);

        QVERIFY(explanation.contains(QStringLiteral("titleVia=artist-strip plainTitle=0.273 durationGate=required")));
        QVERIFY(explanation.contains(QStringLiteral("rejected=artist-strip-duration-unknown")));
    }

    void explainOmitsPlainTitleAndDurationGateForOrdinaryTitleMatches()
    {
        // The two fields say nothing about an ordinary, unstripped match, so
        // its line must not carry them.
        const TrackQuery query{QStringLiteral("Spring Day"), {QStringLiteral("BTS")}, QString(), 0};
        const Candidate candidate{QStringLiteral("plain"), QStringLiteral("Spring Day"),
                                  {QStringLiteral("BTS")}, QString(), 0};

        const QString explanation = explainMatch(query, {candidate}, false, true);

        QVERIFY(explanation.contains(QStringLiteral("titleVia=title")));
        QVERIFY(!explanation.contains(QStringLiteral("plainTitle=")));
        QVERIFY(!explanation.contains(QStringLiteral("durationGate=")));
    }

    // Decision 66: the escape hatch is for an unknown duration only. A known one
    // decisively outside the window is evidence against the match and must reject
    // regardless of how good the plain match is. In both fixtures the plain
    // variant clears both bars even with the duration score at zero, so a hatch
    // that ignored the known duration would accept them. The gloss one comes from
    // a real log; its candidate is an instrumental with no lyrics.
    void arcRaidersShapeGlossRejectsAKnownFarApartDurationDespiteAnAcceptablePlainMatch()
    {
        const TrackQuery query{QStringLiteral("ARC Raiders (II)"), {QStringLiteral("Embark")}, QString(), 170567};
        const Candidate candidate{QStringLiteral("instrumental"), QStringLiteral("ARC Raiders"),
                                  {QStringLiteral("Embark")}, QString(), 170567 + 27911};

        const auto score = scoreCandidate(query, candidate);
        QVERIFY(score.titleViaGlossVariant);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.durationComparable);
        QCOMPARE(score.durationDifferenceMs, qint64(27911));
        // Pin that this is the regression shape: the plain variant alone clears
        // both bars, so only the known duration can reject it.
        QCOMPARE(score.titleWithoutStrip, 11.0 / 14.0);
        QCOMPARE(score.duration, 0.0);
        const double totalWithoutStripUnderTheOldHatch = score.titleWithoutStrip * 0.5 + score.artists * 0.2
            + score.album * 0.1 + score.duration * 0.2;
        QVERIFY(score.titleWithoutStrip >= 0.55);
        QVERIFY(totalWithoutStripUnderTheOldHatch >= 0.58);

        QVERIFY(!isAcceptableMatch({candidate, score}));
        QCOMPARE(candidateRejectionReason({candidate, score}), QStringLiteral("gloss-duration-threshold"));
    }

    void arcRaidersShapeArtistStripRejectsAKnownFarApartDurationDespiteAnAcceptablePlainMatch()
    {
        // Same shape through the artist-strip path. The artist name is as short
        // as "II" above, so the plain containment ratio is the same.
        const TrackQuery query{QStringLiteral("ARC Raiders Ed"), {QStringLiteral("Ed")}, QString(), 170567};
        const Candidate candidate{QStringLiteral("cover"), QStringLiteral("ARC Raiders"),
                                  {QStringLiteral("Ed")}, QString(), 170567 + 27911};

        const auto score = scoreCandidate(query, candidate);
        QVERIFY(score.titleViaArtistStrip);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.durationComparable);
        QCOMPARE(score.durationDifferenceMs, qint64(27911));
        QCOMPARE(score.titleWithoutStrip, 11.0 / 14.0);
        QCOMPARE(score.duration, 0.0);
        const double totalWithoutStripUnderTheOldHatch = score.titleWithoutStrip * 0.5 + score.artists * 0.2
            + score.album * 0.1 + score.duration * 0.2;
        QVERIFY(score.titleWithoutStrip >= 0.55);
        QVERIFY(totalWithoutStripUnderTheOldHatch >= 0.58);

        QVERIFY(!isAcceptableMatch({candidate, score}));
        QCOMPARE(candidateRejectionReason({candidate, score}), QStringLiteral("artist-strip-duration-threshold"));
    }

    void explainShowsOutsideWindowForAKnownFarApartDuration()
    {
        // Decision 66: durationGate= must report the gate's real condition, not
        // nonStrippedMatchAloneIsAcceptable() directly -- with a known duration
        // the gate decides on that, independent of the hatch.
        const TrackQuery query{QStringLiteral("ARC Raiders (II)"), {QStringLiteral("Embark")}, QString(), 170567};
        const Candidate candidate{QStringLiteral("instrumental"), QStringLiteral("ARC Raiders"),
                                  {QStringLiteral("Embark")}, QString(), 170567 + 27911};

        const QString explanation = explainMatch(query, {candidate}, false, true);

        QVERIFY(explanation.contains(QStringLiteral("titleVia=gloss plainTitle=0.786 durationGate=outside-window")));
        QVERIFY(explanation.contains(QStringLiteral("rejected=gloss-duration-threshold")));
        QVERIFY(explanation.contains(QStringLiteral("selected: none")));
    }

    void explainShowsWithinWindowForAKnownCloseDuration()
    {
        // Contrast: a known duration inside the window passes the gate on
        // duration itself, not through the escape hatch.
        const TrackQuery query{QStringLiteral("浴火者 被遗忘者的哀伤"), {QStringLiteral("北山薇")}, QString(), 207369};
        const Candidate candidate{QStringLiteral("real"), QStringLiteral("浴火者"),
                                  {QStringLiteral("被遗忘者的哀伤"), QStringLiteral("北山薇")}, QString(), 207369};

        const QString explanation = explainMatch(query, {candidate}, false, true);

        QVERIFY(explanation.contains(QStringLiteral("titleVia=artist-strip plainTitle=0.273 durationGate=within-window")));
        QVERIFY(explanation.contains(QStringLiteral("selected: real")));
    }

    // DESIGN.md decision 70: QQ appends a Chinese translated title onto
    // non-Chinese tracks, so the gloss is on the CANDIDATE's side. Titles and
    // lengths come from a recorded QQ search response.
    void candidateGlossAcceptsQQAppendedChineseTranslatedTitle()
    {
        const TrackQuery query{QStringLiteral("惑星ループ"), {QStringLiteral("Eve")}, QString(), 207504};
        const Candidate candidate{QStringLiteral("qq-hoshiloop"), QStringLiteral("惑星ループ (行星循环)"),
                                  {QStringLiteral("Eve")}, QString(), 207000};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaCandidateGloss);
        QCOMPARE(score.title, 1.0);
        // The untouched title stays under the title-threshold, although the
        // artist matches and the duration is well inside the window.
        QCOMPARE(score.titleWithoutStrip, 0.5);
        QCOMPARE(score.artists, 1.0);
        QCOMPARE(score.durationDifferenceMs, qint64(504));
        QVERIFY(isAcceptableMatch({candidate, score}));

        const auto ranked = rankCandidates(query, {candidate});
        QVERIFY(chooseMatch(ranked, false).has_value());
    }

    // One recorded QQ search response has both shapes in its result set: a
    // version marker ("Live"), which must stay refused, and a translation gloss,
    // which must be accepted.
    void splitTrailingGlossDiscriminatesDramaturgyLiveVersusTranslatedTitle()
    {
        QString main;
        QVERIFY(!splitTrailingGloss(QStringLiteral("ドラマツルギー (Live Film Ver.)"), &main));
        QVERIFY(splitTrailingGloss(QStringLiteral("ドラマツルギー (拟剧论)"), &main));
        QCOMPARE(main, QStringLiteral("ドラマツルギー"));
    }

    // Same pair, through the full scoring/selection path with both candidates in
    // one pool. PreserveVersions, because under Default cleanTitle strips
    // "(Live Film Ver.)" itself and the Live candidate matches without
    // splitTrailingGloss being involved. Default collapses versions by design
    // (decision 54), so that is not pinned here.
    void candidateGlossDiscriminatesDramaturgyInTheSameResultSet()
    {
        const TrackQuery query{QStringLiteral("ドラマツルギー"), {QStringLiteral("Eve")}, QString(), 238000};
        const QList<Candidate> candidates{
            {QStringLiteral("live-film-ver"), QStringLiteral("ドラマツルギー (Live Film Ver.)"),
             {QStringLiteral("Eve")}, QString(), 237000},
            {QStringLiteral("translated"), QStringLiteral("ドラマツルギー (拟剧论)"),
             {QStringLiteral("Eve")}, QString(), 238000}};

        const auto ranked = rankCandidates(query, candidates, MatchPolicy::PreserveVersions);

        const auto translated = std::find_if(ranked.cbegin(), ranked.cend(), [](const auto &item) {
            return item.candidate.trackId == QStringLiteral("translated");
        });
        QVERIFY(translated != ranked.cend());
        QVERIFY(translated->score.titleViaCandidateGloss);
        QCOMPARE(translated->score.title, 1.0);
        QVERIFY(isAcceptableMatch(*translated));

        const auto liveFilmVer = std::find_if(ranked.cbegin(), ranked.cend(), [](const auto &item) {
            return item.candidate.trackId == QStringLiteral("live-film-ver");
        });
        QVERIFY(liveFilmVer != ranked.cend());
        QVERIFY(!liveFilmVer->score.titleViaCandidateGloss);
        QVERIFY(!isAcceptableMatch(*liveFilmVer));

        const auto chosen = chooseMatch(ranked, false);
        QVERIFY(chosen.has_value());
        QCOMPARE(chosen->candidate.trackId, QStringLiteral("translated"));
    }

    // Decision 70's artist floor, on a real netease candidate. "Originally
    // Performed by YOASOBI" is neither a translation nor a version marker, so it
    // gets stripped to an exact title match, and the backing track's duration
    // happens to land inside the window. Only the artist tells it apart from the
    // same recording.
    void candidateGlossArtistFloorRejectsAWrongArtistBackingTrack()
    {
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const Candidate candidate{QStringLiteral("2042879549"), QStringLiteral("Gunjou (Originally Performed by YOASOBI)"),
                                  {QStringLiteral("Backing Business")}, QString(), 249324};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaCandidateGloss);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.artists < 0.5);
        QCOMPARE(score.durationDifferenceMs, qint64(880));
        QVERIFY(score.durationComparable);
        // The duration gate alone would have passed this, so the reason must
        // name the artist floor and not the duration.
        QVERIFY(!isAcceptableMatch({candidate, score}));
        QCOMPARE(candidateRejectionReason({candidate, score}), QStringLiteral("candidate-gloss-artist-threshold"));
    }

    // The same backing track in a real pool: it ranks first and is rejected by
    // the artist floor, and chooseMatch still resolves to the real song.
    void candidateGlossArtistFloorDoesNotDisturbTheRomanizedFallback()
    {
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const QList<Candidate> candidates{
            {QStringLiteral("1875383422"), QStringLiteral("Gunjou (Yoasobi)"), {QStringLiteral("Vangakuz")}, QString(), 243941},
            {QStringLiteral("2042876595"), QStringLiteral("Gunjou (8-Bit YOASOBI Emulation)"), {QStringLiteral("8-Bit Arcade")}, QString(), 246061},
            {QStringLiteral("1472480890"), QStringLiteral("群青"), {QStringLiteral("YOASOBI")}, QString(), 248444},
            {QStringLiteral("2042879549"), QStringLiteral("Gunjou (Originally Performed by YOASOBI)"),
             {QStringLiteral("Backing Business")}, QString(), 249324},
            {QStringLiteral("3323596738"), QStringLiteral("GUNJOU (Cover)"), {QStringLiteral("Omnixor")}, QString(), 262153}};

        const auto ranked = rankCandidates(query, candidates);
        QCOMPARE(ranked.first().candidate.trackId, QStringLiteral("2042879549"));
        QVERIFY(ranked.first().score.titleViaCandidateGloss);
        QVERIFY(!isAcceptableMatch(ranked.first()));
        QCOMPARE(candidateRejectionReason(ranked.first()), QStringLiteral("candidate-gloss-artist-threshold"));

        const auto chosen = chooseMatch(ranked, true);
        QVERIFY(chosen.has_value());
        QCOMPARE(chosen->candidate.trackId, QStringLiteral("1472480890"));
    }

    // The three residual-risk shapes decision 70 accepts: "Karaoke", "Inst." and
    // "feat. X" are not version markers, so they get stripped like a genuine
    // translation. It only matters when the real track is absent from the pool,
    // as here; otherwise its plain match wins the tie. Same artist and same
    // duration, so neither the artist floor nor the duration gate can catch it.
    // The placeholder check of decision 68 (isInstrumentalPlaceholder) is no
    // safety net: it runs later, at the fetch stage, and on a narrower condition.
    void candidateGlossKaraokeResidualRiskIsAcceptedWhenTheRealTrackIsAbsent()
    {
        const TrackQuery query{QStringLiteral("Sunflower"), {QStringLiteral("Artist")}, QString(), 200000};
        const Candidate candidate{QStringLiteral("karaoke"), QStringLiteral("Sunflower (Karaoke)"),
                                  {QStringLiteral("Artist")}, QString(), 200000};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaCandidateGloss);
        QCOMPARE(score.title, 1.0);
        QVERIFY(isAcceptableMatch({candidate, score}));
    }

    void candidateGlossInstrumentalResidualRiskIsAcceptedWhenTheRealTrackIsAbsent()
    {
        const TrackQuery query{QStringLiteral("Sunflower"), {QStringLiteral("Artist")}, QString(), 200000};
        const Candidate candidate{QStringLiteral("inst"), QStringLiteral("Sunflower (Inst.)"),
                                  {QStringLiteral("Artist")}, QString(), 200000};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaCandidateGloss);
        QCOMPARE(score.title, 1.0);
        QVERIFY(isAcceptableMatch({candidate, score}));
    }

    void candidateGlossFeaturedArtistResidualRiskIsAcceptedWhenTheRealTrackIsAbsent()
    {
        const TrackQuery query{QStringLiteral("Sunflower"), {QStringLiteral("Artist")}, QString(), 200000};
        const Candidate candidate{QStringLiteral("feat"), QStringLiteral("Sunflower (feat. Someone)"),
                                  {QStringLiteral("Artist")}, QString(), 200000};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaCandidateGloss);
        QCOMPARE(score.title, 1.0);
        QVERIFY(isAcceptableMatch({candidate, score}));
    }

    // Decision 70's path through `--explain` (decision 46): titleVia=,
    // plainTitle= and durationGate= must all appear and be correct.
    void explainShowsCandidateGlossWithinWindowForTheHoshiloopSample()
    {
        const TrackQuery query{QStringLiteral("惑星ループ"), {QStringLiteral("Eve")}, QString(), 207504};
        const Candidate candidate{QStringLiteral("qq-hoshiloop"), QStringLiteral("惑星ループ (行星循环)"),
                                  {QStringLiteral("Eve")}, QString(), 207000};

        const QString explanation = explainMatch(query, {candidate}, false, true);

        QVERIFY(explanation.contains(
            QStringLiteral("titleVia=candidate-gloss plainTitle=0.500 durationGate=within-window")));
        QVERIFY(explanation.contains(QStringLiteral("selected: qq-hoshiloop")));
    }

    // The rejection side: the reason must name the artist floor.
    void explainShowsCandidateGlossArtistThresholdForTheGunjouBackingTrack()
    {
        const TrackQuery query{QStringLiteral("Gunjou"), {QStringLiteral("YOASOBI")}, QString(), 248444};
        const Candidate candidate{QStringLiteral("2042879549"), QStringLiteral("Gunjou (Originally Performed by YOASOBI)"),
                                  {QStringLiteral("Backing Business")}, QString(), 249324};

        const QString explanation = explainMatch(query, {candidate}, false, true);

        QVERIFY(explanation.contains(QStringLiteral("titleVia=candidate-gloss")));
        QVERIFY(explanation.contains(QStringLiteral("durationGate=within-window")));
        QVERIFY(explanation.contains(QStringLiteral("rejected=candidate-gloss-artist-threshold")));
        QVERIFY(explanation.contains(QStringLiteral("selected: none")));
    }

    // Mirrors considerTitlePrefersNonGlossVariantOnATie on the candidate side:
    // the primary title matches only via its own gloss strip, an alternateTitle
    // matches as it is, and the tie must go to the plain path.
    void considerTitlePrefersNonCandidateGlossVariantOnATie()
    {
        const TrackQuery query{QStringLiteral("Song"), {QStringLiteral("Artist")}, QString(), 0};
        const Candidate candidate{QStringLiteral("id"), QStringLiteral("Song (Localized Gloss)"),
                                  {QStringLiteral("Artist")}, QString(), 0,
                                  {QStringLiteral("Song")}};

        const auto score = scoreCandidate(query, candidate);

        QCOMPARE(score.title, 1.0);
        QVERIFY(!score.titleViaCandidateGloss);
        QVERIFY(score.titleViaAlternate);
    }

    // Same ARC Raiders shape as above, roles reversed: the CANDIDATE carries the
    // bracket ("(II)" is not a version marker, so it strips like a translation
    // gloss would) and the query is the plain title.
    void candidateGlossShapeRejectsAKnownFarApartDurationDespiteAnAcceptablePlainMatch()
    {
        const TrackQuery query{QStringLiteral("ARC Raiders"), {QStringLiteral("Embark")}, QString(), 170567};
        const Candidate candidate{QStringLiteral("ii"), QStringLiteral("ARC Raiders (II)"),
                                  {QStringLiteral("Embark")}, QString(), 170567 + 27911};

        const auto score = scoreCandidate(query, candidate);
        QVERIFY(score.titleViaCandidateGloss);
        QCOMPARE(score.title, 1.0);
        QVERIFY(score.durationComparable);
        QCOMPARE(score.durationDifferenceMs, qint64(27911));
        // The candidate's untouched title alone clears both bars, so only the
        // known duration can reject it.
        QCOMPARE(score.titleWithoutStrip, 11.0 / 14.0);
        QCOMPARE(score.duration, 0.0);
        QVERIFY(score.artists >= 0.5);

        QVERIFY(!isAcceptableMatch({candidate, score}));
        QCOMPARE(candidateRejectionReason({candidate, score}), QStringLiteral("candidate-gloss-duration-threshold"));
    }

    // The hoshiloop sample without a candidate length, the shape every AMLL
    // candidate has (decision 65).
    void candidateGlossDurationUnknownRejectsEvenWhenTheArtistFloorPasses()
    {
        const TrackQuery query{QStringLiteral("惑星ループ"), {QStringLiteral("Eve")}, QString(), 207504};
        const Candidate candidate{QStringLiteral("qq-hoshiloop-no-length"), QStringLiteral("惑星ループ (行星循环)"),
                                  {QStringLiteral("Eve")}, QString(), 0};

        const auto score = scoreCandidate(query, candidate, MatchPolicy::PreserveVersions);

        QVERIFY(score.titleViaCandidateGloss);
        QCOMPARE(score.title, 1.0);
        QVERIFY(!score.durationComparable);
        QCOMPARE(score.titleWithoutStrip, 0.5);
        QVERIFY(score.artists >= 0.5);

        QVERIFY(!isAcceptableMatch({candidate, score}));
        QCOMPARE(candidateRejectionReason({candidate, score}), QStringLiteral("candidate-gloss-duration-unknown"));
    }

    // titleViaLabel joins whichever axes apply. This pins a combined label: an
    // alternateTitle that only matches through its OWN gloss strip.
    void explainShowsAliasPlusCandidateGlossCombinedLabel()
    {
        const TrackQuery query{QStringLiteral("Song"), {QStringLiteral("Artist")}, QString(), 200000};
        const Candidate candidate{QStringLiteral("id"), QStringLiteral("Unrelated Title"),
                                  {QStringLiteral("Artist")}, QString(), 200000,
                                  {QStringLiteral("Song (译名)")}};

        const QString explanation = explainMatch(query, {candidate}, false, true);

        QVERIFY(explanation.contains(QStringLiteral("titleVia=alias+candidate-gloss")));
        QVERIFY(explanation.contains(QStringLiteral("selected: id")));
    }

    // Unlike the duration half of passesCandidateGlossGate, the artist floor has
    // no escape hatch, so a candidate whose plain title alone clears both bars is
    // still rejected once the strip wins with the wrong artist. Deliberate
    // (DESIGN.md decision 70): a mismatched artist is evidence against the match,
    // not missing evidence, and a hatch would let a wrong-artist candidate
    // through *because* it happens to carry a bracket.
    void candidateGlossArtistFloorHasNoEscapeHatchUnlikeItsDurationHalf()
    {
        const TrackQuery query{QStringLiteral("Bohemian Rhapsody"), {QStringLiteral("Queen")}, QString(), 355000};
        const Candidate candidate{QStringLiteral("br"), QStringLiteral("Bohemian Rhapsody (BR)"),
                                  {QStringLiteral("Nobody At All")}, QString(), 355500};

        const auto score = scoreCandidate(query, candidate);

        QVERIFY(score.titleViaCandidateGloss);
        QCOMPARE(score.title, 1.0);
        QCOMPARE(score.artists, 0.0);
        QVERIFY(score.durationComparable);
        QCOMPARE(score.durationDifferenceMs, qint64(500));
        // Pin that the plain match alone clears both bars, so the artist floor
        // is what rejects it.
        QCOMPARE(score.titleWithoutStrip, 17.0 / 20.0);
        const double totalWithoutStrip = score.titleWithoutStrip * 0.5 + score.artists * 0.2
            + score.album * 0.1 + score.duration * 0.2;
        QVERIFY(score.titleWithoutStrip >= 0.55);
        QVERIFY(totalWithoutStrip >= 0.58);

        QVERIFY(!isAcceptableMatch({candidate, score}));
        QCOMPARE(candidateRejectionReason({candidate, score}), QStringLiteral("candidate-gloss-artist-threshold"));
    }
};

QTEST_GUILESS_MAIN(MatcherTest)
#include "tst_matcher.moc"
