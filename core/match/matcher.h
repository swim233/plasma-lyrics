#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

namespace PlasmaLyrics {

struct TrackQuery {
    QString title;
    QStringList artists;
    QString album;
    qint64 lengthMs = 0;
    // Music-service ids only.  mpris:trackid must never be put here.
    QHash<QString, QStringList> platformIds;
    // Used only by local providers for an audio-file sidecar. Network
    // providers deliberately ignore it.
    QString mediaSrc;
};

struct Candidate {
    QString trackId;
    QString title;
    QStringList artists;
    QString album;
    qint64 lengthMs = 0;
    QStringList alternateTitles;   // this track's other known titles (netease transNames)
    // Provider-private content locator.  trackId remains the stable key used
    // for preferences, mappings, cached lyrics and offsets.
    QString contentId;
    QHash<QString, QStringList> platformIds;
    QStringList authors;
};

enum class MatchPolicy {
    Default,
    PreserveVersions,
};

enum class VersionTier {
    Normal,
    OneSided,
    Conflict,
};

struct ScoreBreakdown {
    double title = 0;
    double artists = 0;
    double album = 0;
    double duration = 0;
    double total = 0;
    qint64 durationDifferenceMs = 0;
    bool titleViaAlternate = false;   // true when an alternateTitles entry beat the primary title
    // true when the winning query-side title was a gloss-stripped variant (see
    // splitTrailingGloss). It then matches a *shortened* form of the query,
    // which a different track by the same artist can also do -- see
    // passesGlossVariantGate.
    bool titleViaGlossVariant = false;
    // true when the winning query-side title had a trailing run of tokens
    // removed that exactly names one of the candidate's own artists (DESIGN.md
    // decision 66), e.g. "Song Artist Name" against title "Song" with artists
    // ["Artist Name"]. Unlike titleViaGlossVariant it depends on the candidate,
    // not on the query alone. See passesArtistStripGate.
    bool titleViaArtistStrip = false;
    // What score.title would be with no stripping on either side, whichever
    // variant actually won. Tells "this candidate only cleared the acceptance
    // bars because of a strip" (duration corroboration required) from "a strip
    // scored higher, but the plain match would have cleared them anyway" (not
    // required) -- see DESIGN.md decision 66.
    double titleWithoutStrip = 0;
    // Whether titleWithoutStrip came from an alternateTitle. Tracked separately
    // from titleViaAlternate, which describes the winner: a strip on the
    // *primary* title can win while the only qualifying plain path went through
    // an alternateTitle, and passesAliasArtistGate's bar (decision 45) still has
    // to apply to that path.
    bool titleWithoutStripViaAlternate = false;
    // true when the winning match came from stripping a trailing gloss off the
    // CANDIDATE's own title or alternateTitle, e.g. "惑星ループ (行星循环)" against
    // a query of "惑星ループ" (QQ appends a Chinese translation to non-Chinese
    // tracks; DESIGN.md decision 70). Independent of titleViaGlossVariant: both
    // can be true at once. See passesCandidateGlossGate.
    bool titleViaCandidateGloss = false;
    bool durationComparable = false;  // true when both sides had a known length (query and candidate)
    VersionTier versionTier = VersionTier::Normal;
    bool versionPolicyApplied = false;
    QString rejectionReason;
};

struct RankedCandidate {
    Candidate candidate;
    ScoreBreakdown score;
};

QString normalizeSearchText(QString text);
QString cleanTitle(QString title);
// Exposed for direct unit testing of the version-marker guard, not as a
// general-purpose title parser. Returns true and sets *main to title without its
// trailing bracketed gloss ("Song (歌名译名)" -> "Song"); returns false when there
// is no trailing bracket, or its contents carry a version marker.
bool splitTrailingGloss(const QString &title, QString *main);
QStringList cleanArtists(const QStringList &artists);
QString searchKeywords(const TrackQuery &query);
ScoreBreakdown scoreCandidate(const TrackQuery &query, const Candidate &candidate,
                              MatchPolicy policy = MatchPolicy::Default);
QList<RankedCandidate> rankCandidates(const TrackQuery &query, const QList<Candidate> &candidates,
                                      MatchPolicy policy = MatchPolicy::Default);
bool isAcceptableMatch(const RankedCandidate &candidate);
// Picks a usable match out of already-ranked candidates. When
// allowLocalizedFallback is true, a second acceptance path is allowed for
// "title unreadable but artists and duration both line up" cases.
std::optional<RankedCandidate> chooseMatch(const QList<RankedCandidate> &ranked, bool allowLocalizedFallback);
QString explainMatch(const TrackQuery &query, const QList<Candidate> &candidates,
                     bool allowLocalizedFallback, bool platformKnown = true,
                     MatchPolicy policy = MatchPolicy::Default);
// Same rejection classification explainMatch uses for one candidate's
// listing line: the candidate's own rejectionReason if scoreCandidate set
// one (version-conflict), otherwise the first gate or threshold it misses.
// The -threshold suffix alone does NOT say which of the two kinds a reason
// is, and that is the line between "no lyrics" and "the wrong lyrics"
// (decision 65):
//
//   Gate rejections -- chooseMatch's loop does `continue`, skipping this
//   candidate and trying the next one:
//     alias-artist-threshold                  (passesAliasArtistGate)
//     gloss-duration-threshold / -unknown     (passesGlossVariantGate)
//     artist-strip-duration-threshold / -unknown
//                                             (passesArtistStripGate)
//     candidate-gloss-artist-threshold,
//     candidate-gloss-duration-threshold / -unknown
//                                             (passesCandidateGlossGate)
//
//   Acceptance-threshold failures -- chooseMatch's loop does `break`: the
//   ranking is by total, so once the best remaining candidate misses one of
//   these, no lower-ranked one can be a better answer. `break`, not
//   `return`, because the localized fallback (decision 45) is judged separately.
//     title-threshold, total-threshold
//
// The -unknown reasons mean "a duration was not available", which is the
// common case on AMLL and on .lrc files without a [length:] tag; the paired
// -threshold reason means the durations were known and far apart. Empty means
// the candidate would actually be accepted. Callers that only need "why
// didn't the top-ranked candidate win" (e.g. a resolver log line) can call
// this on ranked.first() instead of formatting/parsing explainMatch's text.
QString candidateRejectionReason(const RankedCandidate &candidate);

} // namespace PlasmaLyrics
