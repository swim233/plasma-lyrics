#include "visibilitypolicy.h"

#include <time.h>

VisibilityPolicy::VisibilityPolicy(QObject *parent)
    : VisibilityPolicy(&VisibilityPolicy::monotonicNowMs, parent)
{
}

VisibilityPolicy::VisibilityPolicy(std::function<qint64()> clock, QObject *parent)
    : QObject(parent)
    , m_clock(std::move(clock))
{
    m_hideTimer.setSingleShot(true);
    connect(&m_hideTimer, &QTimer::timeout, this, [this] { setShouldBeVisible(false); });
}

qint64 VisibilityPolicy::monotonicNowMs()
{
    timespec value{};
    clock_gettime(CLOCK_MONOTONIC, &value);
    return static_cast<qint64>(value.tv_sec) * 1000 + value.tv_nsec / 1000000;
}

bool VisibilityPolicy::serviceAvailable() const { return m_serviceAvailable; }
bool VisibilityPolicy::stale() const { return m_stale; }
QString VisibilityPolicy::playbackStatus() const { return m_playbackStatus; }
QString VisibilityPolicy::trackTitle() const { return m_trackTitle; }
QString VisibilityPolicy::lyricState() const { return m_lyricState; }
bool VisibilityPolicy::determined() const { return m_determined; }
bool VisibilityPolicy::enabled() const { return m_enabled; }
bool VisibilityPolicy::hideNonMusic() const { return m_hideNonMusic; }
int VisibilityPolicy::delayMs() const { return m_delayMs; }
bool VisibilityPolicy::shouldBeVisible() const { return m_shouldBeVisible; }

bool VisibilityPolicy::idle() const
{
    // Same underlying condition LyricsView.qml's effectiveText falls back to
    // idleText on: a title can go empty before playbackStatus catches up to
    // Stopped, and the two must agree on it. Not an exact mirror: LyricsView
    // tests lyricState for searching/not-found/no-lyric *before* this
    // condition, so one of those states combined with Stopped could still show
    // text while this already calls it hide-worthy.
    return m_playbackStatus == QStringLiteral("Stopped") || m_trackTitle.isEmpty();
}

bool VisibilityPolicy::filtered() const
{
    return m_lyricState == QStringLiteral("filtered");
}

void VisibilityPolicy::setServiceAvailable(bool value)
{
    if (m_serviceAvailable == value) return;
    m_serviceAvailable = value;
    Q_EMIT serviceAvailableChanged();
    evaluate();
}

void VisibilityPolicy::setStale(bool value)
{
    if (m_stale == value) return;
    m_stale = value;
    Q_EMIT staleChanged();
    evaluate();
}

void VisibilityPolicy::setPlaybackStatus(const QString &value)
{
    if (m_playbackStatus == value) return;
    m_playbackStatus = value;
    Q_EMIT playbackStatusChanged();
    evaluate();
}

void VisibilityPolicy::setTrackTitle(const QString &value)
{
    if (m_trackTitle == value) return;
    m_trackTitle = value;
    Q_EMIT trackTitleChanged();
    evaluate();
}

void VisibilityPolicy::setLyricState(const QString &value)
{
    if (m_lyricState == value) return;
    m_lyricState = value;
    Q_EMIT lyricStateChanged();
    evaluate();
}

void VisibilityPolicy::setDetermined(bool value)
{
    if (m_determined == value) return;
    const bool becameDetermined = value && !m_determined;
    m_determined = value;
    Q_EMIT determinedChanged();
    // Happens at most once (LyricSource::determined never goes back to false),
    // and is the one change that must bypass the buffer: see
    // evaluateColdStart().
    if (becameDetermined) {
        evaluateColdStart();
    } else {
        evaluate();
    }
}

void VisibilityPolicy::setEnabled(bool value)
{
    if (m_enabled == value) return;
    m_enabled = value;
    Q_EMIT enabledChanged();
    evaluate();
}

void VisibilityPolicy::setHideNonMusic(bool value)
{
    if (m_hideNonMusic == value) return;
    m_hideNonMusic = value;
    Q_EMIT hideNonMusicChanged();
    evaluate();
}

