#include "matcher.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QTextStream>
#include <algorithm>

namespace PlasmaLyrics {
namespace {

struct VersionEvidence {
    QSet<QString> markers;
    QSet<QString> years;
    QSet<QString> editions;

    bool isExplicit() const { return !markers.isEmpty(); }
};

VersionEvidence versionEvidence(const QString &title)
{
    const QString normalized = title.normalized(QString::NormalizationForm_KC).toCaseFolded();
    struct MarkerPattern {
        const char *marker;
        QRegularExpression pattern;
    };
    // static: runs for every title of every candidate under PreserveVersions,
    // so the patterns must not be recompiled per call.
    static const MarkerPattern patterns[]{
        {"live", QRegularExpression(QStringLiteral(R"(\blive\b|现场|演唱会|ライブ)"),
                                    QRegularExpression::CaseInsensitiveOption)},
        {"remix", QRegularExpression(QStringLiteral(R"(\bremix(?:ed)?\b|混音|リミックス)"),
                                     QRegularExpression::CaseInsensitiveOption)},
        {"cover", QRegularExpression(QStringLiteral(R"(\bcover\b|翻唱|カバー)"),
                                     QRegularExpression::CaseInsensitiveOption)},
        {"remaster", QRegularExpression(QStringLiteral(R"(\bremaster(?:ed)?\b|重制|リマスター)"),
                                        QRegularExpression::CaseInsensitiveOption)},
        {"instrumental", QRegularExpression(QStringLiteral(R"(\binstrumental\b|\boff[ -]?vocal\b|伴奏|纯音乐|純音樂|インスト)"),
                                            QRegularExpression::CaseInsensitiveOption)},
        {"acoustic", QRegularExpression(QStringLiteral(R"(\bacoustic\b|不插电|不插電|アコースティック)"),
                                        QRegularExpression::CaseInsensitiveOption)},
        {"edit", QRegularExpression(QStringLiteral(R"(\bradio edit\b|\bsingle edit\b|\bedit\b)"),
                                    QRegularExpression::CaseInsensitiveOption)},
        {"edition", QRegularExpression(QStringLiteral(R"(\bedition\b|\bdeluxe\b|\bexpanded\b|\blimited\b|\bcollector'?s?\b|\banniversary\b|特别版|特別版|豪华版|豪華版|扩展版|擴展版|限定版|珍藏版|周年(?:纪念|紀念|記念)?版|エディション)"),
                                       QRegularExpression::CaseInsensitiveOption)},
    };
    VersionEvidence result;
    for (const auto &item : patterns) {
        if (normalized.contains(item.pattern)) {
            result.markers.insert(QString::fromLatin1(item.marker));
        }
    }
    if (!result.isExplicit()) {
        return result;
    }

    // Years and edition names qualify an explicit version marker. They are
    // deliberately not treated as versions on their own: a year in an
    // otherwise plain song title is commonly part of the title itself.
    static const QRegularExpression yearPattern(
        QStringLiteral(R"((?<!\d)((?:19|20)\d{2})(?!\d))"));
    auto years = yearPattern.globalMatch(normalized);
    while (years.hasNext()) {
        result.years.insert(years.next().captured(1));
    }
    struct EditionPattern {
        const char *edition;
        QRegularExpression pattern;
    };
    static const EditionPattern editionPatterns[]{
        {"deluxe", QRegularExpression(QStringLiteral(R"(\bdeluxe(?: edition)?\b|豪华版|豪華版|デラックス(?:・)?エディション)"),
                                      QRegularExpression::CaseInsensitiveOption)},
        {"special", QRegularExpression(QStringLiteral(R"(\bspecial(?: edition)?\b|特别版|特別版|スペシャル(?:・)?エディション)"),
                                       QRegularExpression::CaseInsensitiveOption)},
        {"expanded", QRegularExpression(QStringLiteral(R"(\bexpanded(?: edition)?\b|扩展版|擴展版)"),
                                        QRegularExpression::CaseInsensitiveOption)},
        {"limited", QRegularExpression(QStringLiteral(R"(\blimited(?: edition)?\b|限定版|リミテッド(?:・)?エディション)"),
                                       QRegularExpression::CaseInsensitiveOption)},
        {"collector", QRegularExpression(QStringLiteral(R"(\bcollector'?s?(?: edition)?\b|珍藏版|コレクターズ(?:・)?エディション)"),
                                         QRegularExpression::CaseInsensitiveOption)},
        {"anniversary", QRegularExpression(QStringLiteral(R"(\b(?:\d+(?:st|nd|rd|th)\s+)?anniversary(?: edition)?\b|周年(?:纪念|紀念|記念)?版)"),
                                           QRegularExpression::CaseInsensitiveOption)},
    };
    for (const auto &item : editionPatterns) {
        if (normalized.contains(item.pattern)) {
            result.editions.insert(QString::fromLatin1(item.edition));
        }
    }
    static const QRegularExpression anniversaryOrdinalPattern(
        QString::fromUtf8(
            R"((?<!\d)(\d{1,3})(?:(?:st|nd|rd|th)\s+anniversary\b|\s*周年(?:纪念|紀念|記念)?(?:版|エディション)?))"),
        QRegularExpression::CaseInsensitiveOption);
    auto anniversaryOrdinals = anniversaryOrdinalPattern.globalMatch(normalized);
    while (anniversaryOrdinals.hasNext()) {
        const auto match = anniversaryOrdinals.next();
        result.editions.insert(QStringLiteral("anniversary:")
                               + QString::number(match.captured(1).toUInt()));
    }
    return result;
}

bool hasIntersection(const QSet<QString> &left, const QSet<QString> &right)
{
    for (const auto &value : left) {
        if (right.contains(value)) return true;
    }
    return false;
}

bool conflictingEvidence(const VersionEvidence &query, const VersionEvidence &candidate)
{
    if (query.markers != candidate.markers) return true;
    if (!query.years.isEmpty() && !candidate.years.isEmpty()
        && !hasIntersection(query.years, candidate.years)) {
        return true;
    }
    const auto anniversaryOrdinals = [](const QSet<QString> &editions) {
        QSet<QString> result;
        for (const auto &edition : editions) {
            if (edition.startsWith(QStringLiteral("anniversary:"))) {
                result.insert(edition);
            }
        }
        return result;
    };
    const auto queryAnniversaryOrdinals = anniversaryOrdinals(query.editions);
    const auto candidateAnniversaryOrdinals = anniversaryOrdinals(candidate.editions);
    if (!queryAnniversaryOrdinals.isEmpty() && !candidateAnniversaryOrdinals.isEmpty()
        && !hasIntersection(queryAnniversaryOrdinals, candidateAnniversaryOrdinals)) {
        return true;
    }
    return !query.editions.isEmpty() && !candidate.editions.isEmpty()
        && !hasIntersection(query.editions, candidate.editions);
}

VersionTier classifyCandidateVersions(const QString &queryTitle,
                                      const QStringList &candidateTitles)
{
    const auto query = versionEvidence(queryTitle);
    QList<VersionEvidence> explicitCandidates;
    for (const auto &title : candidateTitles) {
        auto evidence = versionEvidence(title);
        if (evidence.isExplicit()) explicitCandidates.append(std::move(evidence));
    }
    if (!query.isExplicit() && explicitCandidates.isEmpty()) {
        return VersionTier::Normal;
    }
    if (!query.isExplicit() || explicitCandidates.isEmpty()) {
        return VersionTier::OneSided;
    }
    // Every explicit title is evidence about the recording. An unversioned
    // localized alias may improve title similarity, but it cannot erase a
    // Live/Remix or 2020/2021 conflict present in another title.
    return std::any_of(explicitCandidates.cbegin(), explicitCandidates.cend(),
                       [&query](const auto &candidate) {
                           return conflictingEvidence(query, candidate);
                       })
        ? VersionTier::Conflict : VersionTier::Normal;
}

int tierOrder(VersionTier tier)
{
    switch (tier) {
    case VersionTier::Normal: return 0;
    case VersionTier::OneSided: return 1;
    case VersionTier::Conflict: return 2;
    }
    return 2;
}

QString titleForPolicy(const QString &title, MatchPolicy policy)
{
    return policy == MatchPolicy::PreserveVersions ? title.simplified() : cleanTitle(title);
}

double textSimilarity(const QString &left, const QString &right)
{
    if (left == right) {
        return left.isEmpty() ? 0.0 : 1.0;
    }
    if (left.isEmpty() || right.isEmpty()) {
        return 0.0;
    }
    if (left.contains(right) || right.contains(left)) {
        return static_cast<double>(std::min(left.size(), right.size()))
            / static_cast<double>(std::max(left.size(), right.size()));
    }
    QList<int> previous(right.size() + 1);
    QList<int> current(right.size() + 1);
    for (qsizetype column = 0; column <= right.size(); ++column) {
        previous[column] = static_cast<int>(column);
    }
    for (qsizetype row = 1; row <= left.size(); ++row) {
        current[0] = static_cast<int>(row);
        for (qsizetype column = 1; column <= right.size(); ++column) {
            const int substitution = previous[column - 1] + (left[row - 1] == right[column - 1] ? 0 : 1);
            current[column] = std::min({previous[column] + 1, current[column - 1] + 1, substitution});
        }
        previous.swap(current);
    }
    return 1.0 - static_cast<double>(previous.last()) / static_cast<double>(std::max(left.size(), right.size()));
}

// DESIGN.md decision 45's alias artist gate: a candidate whose title only
// matched through an alternate title (netease transNames propagate to
// covers/remixes of the same song) must also clear this artist bar. Much lower
// than the localized fallback's, because the title evidence here is strong and
// the bar only has to reject an unrelated person. The stripped-variant checks
// below reuse it.
constexpr double kAliasArtistThreshold = 0.5;

bool passesAliasArtistGate(const RankedCandidate &candidate)
{
    return !candidate.score.titleViaAlternate || candidate.score.artists >= kAliasArtistThreshold;
}

// isAcceptableMatch's own two bars, shared with
// nonStrippedMatchAloneIsAcceptable and candidateRejectionReason.
constexpr double kTitleAcceptanceThreshold = 0.55;
constexpr double kTotalAcceptanceThreshold = 0.58;

// score.total's weights, shared with nonStrippedMatchAloneIsAcceptable.
constexpr double kTitleWeight = 0.5;
constexpr double kArtistsWeight = 0.2;
constexpr double kAlbumWeight = 0.1;
constexpr double kDurationWeight = 0.2;

// The best tier of scoreCandidate's duration curve (decision 12), reused so
// that the gates and the curve agree on what "close enough" means. Shared by
// passesGlossVariantGate, passesArtistStripGate and passesCandidateGlossGate
// (DESIGN.md decisions 65/66/70): each guards a title win that only holds
// because a stripped variant was substituted in, so all three need the same
// independent evidence. Not a constant or a wider window per gate; decision 70
// rules both out.
constexpr qint64 kStrippedVariantDurationWindowMs = 2000;

// Whether the plain, non-stripped title match clears both isAcceptableMatch
// bars on its own. The duration gates bind only when a stripped variant is the
// reason a candidate cleared the bars at all, not merely the reason it scored
// highest: "Bohemian Rhapsody Queen" is acceptable against "Bohemian Rhapsody"
// without any strip, so an unknown duration must not reject it (DESIGN.md
// decision 66).
//
// A plain path that came through an alternateTitle must also clear the alias
// gate's artist bar. passesAliasArtistGate only looks at the winning path, so a
// strip on the primary title that scores even higher would otherwise carry a
// wrong-artist candidate around that gate (decision 45).
bool nonStrippedMatchAloneIsAcceptable(const ScoreBreakdown &score)
{
    if (score.titleWithoutStrip < kTitleAcceptanceThreshold) {
        return false;
    }
    if (score.titleWithoutStripViaAlternate && score.artists < kAliasArtistThreshold) {
        return false;
    }
    const double totalWithoutStrip = score.titleWithoutStrip * kTitleWeight + score.artists * kArtistsWeight
        + score.album * kAlbumWeight + score.duration * kDurationWeight;
    return totalWithoutStrip >= kTotalAcceptanceThreshold;
}

// How a stripped-variant win relates to the duration gate. One definition for
// the gates and for explainMatch's durationGate= field, so the two cannot drift
// apart. The escape hatch, nonStrippedMatchAloneIsAcceptable, is for an unknown
// duration only: "corroboration unavailable" is not "corroboration available
// and negative", so a known, far-apart duration rejects however good the plain
// match is (decision 66).
enum class StrippedVariantDurationGateOutcome {
    WithinWindow,   // duration known, close enough -- gate passes on duration alone
    OutsideWindow,  // duration known, decisively far apart -- gate rejects regardless of the hatch
    Bypassed,       // duration unknown, but the non-stripped match alone already clears the bars
    Required,       // duration unknown, and the non-stripped match alone does not clear the bars
};

StrippedVariantDurationGateOutcome strippedVariantDurationGateOutcome(const ScoreBreakdown &score)
{
    if (score.durationComparable) {
        return score.durationDifferenceMs <= kStrippedVariantDurationWindowMs
            ? StrippedVariantDurationGateOutcome::WithinWindow
            : StrippedVariantDurationGateOutcome::OutsideWindow;
    }
    return nonStrippedMatchAloneIsAcceptable(score) ? StrippedVariantDurationGateOutcome::Bypassed
                                                     : StrippedVariantDurationGateOutcome::Required;
}

// Only a build with -Wall -Wextra -Wpedantic -Werror (CI's separate warnings
// build, not the default one that ships) fails when this switch or
// durationGateLabel's in explainMatch misses an enumerator. In the shipped
// build the post-switch fallbacks are the only protection, so this `return
// false` and durationGateLabel's `"required"` must keep agreeing: an
// unrecognized state fails closed.
bool passesStrippedVariantDurationGate(const ScoreBreakdown &score)
{
    switch (strippedVariantDurationGateOutcome(score)) {
    case StrippedVariantDurationGateOutcome::WithinWindow:
    case StrippedVariantDurationGateOutcome::Bypassed:
        return true;
    case StrippedVariantDurationGateOutcome::OutsideWindow:
    case StrippedVariantDurationGateOutcome::Required:
        return false;
    }
    return false;
}

// DESIGN.md decision 65: a gloss-stripped query variant is a shortened title,
// which a different track by the same artist (an Intro, Outro or Skit) can
// match as exactly as the translated song does. Duration is the only
// independent evidence left to tell the two apart, so a win that depends on the
// strip needs a close one. An unknown duration is not enough either: such
// collisions are common, and decision 45 prefers no lyrics over wrong lyrics.
bool passesGlossVariantGate(const RankedCandidate &candidate)
{
    return !candidate.score.titleViaGlossVariant
        || passesStrippedVariantDurationGate(candidate.score);
}

// DESIGN.md decision 66: a win through the artist-stripped variant is as blind
// to "same artist, different song" as a gloss-stripped one, so it goes through
// the same duration gate.
bool passesArtistStripGate(const RankedCandidate &candidate)
{
    return !candidate.score.titleViaArtistStrip
        || passesStrippedVariantDurationGate(candidate.score);
}

// DESIGN.md decision 70: the candidate-side counterpart. QQ appends a Chinese
// translation to the titles of non-Chinese tracks ("惑星ループ (行星循环)").
// splitTrailingGloss rejects only version markers, so "(Karaoke)", "(Inst.)"
// and "(feat. X)" are stripped as well, which is an accepted risk.
//
// Unlike the query-side gates, this one also has an artist floor. A backing
// track's "Gunjou (Originally Performed by YOASOBI)" strips to an exact title
// match, and its duration can be close by coincidence, so duration alone cannot
// tell another artist's recording from the same song. The concern is
// passesAliasArtistGate's, so the bar is too.
//
// Not extended to the query-side gates, because the direction matters. Someone
// playing a backing track has a query artist that does not match, and the
// original's lyrics are what they want; a candidate artist that does not match
// is another artist's recording passed off as the requested one.
bool passesCandidateGlossGate(const RankedCandidate &candidate)
{
    return !candidate.score.titleViaCandidateGloss
        || (candidate.score.artists >= kAliasArtistThreshold
            && passesStrippedVariantDurationGate(candidate.score));
}

double artistSimilarity(const QStringList &left, const QStringList &right)
{
    if (left.isEmpty() || right.isEmpty()) {
        return 0.0;
    }
    double sum = 0;
    for (const auto &artist : left) {
        double best = 0;
        for (const auto &candidate : right) {
            best = std::max(best, textSimilarity(artist, candidate));
        }
        sum += best;
    }
    return sum / static_cast<double>(left.size());
}

// The marker words of cleanTitle's trailing-bracket regex. A bare "版" or "ver"
// is missing from versionEvidence()'s table, which only has compound forms like
// "特别版". Shared so that cleanTitle and splitTrailingGloss cannot drift onto
// two different definitions of "version marker".
QString cleanTitleVersionMarkerPattern()
{
    return QStringLiteral(R"(伴奏|纯音乐|live|版|ver\.?|cover|remix)");
}

// isGlossStripped travels with the string instead of being inferred from its
// position in a list: a caller that reordered or filtered the list would
// silently defeat passesGlossVariantGate.
struct QueryTitleVariant {
    QString text;
    bool isGlossStripped = false;
    // Set only by scoreCandidateWithVariants: it depends on a specific
    // candidate's artist list (DESIGN.md decision 66), not on the query alone.
    bool isArtistStripped = false;
};

// The query title may carry a bracketed localized gloss that the candidate's
// title doesn't, so matching also tries the query without it. A stripped
// variant only counts on an *exact* match (see considerTitle in
// scoreCandidateWithVariants): it is short enough to land inside an unrelated
// title and score well through textSimilarity's containment fast-path.
QList<QueryTitleVariant> queryTitleVariants(const QString &title, MatchPolicy policy)
{
    QList<QueryTitleVariant> variants{{titleForPolicy(title, policy), false}};
    QString main;
    if (splitTrailingGloss(title, &main) && !main.isEmpty()) {
        variants.append({titleForPolicy(main, policy), true});
    }
    return variants;
}

// Computed once per query, not once per candidate: the variants depend only on
// query.title and policy, and the regexes behind them add up over a large index.
QList<QueryTitleVariant> normalizedQueryTitleVariants(const QString &title, MatchPolicy policy)
{
    QList<QueryTitleVariant> normalized;
    for (const auto &variant : queryTitleVariants(title, policy)) {
        normalized.append({normalizeSearchText(variant.text), variant.isGlossStripped});
    }
    return normalized;
}

// Whitespace, "/" and "-" only. Deliberately not cleanArtists' separators:
// those split artist fields, these split titles (DESIGN.md decision 66).
QStringList titleStripTokens(const QString &title)
{
    static const QRegularExpression separator(QStringLiteral(R"([\s/\-]+)"));
    return title.split(separator, Qt::SkipEmptyParts);
}

// DESIGN.md decision 66: every way to split `title`'s tokens into a leading
// remainder plus a trailing run that exactly names one of
// `cleanedCandidateArtists` (already cleanArtists()-ed by the caller). Not a
// partial match, or "浴火" would match an artist "浴火者乐队". Not just the
// longest trailing run either: for query "A B C" against title "A B" with
// artists ["C", "B C"], the shorter tail is the correct strip. The extra
// remainders do no harm, since one only counts on an exact title match. A
// remainder always keeps the first token, so a title that is nothing but the
// artist name yields none.
QStringList artistStrippedTitleVariants(const QString &title, const QStringList &cleanedCandidateArtists)
{
    QStringList remainders;
    if (cleanedCandidateArtists.isEmpty()) {
        return remainders;
    }
    const QStringList tokens = titleStripTokens(title);
    for (qsizetype splitAt = 1; splitAt < tokens.size(); ++splitAt) {
        const QString normalizedTail = normalizeSearchText(tokens.mid(splitAt).join(QLatin1Char(' ')));
        if (cleanedCandidateArtists.contains(normalizedTail)) {
            remainders.append(tokens.mid(0, splitAt).join(QLatin1Char(' ')));
        }
    }
    return remainders;
}

// Scores one candidate against query-side variants the caller has already
// normalized, so that rankCandidates computes them once for the whole pool (see
// normalizedQueryTitleVariants).
ScoreBreakdown scoreCandidateWithVariants(const TrackQuery &query, const Candidate &candidate, MatchPolicy policy,
                                         const QList<QueryTitleVariant> &normalizedQueryVariants)
{
    ScoreBreakdown score;
    score.versionPolicyApplied = policy == MatchPolicy::PreserveVersions;
    QStringList candidateTitles{candidate.title};
    candidateTitles.append(candidate.alternateTitles);
    score.versionTier = policy == MatchPolicy::PreserveVersions
        ? classifyCandidateVersions(query.title, candidateTitles)
        : VersionTier::Normal;
    // Also used for score.artists below, so the regex pass runs only once.
    const QStringList cleanedCandidateArtists = cleanArtists(candidate.artists);
    // The artist-stripped variants need the candidate's own artist list
    // (DESIGN.md decision 66), so unlike normalizedQueryVariants they cannot be
    // computed once for the whole pool.
    QList<QueryTitleVariant> variants = normalizedQueryVariants;
    for (const auto &remainder :
         artistStrippedTitleVariants(titleForPolicy(query.title, policy), cleanedCandidateArtists)) {
        // Designated initializers, so that swapping the two flags takes a wrong
        // name and not just two reordered bools.
        variants.append({.text = normalizeSearchText(remainder), .isGlossStripped = false, .isArtistStripped = true});
    }
    // The best title score with no stripping on either side (decisions 66 and
    // 70), tracked alongside the overall best below, and whether it came via an
    // alternateTitle -- see nonStrippedMatchAloneIsAcceptable.
    double titleWithoutStrip = 0;
    bool titleWithoutStripViaAlternate = false;
    auto considerTitle = [&](const QString &title, bool alternate) {
        // DESIGN.md decision 70: some providers (QQ) append a translation to
        // the candidate's own title, so each candidate-side title is tried both
        // as it is and with its trailing gloss stripped.
        struct CandidateTitleForm {
            QString text;
            bool isCandidateGlossStripped = false;
        };
        QList<CandidateTitleForm> candidateForms{
            {normalizeSearchText(titleForPolicy(title, policy)), false}};
        QString candidateGlossMain;
        if (splitTrailingGloss(title, &candidateGlossMain) && !candidateGlossMain.isEmpty()) {
            candidateForms.append({normalizeSearchText(titleForPolicy(candidateGlossMain, policy)), true});
        }
        for (const auto &candidateForm : candidateForms) {
            for (const auto &queryVariant : variants) {
                const double titleScore = textSimilarity(queryVariant.text, candidateForm.text);
                const bool queryVariantIsStripped = queryVariant.isGlossStripped || queryVariant.isArtistStripped;
                if (!queryVariantIsStripped && !candidateForm.isCandidateGlossStripped
                    && titleScore > titleWithoutStrip) {
                    titleWithoutStrip = titleScore;
                    titleWithoutStripViaAlternate = alternate;
                }
                // A stripped path only counts on an exact match (see
                // queryTitleVariants): a partial one is unsafe to let through
                // at all, not just unsafe to rank first.
                const bool pathIsStripped = queryVariantIsStripped || candidateForm.isCandidateGlossStripped;
                if (pathIsStripped && titleScore < 1.0) {
                    continue;
                }
                // On a tie, prefer the path without a strip: the duration gates
                // assume "this match only holds because a variant got
                // substituted in", which an equally good plain path disproves.
                // A strict ">" alone would keep whichever was visited first.
                const bool currentWinnerIsStripped = score.titleViaGlossVariant || score.titleViaArtistStrip
                    || score.titleViaCandidateGloss;
                const bool prefersPlainOnTie = titleScore == score.title
                    && currentWinnerIsStripped && !pathIsStripped;
                if (titleScore > score.title || prefersPlainOnTie) {
                    score.title = titleScore;
                    score.titleViaAlternate = alternate;
                    score.titleViaGlossVariant = queryVariant.isGlossStripped;
                    score.titleViaArtistStrip = queryVariant.isArtistStripped;
                    score.titleViaCandidateGloss = candidateForm.isCandidateGlossStripped;
                }
            }
        }
    };
    considerTitle(candidate.title, false);
    // Alternate titles (e.g. netease transNames) are extra evidence, not a
    // lowered bar: they can only raise score.title, by the same textSimilarity
    // used for the primary title, and only the best of all of them counts.
    for (const auto &alternate : candidate.alternateTitles) {
        considerTitle(alternate, true);
    }
    score.titleWithoutStrip = titleWithoutStrip;
    score.titleWithoutStripViaAlternate = titleWithoutStripViaAlternate;
    score.artists = artistSimilarity(cleanArtists(query.artists), cleanedCandidateArtists);
    score.album = textSimilarity(normalizeSearchText(query.album), normalizeSearchText(candidate.album));
    score.durationComparable = query.lengthMs > 0 && candidate.lengthMs > 0;
    score.durationDifferenceMs = score.durationComparable ? qAbs(query.lengthMs - candidate.lengthMs) : 0;
    if (query.lengthMs <= 0 || candidate.lengthMs <= 0) {
        score.duration = 0.5;
    } else if (score.durationDifferenceMs <= 2000) {
        score.duration = 1.0 - static_cast<double>(score.durationDifferenceMs) / 20000.0;
    } else {
        score.duration = std::max(0.0, 0.9 - static_cast<double>(score.durationDifferenceMs - 2000) / 15000.0);
    }
    score.total = score.title * kTitleWeight + score.artists * kArtistsWeight
        + score.album * kAlbumWeight + score.duration * kDurationWeight;
    if (score.versionTier == VersionTier::Conflict) {
        score.rejectionReason = QStringLiteral("version-conflict");
    }
    return score;
}

} // namespace

QString normalizeSearchText(QString text)
{
    // static: called for every field of every candidate; hottest path in the
    // matcher.
    static const QRegularExpression nonWordRun(QStringLiteral(R"([^\p{L}\p{N}]+)"));
    text = text.normalized(QString::NormalizationForm_KC).toCaseFolded();
    text.replace(nonWordRun, QStringLiteral(" "));
    return text.simplified();
}

QString cleanTitle(QString title)
{
    static const QRegularExpression versionSuffix(
        QStringLiteral(R"(\s*[\(（\[【].{0,30}()") + cleanTitleVersionMarkerPattern()
            + QStringLiteral(R"().{0,20}[\)）\]】]\s*$)"),
        QRegularExpression::CaseInsensitiveOption);
    title.remove(versionSuffix);
    return title.simplified();
}

// A trailing parenthetical with no known version marker is read as a localized
// alias of the same song ("青さは止んだ (青春已逝)"), not as evidence of a
// different recording. One that carries a marker is left alone: cleanTitle
// already strips those under MatchPolicy::Default, and
// MatchPolicy::PreserveVersions must keep them (decision 54). "Version marker"
// is the union of versionEvidence()'s table and cleanTitle's own words, because
// the guard errs toward not stripping: a missed strip only costs a not-found, a
// wrong one can select the wrong version.
bool splitTrailingGloss(const QString &title, QString *main)
{
    static const QRegularExpression pattern(
        QStringLiteral(R"(^(.*?)\s*[\(（\[【]([^()（）\[\]【】]{1,60})[\)）\]】]\s*$)"));
    static const QRegularExpression cleanTitleMarker(cleanTitleVersionMarkerPattern(),
                                                     QRegularExpression::CaseInsensitiveOption);
    // Fast-reject before the regex: its lazy head makes a bracket-free title,
    // the common case, backtrack to the very end before failing. Exactly
    // equivalent to a no-match, because the pattern's tail requires one of these
    // brackets followed only by whitespace, and isSpace() trims everything its
    // `\s` can match.
    static const QString closingBrackets = QStringLiteral(")）]】");
    qsizetype end = title.size();
    while (end > 0 && title.at(end - 1).isSpace()) {
        --end;
    }
    if (end == 0 || !closingBrackets.contains(title.at(end - 1))) {
        return false;
    }
    const auto match = pattern.match(title);
    if (!match.hasMatch()) {
        return false;
    }
    const QString bracketContent = match.captured(2);
    if (versionEvidence(bracketContent).isExplicit() || bracketContent.contains(cleanTitleMarker)) {
        return false;
    }
    if (main) *main = match.captured(1).trimmed();
    return true;
}

QStringList cleanArtists(const QStringList &artists)
{
    QStringList result;
    static const QRegularExpression separator(QStringLiteral(R"(\s*(?:/|／|、|;|；|\||&|feat\.?|ft\.?)\s*)"),
                                              QRegularExpression::CaseInsensitiveOption);
    // netease commonly stores one performer as "primary name (native-script
    // alias)", e.g. "BTS (防弹少年团)". Both name the same performer, but
    // normalizeSearchText would fold them into one blob that matches neither
    // name well (see DESIGN.md decision 44).
    static const QRegularExpression trailingAlias(QStringLiteral(R"(^(.+?)[\(（]([^()（）]+)[\)）]\s*$)"));
    for (const auto &rawArtist : artists) {
        QStringList expanded;
        if (const auto match = trailingAlias.match(rawArtist); match.hasMatch()) {
            expanded.append(match.captured(1));
            expanded.append(match.captured(2));
        } else {
            expanded.append(rawArtist);
        }
        for (const auto &name : expanded) {
            for (const auto &part : name.split(separator, Qt::SkipEmptyParts)) {
                const auto normalized = normalizeSearchText(part);
                if (!normalized.isEmpty() && !result.contains(normalized)) {
                    result.append(normalized);
                }
            }
        }
    }
    return result;
}

QString searchKeywords(const TrackQuery &query)
{
    // A bracketed localized gloss isn't part of the recording's own title, so
    // leaving it in the search string can drag in unrelated results. This is a
    // secondary cleanup; what rescues the bilingual title match itself is
    // scoreCandidate's query variants.
    QString main;
    QString title = query.title;
    if (splitTrailingGloss(query.title, &main) && !main.isEmpty()) {
        title = main;
    }
    const QString cleanedTitle = cleanTitle(title);
    QStringList parts{cleanedTitle};
    parts.append(query.artists);
    // Compare against cleanedTitle, the title actually placed in parts, not the
    // raw query.title: an album equal to the *stripped* title must not be added
    // a second time.
    if (!query.album.trimmed().isEmpty() && normalizeSearchText(query.album) != normalizeSearchText(cleanedTitle)) {
        parts.append(query.album);
    }
    return parts.join(QLatin1Char(' ')).simplified();
}

ScoreBreakdown scoreCandidate(const TrackQuery &query, const Candidate &candidate,
                              MatchPolicy policy)
{
    return scoreCandidateWithVariants(query, candidate, policy,
                                      normalizedQueryTitleVariants(query.title, policy));
}

QList<RankedCandidate> rankCandidates(const TrackQuery &query, const QList<Candidate> &candidates,
                                      MatchPolicy policy)
{
    // Computed once for the whole candidate pool, not once per candidate
    // via scoreCandidate -- see normalizedQueryTitleVariants.
    const auto normalizedQueryVariants = normalizedQueryTitleVariants(query.title, policy);
    QList<RankedCandidate> ranked;
    ranked.reserve(candidates.size());
    for (const auto &candidate : candidates) {
        ranked.append({candidate, scoreCandidateWithVariants(query, candidate, policy, normalizedQueryVariants)});
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto &left, const auto &right) {
        if (left.score.versionTier != right.score.versionTier) {
            return tierOrder(left.score.versionTier) < tierOrder(right.score.versionTier);
        }
        if (left.score.total != right.score.total) {
            return left.score.total > right.score.total;
        }
        return left.score.durationDifferenceMs < right.score.durationDifferenceMs;
    });
    return ranked;
}

