#include "frontend/qmlmodule/visibilitypolicy.h"

#include <QTest>
#include <vector>

// DESIGN.md decision 40. Where a scenario means to exercise the bypass,
// `delayMs` is large enough that wrongly taking the buffered path fails the
// assertion instead of passing by accident.
class VisibilityPolicyTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // The six-input truth table, including the "undetermined" row and the
    // service-unavailable exception. determined is set last, after the other
    // five, so every row goes through evaluateColdStart().
    void truthTable()
    {
        struct Row
        {
            const char *name;
            bool serviceAvailable;
            bool stale;
            QString playbackStatus;
            QString trackTitle;
            QString lyricState;
            bool setDetermined; // false = leave at the default (never called)
            bool enabled;
            bool hideNonMusic;
            bool expectedVisible;
        };
        const QString stopped = QStringLiteral("Stopped");
        const QString playing = QStringLiteral("Playing");
        const QString paused = QStringLiteral("Paused");
        const QString ok = QStringLiteral("ok");
        const QString filtered = QStringLiteral("filtered");
        const QString empty;
        const QString song = QStringLiteral("song");
        const QString videoTitle = QStringLiteral("video title");

        const std::vector<Row> rows = {
            {"undetermined stays hidden even though everything else says idle",
             true, false, stopped, empty, ok, false, true, true, false},
            {"undetermined stays hidden even though everything else says playing",
             true, false, playing, song, ok, false, true, true, false},
            {"service unavailable never hides, despite idle + enabled + hideNonMusic",
             false, false, stopped, empty, filtered, true, true, true, true},
            {"stale never hides, despite idle + enabled + hideNonMusic",
             true, true, stopped, empty, filtered, true, true, true, true},
            {"idle + enabled hides",
             true, false, stopped, empty, ok, true, true, true, false},
            {"Stopped alone, with a non-empty title, is also idle",
             true, false, stopped, song, ok, true, true, true, false},
            {"paused with a title is not idle -- stays visible",
             true, false, paused, song, ok, true, true, true, true},
            {"empty title while nominally playing still counts as idle",
             true, false, playing, empty, ok, true, true, true, false},
            {"filtered with hideNonMusic off does not hide",
             true, false, playing, videoTitle, filtered, true, true, false, true},
            {"filtered with hideNonMusic on hides",
             true, false, playing, videoTitle, filtered, true, true, true, false},
            {"master switch off never hides, even while idle",
             true, false, stopped, empty, ok, true, false, true, true},
        };

        for (const auto &row : rows) {
            VisibilityPolicy policy;
            policy.setDelayMs(60000); // must not matter: cold start bypasses it
            policy.setEnabled(row.enabled);
            policy.setHideNonMusic(row.hideNonMusic);
            policy.setServiceAvailable(row.serviceAvailable);
            policy.setStale(row.stale);
            policy.setPlaybackStatus(row.playbackStatus);
            policy.setTrackTitle(row.trackTitle);
            policy.setLyricState(row.lyricState);
            if (row.setDetermined) {
                policy.setDetermined(true);
            }
            QVERIFY2(policy.shouldBeVisible() == row.expectedVisible, row.name);
        }
    }

    // With auto-hide off (the default, DESIGN.md decision 40) every property
    // main.qml binds may equal its C++ default, so each setter returns early
    // and evaluate() has not run when main.qml's Component.onCompleted first
    // reads shouldBeVisible, ahead of LyricSource's deferred first reload().
    // That read has to see "visible", not "hidden" from the undetermined rule
    // below, which protects a feature that here is not even switched on.
    void staysVisibleBeforeAnythingIsEverSet()
    {
        VisibilityPolicy policy;
        QVERIFY(policy.shouldBeVisible());
    }

    void landsHiddenImmediatelyOnColdStart()
    {
        VisibilityPolicy policy;
        policy.setDelayMs(5000);
        policy.setEnabled(true);
        policy.setHideNonMusic(true);
        policy.setServiceAvailable(true);
        policy.setStale(false);
        policy.setPlaybackStatus(QStringLiteral("Stopped"));
        policy.setTrackTitle(QString());
        policy.setLyricState(QStringLiteral("ok"));
        QVERIFY(!policy.shouldBeVisible()); // still undetermined

        policy.setDetermined(true);
        // No QTest::qWait anywhere in this test: the assertion below has to
        // hold synchronously, proving the delay was never applied.
        QVERIFY(!policy.shouldBeVisible());
    }

    void cancelsHideWithinTheBuffer()
    {
        VisibilityPolicy policy;
        policy.setDelayMs(80);
        policy.setEnabled(true);
        policy.setHideNonMusic(true);
        policy.setServiceAvailable(true);
        policy.setStale(false);
        policy.setLyricState(QStringLiteral("ok"));
        policy.setPlaybackStatus(QStringLiteral("Playing"));
        policy.setTrackTitle(QStringLiteral("song"));
        policy.setDetermined(true);
        QVERIFY(policy.shouldBeVisible());

        policy.setPlaybackStatus(QStringLiteral("Stopped")); // starts buffering
        QVERIFY(policy.shouldBeVisible());
        QTest::qWait(30);
        // A new track arrives inside the 80ms buffer: cancel, don't animate.
        policy.setTrackTitle(QStringLiteral("song2"));
        policy.setPlaybackStatus(QStringLiteral("Playing"));
        QVERIFY(policy.shouldBeVisible());

        // Past where the original timer would have fired: a timer merely
        // outrun rather than actually stopped would hide here.
        QTest::qWait(120);
        QVERIFY(policy.shouldBeVisible());
    }

    // Re-arming the hide timer has to react to delayMs changing mid-buffer by
    // exactly the right amount: neither keeping the original deadline nor
    // counting a fresh full delayMs from *now*, which would double-count the
    // time already elapsed.
    void adjustsTheHideDeadlineWhenDelayChangesMidBuffer()
    {
        VisibilityPolicy policy;
        policy.setDelayMs(400);
        policy.setEnabled(true);
        policy.setHideNonMusic(true);
        policy.setServiceAvailable(true);
        policy.setStale(false);
        policy.setLyricState(QStringLiteral("ok"));
        policy.setPlaybackStatus(QStringLiteral("Playing"));
        policy.setTrackTitle(QStringLiteral("song"));
        policy.setDetermined(true);
        QVERIFY(policy.shouldBeVisible());

        policy.setPlaybackStatus(QStringLiteral("Stopped")); // idle begins, t=0
        QTest::qWait(50);
        QVERIFY(policy.shouldBeVisible());

        // The new deadline counts from when idle *began*, so part of it has
        // already elapsed at this call.
        policy.setDelayMs(100);

        QTest::qWait(75); // past the new deadline, short of both wrong ones
        QVERIFY(!policy.shouldBeVisible());
    }

    // Companion to the test above: a property that does not change *why* we
    // are hide-worthy (idle here, so hideNonMusic is irrelevant) still
    // re-evaluates and must leave the deadline exactly where it was.
    // Restarting the timer with a fresh m_delayMs on every evaluate() call
    // would push it out.
    void irrelevantPropertyChangeMidBufferDoesNotMoveTheDeadline()
    {
        VisibilityPolicy policy;
        policy.setDelayMs(150);
        policy.setEnabled(true);
        policy.setHideNonMusic(true);
        policy.setServiceAvailable(true);
        policy.setStale(false);
        policy.setLyricState(QStringLiteral("ok"));
        policy.setPlaybackStatus(QStringLiteral("Playing"));
        policy.setTrackTitle(QStringLiteral("song"));
        policy.setDetermined(true);

        policy.setPlaybackStatus(QStringLiteral("Stopped")); // idle begins, t=0
        QTest::qWait(60);
        QVERIFY(policy.shouldBeVisible());

        // Irrelevant to why we're hiding (the reason is "idle", not
        // "filtered"), but still triggers an evaluate() call.
        policy.setHideNonMusic(false);

        QTest::qWait(70); // ~130ms since idle began: short of the 150ms deadline
        QVERIFY(policy.shouldBeVisible());

        QTest::qWait(40); // ~170ms since idle began: past the original deadline
        QVERIFY(!policy.shouldBeVisible());
    }

    void reversesImmediatelyOnceAlreadyHidden()
    {
        VisibilityPolicy policy;
        policy.setDelayMs(20);
        policy.setEnabled(true);
        policy.setHideNonMusic(true);
        policy.setServiceAvailable(true);
        policy.setStale(false);
        policy.setLyricState(QStringLiteral("ok"));
        policy.setPlaybackStatus(QStringLiteral("Playing"));
        policy.setTrackTitle(QStringLiteral("song"));
        policy.setDetermined(true);

        policy.setPlaybackStatus(QStringLiteral("Stopped"));
        QTRY_VERIFY(!policy.shouldBeVisible()); // buffer elapses for real

        policy.setPlaybackStatus(QStringLiteral("Playing"));
        policy.setTrackTitle(QStringLiteral("song2"));
        // Showing again is never buffered -- this has to be true right away,
        // no QTRY_VERIFY needed.
        QVERIFY(policy.shouldBeVisible());
    }

    // Idle beginning *after* cold start, while auto-hide is still off, must be
    // tracked exactly like idle-already-true-at-cold-start is: cold start here
    // is *playing*, so evaluateColdStart() records nothing, and flipping the
    // switch on later must hide immediately rather than start a fresh buffer.
    // Guards against gating m_hideWorthySinceMs's own bookkeeping behind
    // m_enabled.
    void tracksIdleStartEvenWhileDisabledSoEnablingLaterHidesImmediately()
    {
        qint64 now = 0;
        VisibilityPolicy policy([&now] { return now; });
        policy.setDelayMs(5000);
        policy.setHideNonMusic(true);
        policy.setServiceAvailable(true);
        policy.setStale(false);
        policy.setLyricState(QStringLiteral("ok"));
        policy.setPlaybackStatus(QStringLiteral("Playing"));
        policy.setTrackTitle(QStringLiteral("song"));
        policy.setEnabled(false); // the default, spelled out for clarity
        policy.setDetermined(true); // cold start: playing, not hide-worthy yet
        QVERIFY(policy.shouldBeVisible());

        policy.setPlaybackStatus(QStringLiteral("Stopped")); // idle begins, still disabled
        QVERIFY(policy.shouldBeVisible());

        now += 20000; // far past the 5s delay, still disabled
        policy.setEnabled(true);
        // Hides right away: idle's start was tracked while the switch was off.
        QVERIFY(!policy.shouldBeVisible());
    }

    // The `filtered()` conjunct of evaluate()'s rawHideWorthy. truthTable()
    // only reaches evaluateColdStart()'s copy of that logic, because it calls
    // setDetermined(true) *last*; here "filtered" arrives after it. Without
    // the conjunct a video starting mid-session, after the widget has settled,
    // would never hide it.
    void filteredBecomingTruePostDeterminationHidesAfterTheBuffer()
    {
        VisibilityPolicy policy;
        policy.setDelayMs(20);
        policy.setEnabled(true);
        policy.setHideNonMusic(true);
        policy.setServiceAvailable(true);
        policy.setStale(false);
        policy.setLyricState(QStringLiteral("ok"));
        policy.setPlaybackStatus(QStringLiteral("Playing"));
        policy.setTrackTitle(QStringLiteral("song"));
        policy.setDetermined(true); // cold start: playing + titled, not hide-worthy
        QVERIFY(policy.shouldBeVisible());

        policy.setLyricState(QStringLiteral("filtered")); // post-determination, via evaluate()
        QVERIFY(policy.shouldBeVisible()); // still buffering
        QTRY_VERIFY(!policy.shouldBeVisible()); // buffer elapses for real
    }

    // The `!m_stale` conjunct on the same evaluate() path: stale and idle
    // arrive together after cold start. Decision 40: never hide while
    // !serviceAvailable || stale, and no setting changes that. A daemon crash
    // mid-session typically also makes the last-known playback state look
    // idle, and would otherwise hide LyricsView.qml's Loader, the one surface
    // telling the user about the crash.
    void staleBecomingTruePostDeterminationStaysVisibleWithNoTimerArmed()
    {
        VisibilityPolicy policy;
        policy.setDelayMs(20);
        policy.setEnabled(true);
        policy.setHideNonMusic(true);
        policy.setServiceAvailable(true);
        policy.setStale(false);
        policy.setLyricState(QStringLiteral("ok"));
        policy.setPlaybackStatus(QStringLiteral("Playing"));
        policy.setTrackTitle(QStringLiteral("song"));
        policy.setDetermined(true); // cold start: playing + titled, not hide-worthy
        QVERIFY(policy.shouldBeVisible());

        policy.setStale(true); // daemon looks stale...
        policy.setPlaybackStatus(QStringLiteral("Stopped")); // ...and now idle too
        QVERIFY(policy.shouldBeVisible());

        // A timer (wrongly) armed despite staleness would have fired well
        // within this wait.
        QTest::qWait(60);
        QVERIFY(policy.shouldBeVisible());
    }

    // DESIGN.md decision 40: the buffer counts time since the hide condition
    // became true, not time since the configuration changed. A design that
    // only arms a timer on the hide-worthy transition would get this wrong.
    void hidesImmediatelyWhenEnabledIsToggledOnAfterALongIdle()
    {
        qint64 now = 0;
        VisibilityPolicy policy([&now] { return now; });
        policy.setDelayMs(5000);
        policy.setHideNonMusic(true);
        policy.setServiceAvailable(true);
        policy.setStale(false);
        policy.setPlaybackStatus(QStringLiteral("Stopped"));
        policy.setTrackTitle(QString());
        policy.setLyricState(QStringLiteral("ok"));
        policy.setEnabled(false); // auto-hide off while already idle
        policy.setDetermined(true);
        QVERIFY(policy.shouldBeVisible());

        now += 10000; // idle for 10s -- far past the 5s delay -- switch still off
        policy.setEnabled(true); // user ticks the master switch on
        // Hides right away: the buffer had already run out while the switch
        // was off, so there is nothing left to wait for.
        QVERIFY(!policy.shouldBeVisible());
    }
};

QTEST_GUILESS_MAIN(VisibilityPolicyTest)
#include "tst_visibilitypolicy.moc"