void VisibilityPolicy::setDelayMs(int value)
{
    if (m_delayMs == value) return;
    m_delayMs = value;
    Q_EMIT delayMsChanged();
    evaluate();
}

void VisibilityPolicy::setShouldBeVisible(bool value)
{
    if (m_shouldBeVisible == value) return;
    m_shouldBeVisible = value;
    Q_EMIT shouldBeVisibleChanged();
}

void VisibilityPolicy::stopHideTimer()
{
    m_hideTimer.stop();
    m_armedDeadlineMs = -1;
}

void VisibilityPolicy::evaluateColdStart()
{
    // DESIGN.md decision 40: the first determination lands at once in
    // whichever direction it goes, with no timer. Applying the buffer here
    // would show the widget on every login or daemon restart only to fade it
    // out again. QML gates the fade animation itself on having passed this
    // first determination (see main.qml).
    stopHideTimer();
    // Tracked even with auto-hide off: a later toggle of the master switch
    // measures the buffer from this baseline (see evaluate()).
    const bool rawHideWorthy = m_serviceAvailable && !m_stale && (idle() || filtered());
    m_hideWorthySinceMs = rawHideWorthy ? m_clock() : -1;

    // The first output check, as in evaluate(), which explains why.
    if (!m_enabled) {
        setShouldBeVisible(true);
        return;
    }
    const bool wantsHidden = rawHideWorthy && (idle() || (filtered() && m_hideNonMusic));
    setShouldBeVisible(!wantsHidden);
}

void VisibilityPolicy::evaluate()
{
    // Tracked independently of m_enabled and m_hideNonMusic: decision 40's
    // buffer counts the time since the hide condition became true, so
    // switching either on after a long wait must hide at once rather than
    // start a fresh buffer. An undetermined instance resets the timestamp:
    // none of the tracked properties carry real information yet.
    const bool rawHideWorthy = m_determined
        && m_serviceAvailable && !m_stale && (idle() || filtered());
    if (rawHideWorthy) {
        if (m_hideWorthySinceMs < 0) {
            m_hideWorthySinceMs = m_clock();
        }
    } else {
        m_hideWorthySinceMs = -1;
    }

    // Has to be the first *output* check, ahead of the undetermined branch:
    // "undetermined behaves as hidden" exists only to stop the *feature* from
    // flashing content it is about to fade out. With auto-hide off (the
    // default, decision 40) a check placed after it would let the instance
    // flash HiddenStatus for the one event-loop turn before LyricSource's
    // first reload() completes.
    if (!m_enabled) {
        stopHideTimer();
        setShouldBeVisible(true);
        return;
    }

    if (!m_determined) {
        // Behaves as hidden, with no timer running. The other five inputs
        // cannot tell this state from a confirmed-unavailable daemon, which
        // must never hide (see LyricSource::setDetermined()'s comment).
        stopHideTimer();
        setShouldBeVisible(false);
        return;
    }

    if (!rawHideWorthy) {
        stopHideTimer();
        setShouldBeVisible(true);
        return;
    }

    const bool wantsHidden = idle() || (filtered() && m_hideNonMusic);
    if (!wantsHidden) {
        stopHideTimer();
        setShouldBeVisible(true);
        return;
    }

    if (!m_shouldBeVisible) {
        // Already hidden; nothing left to buffer or animate.
        return;
    }

    const qint64 deadlineMs = m_hideWorthySinceMs + m_delayMs;
    const qint64 remainingMs = deadlineMs - m_clock();
    if (remainingMs <= 0) {
        stopHideTimer();
        setShouldBeVisible(false);
        return;
    }
    // Re-arm only when the deadline itself moved, e.g. delayMs changed
    // mid-buffer. Any other change while buffering (idle -> filtered, which
    // share one buffer per decision 40, or hideNonMusic notifying while the
    // reason is idle) must not restart an already-correct countdown.
    if (!m_hideTimer.isActive() || m_armedDeadlineMs != deadlineMs) {
        m_hideTimer.start(static_cast<int>(remainingMs));
        m_armedDeadlineMs = deadlineMs;
    }
}