bool isAcceptableMatch(const RankedCandidate &candidate)
{
    return candidate.score.versionTier != VersionTier::Conflict
        && candidate.score.title >= kTitleAcceptanceThreshold && candidate.score.total >= kTotalAcceptanceThreshold
        && passesGlossVariantGate(candidate) && passesArtistStripGate(candidate)
        && passesCandidateGlossGate(candidate);
}

std::optional<RankedCandidate> chooseMatch(const QList<RankedCandidate> &ranked, bool allowLocalizedFallback)
{
    if (ranked.isEmpty()) {
        return std::nullopt;
    }
    if (ranked.first().score.versionPolicyApplied) {
        for (const auto tier : {VersionTier::Normal, VersionTier::OneSided}) {
            for (const auto &candidate : ranked) {
                if (candidate.score.versionTier == tier
                    && isAcceptableMatch(candidate) && passesAliasArtistGate(candidate)) {
                    return candidate;
                }
            }
        }
    } else {
        // A gate disqualifies a candidate, so skip past it and keep looking. A
        // failed *threshold* stops the primary path instead: ranking is by
        // total, so the first gate-passing candidate can fail the title bar
        // alone, and looking further down would accept a same-artist neighbor
        // -- wrong lyrics instead of none (decision 65). break rather than
        // return, because the localized fallback below is an independent way of
        // finding a match (decision 45).
        for (const auto &candidate : ranked) {
            if (!passesAliasArtistGate(candidate) || !passesGlossVariantGate(candidate)
                || !passesArtistStripGate(candidate) || !passesCandidateGlossGate(candidate)) {
                continue;
            }
            if (isAcceptableMatch(candidate)) {
                return candidate;
            }
            break;
        }
    }
    if (!allowLocalizedFallback) {
        return std::nullopt;
    }
    // A pool of one or two candidates makes "unique" free -- exactly the case
    // where the evidence is weakest (decision 45).
    if (ranked.size() < 3) {
        return std::nullopt;
    }
    QList<RankedCandidate> survivors;
    for (const auto &item : ranked) {
        if (item.score.versionPolicyApplied
            && item.score.versionTier == VersionTier::Conflict) {
            continue;
        }
        // The fallback's own uniqueness window, much tighter than
        // scoreCandidate's best tier (DESIGN.md decision 45): genuine matches
        // agree almost to the millisecond, while a wider window would let a
        // same-artist neighbor pass for the real song once the real one has been
        // filtered out by this same gate.
        if (item.score.artists >= 0.9 && item.score.durationComparable && item.score.durationDifferenceMs <= 250) {
            survivors.append(item);
        }
    }
    if (survivors.isEmpty()) {
        return std::nullopt;
    }
    // Netease routinely lists the same song under several track ids; dedupe
    // by (title, artists) before counting "unique" (decision 45), otherwise a
    // genuine match gets rejected as ambiguous against itself.
    QHash<QString, QList<RankedCandidate>> groups;
    for (const auto &item : survivors) {
        const QString key = normalizeSearchText(cleanTitle(item.candidate.title)) + QLatin1Char('\x1f')
            + cleanArtists(item.candidate.artists).join(QLatin1Char('/'));
        groups[key].append(item);
    }
    if (groups.size() != 1) {
        return std::nullopt;
    }
    const auto groupIt = groups.constBegin();
    const auto &group = groupIt.value();
    const auto best = std::min_element(group.begin(), group.end(), [](const auto &left, const auto &right) {
        return left.score.durationDifferenceMs < right.score.durationDifferenceMs;
    });
    // No passesAliasArtistGate call here: every survivor already cleared a
    // stricter artist bar above.
    return *best;
}

QString candidateRejectionReason(const RankedCandidate &candidate)
{
    if (!candidate.score.rejectionReason.isEmpty()) {
        return candidate.score.rejectionReason;
    }
    if (candidate.score.title < kTitleAcceptanceThreshold) {
        return QStringLiteral("title-threshold");
    }
    if (candidate.score.total < kTotalAcceptanceThreshold) {
        return QStringLiteral("total-threshold");
    }
    if (!passesAliasArtistGate(candidate)) {
        return QStringLiteral("alias-artist-threshold");
    }
    if (!passesGlossVariantGate(candidate)) {
        // Two reasons, because only one of them is actionable (DESIGN.md
        // decision 33): a known duration outside the window is very likely a
        // different recording, while an unknown one (a local .lrc with no
        // [length:] tag, say) can be fixed by adding it.
        return candidate.score.durationComparable
            ? QStringLiteral("gloss-duration-threshold")
            : QStringLiteral("gloss-duration-unknown");
    }
    if (!passesArtistStripGate(candidate)) {
        // Same split as the gloss gate above (DESIGN.md decision 66).
        return candidate.score.durationComparable
            ? QStringLiteral("artist-strip-duration-threshold")
            : QStringLiteral("artist-strip-duration-unknown");
    }
    if (!passesCandidateGlossGate(candidate)) {
        // The artist floor has its own reason and is checked first (DESIGN.md
        // decision 70): this gate can fail on it with a duration that is fine,
        // and blaming the duration would misdirect the user.
        if (candidate.score.artists < kAliasArtistThreshold) {
            return QStringLiteral("candidate-gloss-artist-threshold");
        }
        return candidate.score.durationComparable
            ? QStringLiteral("candidate-gloss-duration-threshold")
            : QStringLiteral("candidate-gloss-duration-unknown");
    }
    return QString();
}

QString explainMatch(const TrackQuery &query, const QList<Candidate> &candidates,
                     bool allowLocalizedFallback, bool platformKnown, MatchPolicy policy)
{
    QString explanation;
    QTextStream stream(&explanation);
    // Every query-side title actually tried, not just cleanTitle's output, so
    // that the diagnostic cannot disagree with what was scored (DESIGN.md
    // decision 46). The artist-stripped (decision 66) and candidate-side gloss
    // variants (decision 70) depend on a specific candidate, so they cannot be
    // listed once per query; they show up as titleVia= on the ranked line.
    QStringList titleVariantTexts;
    for (const auto &variant : queryTitleVariants(query.title, policy)) {
        titleVariantTexts.append(variant.text);
    }
    stream << "raw title: " << query.title << '\n'
           << "raw artists: " << query.artists.join(QStringLiteral(" / ")) << '\n'
           << "query length: " << (query.lengthMs > 0 ? QString::number(query.lengthMs) : QStringLiteral("unknown"))
           << '\n'
           << "title variants: " << titleVariantTexts.join(QStringLiteral(" | ")) << '\n'
           << "clean artists: " << cleanArtists(query.artists).join(QStringLiteral(" / ")) << '\n'
           << "keywords: " << searchKeywords(query) << '\n';
    // Three independent axes, in any combination: which candidate-side title
    // won, which query-side variant won (gloss and artist-strip exclude each
    // other), and whether the winning candidate-side title was itself
    // gloss-stripped (DESIGN.md decision 70). Joined from the parts that apply,
    // because enumerating the combinations multiplies with every axis.
    auto titleViaLabel = [](const ScoreBreakdown &score) {
        QStringList parts;
        if (score.titleViaAlternate) {
            parts.append(QStringLiteral("alias"));
        }
        if (score.titleViaGlossVariant) {
            parts.append(QStringLiteral("gloss"));
        } else if (score.titleViaArtistStrip) {
            parts.append(QStringLiteral("artist-strip"));
        }
        if (score.titleViaCandidateGloss) {
            parts.append(QStringLiteral("candidate-gloss"));
        }
        if (parts.isEmpty()) {
            return QStringLiteral("title");
        }
        return parts.join(QLatin1Char('+'));
    };
    const auto ranked = rankCandidates(query, candidates, policy);
    bool anyStrippedVariantDurationUnknown = false;
    for (qsizetype index = 0; index < ranked.size(); ++index) {
        const auto &item = ranked[index];
        stream << index + 1 << ". [" << item.candidate.trackId << "] " << item.candidate.title
               << " — " << item.candidate.artists.join(QStringLiteral(" / "))
               << " total=" << QString::number(item.score.total, 'f', 3)
               << " title=" << QString::number(item.score.title, 'f', 3)
               << " artists=" << QString::number(item.score.artists, 'f', 3)
               << " album=" << QString::number(item.score.album, 'f', 3)
               << " duration=" << QString::number(item.score.duration, 'f', 3)
               << " deltaMs=" << item.score.durationDifferenceMs
               << " titleVia=" << titleViaLabel(item.score);
        // Decision 66: without these two fields a stripped win gives no visible
        // reason why the duration gate did or didn't block it. This calls the
        // gates' own function, not nonStrippedMatchAloneIsAcceptable: with a
        // known duration that is not what decides, and the line would disagree
        // with the real decision (decision 46).
        if (item.score.titleViaGlossVariant || item.score.titleViaArtistStrip
            || item.score.titleViaCandidateGloss) {
            // The post-switch "required" must keep agreeing with
            // passesStrippedVariantDurationGate's `return false`; see its
            // comment.
            const auto durationGateLabel = [](StrippedVariantDurationGateOutcome outcome) {
                switch (outcome) {
                case StrippedVariantDurationGateOutcome::WithinWindow:
                    return QStringLiteral("within-window");
                case StrippedVariantDurationGateOutcome::OutsideWindow:
                    return QStringLiteral("outside-window");
                case StrippedVariantDurationGateOutcome::Bypassed:
                    return QStringLiteral("bypassed");
                case StrippedVariantDurationGateOutcome::Required:
                    return QStringLiteral("required");
                }
                return QStringLiteral("required");
            };
            stream << " plainTitle=" << QString::number(item.score.titleWithoutStrip, 'f', 3)
                   << " durationGate=" << durationGateLabel(strippedVariantDurationGateOutcome(item.score));
        }
        stream << " versionTier="
               << (item.score.versionTier == VersionTier::Normal
                       ? QStringLiteral("normal")
                       : item.score.versionTier == VersionTier::OneSided
                           ? QStringLiteral("one-sided") : QStringLiteral("conflict"));
        // Single source of truth for the classification, shared with
        // Resolver's "search ... rejected=" log field -- keeps the two from
        // drifting apart (see candidateRejectionReason()).
        const QString rejectionReason = candidateRejectionReason(item);
        if (!rejectionReason.isEmpty()) {
            stream << " rejected=" << rejectionReason;
        }
        if (rejectionReason == QStringLiteral("gloss-duration-unknown")
            || rejectionReason == QStringLiteral("artist-strip-duration-unknown")
            || rejectionReason == QStringLiteral("candidate-gloss-duration-unknown")) {
            anyStrippedVariantDurationUnknown = true;
        }
        stream << '\n';
    }
    // --explain has no MPRIS state to read a length from, so an unknown query
    // length is common here, and a *-duration-unknown rejection may not reflect
    // what the daemon would decide at runtime.
    if (anyStrippedVariantDurationUnknown && query.lengthMs <= 0) {
        stream << "note: no query length was provided (see \"query length: unknown\" above); "
                  "pass --length-ms to check whether a known length would change a "
                  "gloss-duration-unknown, artist-strip-duration-unknown or "
                  "candidate-gloss-duration-unknown result above. "
                  "The daemon itself always has one, read from MPRIS." << '\n';
    }
    const auto fallbackChoice = chooseMatch(ranked, true);
    if (platformKnown) {
        const auto chosen = chooseMatch(ranked, allowLocalizedFallback);
        stream << "selected: " << (chosen ? chosen->candidate.trackId : QStringLiteral("none")) << '\n';
        const QString chosenId = chosen ? chosen->candidate.trackId : QString();
        const QString fallbackId = fallbackChoice ? fallbackChoice->candidate.trackId : QString();
        if (chosenId != fallbackId) {
            stream << "would-select-with-fallback: "
                   << (fallbackChoice ? fallbackChoice->candidate.trackId : QStringLiteral("none")) << '\n';
        }
    } else {
        stream << "would-select-with-fallback: "
               << (fallbackChoice ? fallbackChoice->candidate.trackId : QStringLiteral("none")) << '\n';
    }
    return explanation;
}

} // namespace PlasmaLyrics
