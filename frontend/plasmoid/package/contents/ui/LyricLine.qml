import QtQuick
import QtQuick.Effects
import org.kde.kirigami as Kirigami
import "Spring.js" as Spring

Item {
    id: root

    // Curves, not distance fields, for every copy of the text, including
    // outlines and halos: new CJK glyphs can grow Qt Quick's distance-field
    // atlas enormously. Qt 6.6 predates CurveRendering (DESIGN.md decision
    // 82).
    component LyricText: Text {
        renderType: Text.CurveRendering ?? Text.QtRendering
    }

    property string lineText: ""
    property color textColor: "white"
    property bool strokeEnabled: false
    property color strokeColor: "black"
    // Already resolved by main.qml through FontPolicy.js to an installed
    // family: "" or a stored name that is not installed would leave the choice
    // to fontconfig's substitution. Every text and the TextMetrics below read
    // this one property, so what is measured is what is drawn.
    property string fontFamily: Kirigami.Theme.defaultFont.family
    property int fontSize: 34
    property int fontWeight: Font.Normal
    // Only the secondary lyrics are ever drawn in italic (DESIGN.md decision
    // 78).
    property bool fontItalic: false
    property string overflowMode: "fit"
    // The next line's static shape (DESIGN.md decision 80): "fit" whatever
    // overflowMode says -- wrapping would make its height jump between one line
    // and two, and scrolling would make its blur render anew on every frame.
    // The line box itself, lift headroom included, still follows overflowMode,
    // so the line keeps its layout when it becomes the current one.
    property bool staticFit: false
    readonly property string layoutMode: root.staticFit ? "fit" : root.overflowMode

    // `words` is LyricSource.currentWords, [{ startMs, endMs, text }].
    // LyricSource has already applied the offset to `positionMs`, so the two
    // can be compared directly. Empty `words` is the normal case, not an error:
    // only some sources carry word timings at all (DESIGN.md 5).
    property var words: []
    property real positionMs: 0
    property color unsungColor: root.textColor
    property color activeColor: root.textColor
    property color sungColor: root.textColor
    property bool liftEnabled: false
    property real liftEm: 0.14
    property bool brightnessEnabled: false
    property real brightnessStrength: 0.6
    property bool blurGlowEnabled: false
    property real lineHeightFactor: 1.25

    // How much of the next line's look (DESIGN.md decision 80) this line still
    // wears: 1 while it is the next line, down to 0 as it becomes the current
    // one, so that it grows into the word colours instead of switching to them.
    property color nextLineColor: root.textColor
    property color nextLineStrokeColor: root.strokeColor
    property real nextLineShare: 0

    function toward(base, target, amount) {
        if (amount <= 0) {
            return base;
        }
        if (amount >= 1) {
            return target;
        }
        return Qt.rgba(base.r + (target.r - base.r) * amount,
                       base.g + (target.g - base.g) * amount,
                       base.b + (target.b - base.b) * amount,
                       base.a + (target.a - base.a) * amount);
    }
    readonly property color strokeShade: root.toward(root.strokeColor, root.nextLineStrokeColor,
                                                     root.nextLineShare)

    // Word-lift dynamics (DESIGN.md decision 73). Constants, not configuration:
    // properties only so that tests can pin them. A damped-spring step response
    // in absolute time, not a progress-based sin(p·π), because most words are
    // short and would twitch up and down without ever resting.
    property real liftArriveMs: 150     // startMs to the first peak
    property real liftOvershoot: 0.10   // how far that peak exceeds liftEm
    property real liftReleaseMs: 300    // endMs to the lowest point

    // ζ from the overshoot. Headroom below uses the raw overshoot, not this
    // clamped one.
    readonly property real liftDamping: Spring.damping(root.liftOvershoot)
    readonly property real liftDampingRoot: Spring.dampingRoot(root.liftDamping)
    // Natural frequencies (rad/s) that put the first peak of the rise at
    // liftArriveMs and the lowest point of the release at liftReleaseMs.
    readonly property real liftRiseOmega: Spring.omega(root.liftArriveMs, root.liftDamping)
    readonly property real liftReleaseOmega: Spring.omega(root.liftReleaseMs, root.liftDamping)
    // This long after endMs the release is within 1% of rest and the
    // envelope is snapped to exactly 0. Without the snap every sung word on
    // the line would carry a sub-pixel y that changes on every frame, forever.
    readonly property real liftSettleMs: Spring.settleMs(root.liftDamping, root.liftReleaseOmega)

    function stepResponse(tauMs, omega) {
        return Spring.step(tauMs, root.liftDamping, omega);
    }

    // One word's lift at lyric time t, in units of liftEm. The release scales
    // the step response instead of superposing a second one so that a short
    // word cannot be driven under the baseline by a release that outruns its
    // own rise.
    function liftEnvelope(t, startMs, endMs) {
        if (t < startMs) {
            return 0;
        }
        if (t < endMs) {
            return root.stepResponse(t - startMs, root.liftRiseOmega);
        }
        if (t >= endMs + root.liftSettleMs) {
            return 0;
        }
        return root.stepResponse(endMs - startMs, root.liftRiseOmega)
            * (1 - root.stepResponse(t - endMs, root.liftReleaseOmega));
    }

    // Two overflow modes word rendering cannot take over.
    //
    // "wrap": the words are a single horizontal run, and two runs stacked by a
    // positioner cannot reproduce the centred two-line block Text.WordWrap
    // lays out.
    //
    // "fit"/"elide" on a line that cannot be made to fit even at
    // minimumPixelSize: the row would stay wider than the item and the clip
    // would cut off its tail, and the word being sung with it, with no
    // ellipsis and no scrolling to bring it back. The comparison uses only
    // values that exist before any delegate does, not `wordRow.width >
    // root.width`, because the Repeater's model depends on this property and
    // that loops.
    readonly property bool wordMode: !root.staticFit && root.words.length > 0
        && root.layoutMode !== "wrap"
        && (root.layoutMode === "marquee" || root.width <= 0
            || metrics.width * root.minimumPixelSize / root.fontSize <= root.width)

    // Room for a lifted word, the spring's peak included; glyphSpill below
    // covers the release's dip under the baseline. Keyed on the lift setting
    // alone, never on whether this song happens to carry words -- otherwise the
    // text baseline would hop every time playback moved between a word-timed
    // source and a plain one.
    readonly property real liftHeadroom: root.liftEnabled && root.overflowMode !== "wrap"
        ? Math.ceil(root.fontSize * root.liftEm * (1 + root.liftOvershoot))
        : 0
    readonly property real lineHeight: Math.ceil(fontSize * root.lineHeightFactor) + root.liftHeadroom
    implicitHeight: root.layoutMode === "wrap" ? Math.min(mainText.implicitHeight, lineHeight * 2) : lineHeight
    height: implicitHeight

    readonly property int minimumPixelSize: Math.round(root.fontSize * 0.6)

    // Kirigami.Units.longDuration <= 1 means the user turned animations off in
    // System Settings. Colour still advances word by word there, because that
    // is information rather than decoration. Writable only so that tests can
    // turn it off: Kirigami.Units is a global the suite cannot vary.
    property bool envelopesAnimate: Kirigami.Units.longDuration > 1

    TextMetrics {
        id: metrics
        // Non-visual, so absent from `children`; the tests find it by name
        // among `resources`.
        objectName: "lineMetrics"
        font.family: root.fontFamily
        font.pixelSize: root.fontSize
        font.weight: root.fontWeight
        font.italic: root.fontItalic
        text: root.lineText
    }

    // The font's own line height, measured rather than assumed: with a CJK font
    // it runs well past fontSize × lineHeightFactor, and AlignVCenter splits
    // that excess evenly above and below the text box, where the bottom half is
    // real ink (descenders) that clip would otherwise cut. glyphSpill is that
    // half.
    FontMetrics {
        id: fontMetrics
        font: metrics.font
    }

    readonly property real glyphSpill: Math.max(0,
        (Math.ceil(fontMetrics.height) - (root.height - root.liftHeadroom)) / 2)
    readonly property real contentTop: root.liftHeadroom + root.glyphSpill

    // The size "fit" draws the whole line in, read back from the whole-line
    // Text, which lays the line out whether or not it is the one shown. Not
    // Text.HorizontalFit per word, because it would shrink each word to its
    // own width independently. Not fontSize × width / metrics.width either,
    // because TextMetrics measures with QFontMetricsF, while Text lays out
    // with design metrics outside NativeRendering (qtdeclarative v6.11.2
    // src/quick/items/qquicktext.cpp:818-829) and searches for the largest
    // whole pixel size that fits (:1167-1184, the size going through
    // setPixelSize(int) at :885-886): the two can land a pixel apart, and a
    // next line (staticFit, whole-line) becoming the current one (words) would
    // change size by that pixel.
    readonly property int wordPixelSize: root.layoutMode !== "fit" || root.width <= 0
        ? root.fontSize
        : mainText.fontInfo.pixelSize

    readonly property real contentWidth: root.wordMode ? wordRow.width : mainText.implicitWidth

    // The scroll position lives here, not on mainText.x, so that x stays a
    // binding. An animation that writes a property directly owns it until
    // something writes it back, so stopping mid-scroll on leaving marquee mode
    // would strand the line at whatever negative x it had reached.
    property real marqueeOffset: 0

    // `visible` stays out of what the x binding reads: Item.visible is
    // ancestor-combined and reads false throughout the QML test suite, so
    // folding it in here would pin x at 0 in every test.
    readonly property bool marqueeApplies: root.layoutMode === "marquee"
        && root.contentWidth > width
    // Without `visible` for the same reason: the tests assert on this one.
    //
    // Word mode scrolls by following the current word instead (see
    // wordScrollOffset).
    //
    // NOT COVERED BY ANY TEST: the longDuration clause below, which guards the
    // reduced-animation setting in System Settings. Kirigami.Units is a global
    // the suite cannot vary -- it reads 200 throughout, so the clause is never
    // the reason for anything. Closing it needs a second ctest entry that runs
    // this whole suite again under an animation-factor-zero XDG_CONFIG_HOME;
    // judged not worth an ongoing double test run for one clause.
    readonly property bool marqueeWanted: marqueeApplies
        && !root.wordMode
        && Kirigami.Units.longDuration > 0
        && !restarting
    readonly property bool marqueeRunning: root.marqueeWanted && visible

    // A new line has to scroll from its start, and the only way to restart a
    // declaratively driven animation is to let the binding stop it. Not
    // marquee.restart(), because it would assign `running` imperatively and
    // destroy that binding, after which leaving marquee mode would never stop
    // the animation again -- the trap DESIGN.md decision 40 documents for
    // Plasmoid.status, in the opposite direction.
    property bool restarting: false
    onLineTextChanged: {
        restarting = true;
        marqueeOffset = 0;
        restartPulse.restart();
    }

    Timer {
        id: restartPulse
        interval: 0
        onTriggered: root.restarting = false
    }

    readonly property var directions: [
        [-1, -1], [0, -1], [1, -1], [-1, 0],
        [1, 0], [-1, 1], [0, 1], [1, 1]
    ]

    // Not "the word containing the position": QRC and yrc both leave gaps
    // between words, and there the word just sung stays the current one rather
    // than the line briefly having none.
    readonly property int activeWordIndex: {
        if (!root.wordMode) {
            return -1;
        }
        for (let i = root.words.length - 1; i >= 0; --i) {
            if (root.positionMs >= root.words[i].startMs) {
                return i;
            }
        }
        return -1;
    }

    // itemAt() is a plain function, so this binding re-runs only when one of
    // the properties read beside it changes. That property is Repeater.count,
    // which moves when a new line replaces every delegate. Not words.length,
    // because a first evaluation before the delegates exist would leave this
    // null for good on a line whose current word is not its first.
    readonly property Item activeWordItem: root.wordMode && root.activeWordIndex >= 0
        && wordRepeater.count > root.activeWordIndex
        ? wordRepeater.itemAt(root.activeWordIndex)
        : null

    // Word mode's marquee follows the current word. A separate property from
    // marqueeOffset, because that one is owned by the sweep animation and has
    // to stay a plain property, while this one is a binding with a Behavior
    // intercepting it, and one property cannot be both.
    property real wordScrollOffset: root.marqueeApplies && root.wordMode && root.activeWordItem
        ? Math.max(Math.min(0, root.width - wordRow.width),
                   Math.min(0, root.width / 2
                               - (root.activeWordItem.x + root.activeWordItem.width / 2)))
        : 0
    Behavior on wordScrollOffset {
        enabled: root.envelopesAnimate
        NumberAnimation { duration: 260; easing.type: Easing.OutCubic }
    }

    // Set on the lyric line of AnimatedLyric's current block while particles
    // are on, and nowhere else. Read first in particleLine, so that off it is
    // the binding's only dependency.
    property bool particlesWanted: false
    // Bumped each time the Row has laid the words out, which is the one
    // moment every delegate's x and baseline are final.
    property int particleLayoutRevision: 0

    // What AnimatedLyric's particle layer needs to know about this line
    // (DESIGN.md decision 77); null whenever the line spawns nothing. x and y
    // are the row's position before any marquee scroll. The layer reads the
    // baseline per word, because each word is its own Text centred on its own
    // line height: a word drawn in the fallback CJK font sits lower than a
    // Latin one. startMs is the first word's: the line's own timestamp never
    // reaches the renderer.
    //
    // None of the delegates' properties is read here: reading each x would run
    // this binding again for every word the Row places, quadratic in the word
    // count on every line switch. particleLayoutRevision runs it once more when
    // the Row reports the layout done. Reads Repeater.count for the reason
    // activeWordItem does.
    readonly property var particleLine: {
        if (!root.particlesWanted || !root.envelopesAnimate || !root.wordMode
            || wordRepeater.count !== root.words.length) {
            return null;
        }
        const words = [];
        for (let i = 0; i < root.words.length; ++i) {
            const item = wordRepeater.itemAt(i);
            if (!item) {
                return null;
            }
            const word = root.words[i];
            words.push({ startMs: word.startMs, endMs: word.endMs, text: word.text, item: item });
        }
        return {
            startMs: root.words[0].startMs,
            text: root.lineText,
            words: words,
            x: clipper.x + root.particleRowX,
            y: clipper.y + wordRow.y,
            font: Qt.font({ family: root.fontFamily, pixelSize: root.wordPixelSize,
                            weight: root.fontWeight, italic: root.fontItalic }),
            layout: root.particleLayoutRevision
        };
    }
    // particleRowX is a property of its own so that particleLine only sees it
    // change when its value does. Not inlined there as `marqueeApplies ? 0 :
    // wordRow.x`, because once marqueeApplies has been false particleLine goes
    // on re-running as the scroll moves wordRow.x, although that branch is no
    // longer taken.
    readonly property real particleRowX: root.marqueeApplies ? 0 : wordRow.x
    readonly property real particleScrollOffset: root.marqueeApplies ? root.wordScrollOffset : 0

    // Not Qt.lighter(), because it raises HSV value, and the colours this is
    // applied to are already at full value, so nothing would visibly change.
    function brightened(base, amount) {
        if (amount <= 0) {
            return base;
        }
        const t = Math.min(1, amount);
        return Qt.rgba(base.r + (1 - base.r) * t,
                       base.g + (1 - base.g) * t,
                       base.b + (1 - base.b) * t,
                       base.a + (1 - base.a) * t);
    }

    // Clips horizontally at exactly [0, root.width], the cutoff marquee, fit
    // and elide depend on, but grown by glyphSpill on the top and bottom edges
    // so that descenders fit inside.
    Item {
        id: clipper
        objectName: "lineClipper"
        x: 0
        width: root.width
        y: -root.glyphSpill
        height: root.height + 2 * root.glyphSpill
        clip: true

        // No copies of an empty line: AnimatedLyric keeps a pool of blocks,
        // most of them empty at any moment.
        Repeater {
            model: root.strokeEnabled && !root.wordMode && root.lineText.length > 0 ? root.directions : []
            delegate: LyricText {
                required property var modelData
                x: mainText.x + modelData[0]
                y: mainText.y + modelData[1]
                width: mainText.width
                height: mainText.height
                text: root.lineText
                color: root.strokeShade
                font: mainText.font
                fontSizeMode: mainText.fontSizeMode
                minimumPixelSize: mainText.minimumPixelSize
                wrapMode: mainText.wrapMode
                maximumLineCount: mainText.maximumLineCount
                elide: mainText.elide
                horizontalAlignment: mainText.horizontalAlignment
                verticalAlignment: mainText.verticalAlignment
            }
        }

        // Reading marqueeApplies here cannot loop: under NoWrap and ElideNone
        // the implicitWidth it compares does not depend on width.
        LyricText {
            id: mainText
            visible: !root.wordMode
            x: root.marqueeApplies ? root.marqueeOffset : 0
            y: root.contentTop
            width: root.marqueeApplies ? implicitWidth : root.width
            height: root.height - root.liftHeadroom
            text: root.lineText
            // The colour never follows the theme, because lyrics sit on the
            // wallpaper, where a theme colour is not guaranteed to be readable
            // -- DESIGN.md decision 30.
            color: root.toward(root.textColor, root.nextLineColor, root.nextLineShare)
            font.family: root.fontFamily
            font.pixelSize: root.fontSize
            font.weight: root.fontWeight
            font.italic: root.fontItalic
            fontSizeMode: root.layoutMode === "fit" ? Text.HorizontalFit : Text.FixedSize
            minimumPixelSize: root.minimumPixelSize
            wrapMode: root.layoutMode === "wrap" ? Text.WordWrap : Text.NoWrap
            maximumLineCount: root.layoutMode === "wrap" ? 2 : 1
            elide: root.layoutMode === "fit" || root.layoutMode === "wrap" || root.layoutMode === "elide"
                ? Text.ElideRight : Text.ElideNone
            horizontalAlignment: root.marqueeApplies ? Text.AlignLeft : Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        Row {
            id: wordRow
            visible: root.wordMode
            onPositioningComplete: {
                if (root.particlesWanted) {
                    ++root.particleLayoutRevision;
                }
            }
            x: root.marqueeApplies ? root.wordScrollOffset : Math.max(0, (root.width - width) / 2)
            y: root.contentTop
            height: root.height - root.liftHeadroom

            Repeater {
                id: wordRepeater
                model: root.wordMode ? root.words : []

                delegate: Item {
                    id: word
                    required property var modelData

                    width: glyph.implicitWidth
                    height: wordRow.height

                    readonly property bool started: root.positionMs >= modelData.startMs
                    readonly property bool finished: root.positionMs >= modelData.endMs

                    // Still moving: from its start until the release has
                    // settled, which runs on past endMs, so several words are
                    // in flight at once. A time window rather than a threshold
                    // on the envelope's value, because the release crosses zero
                    // more than once. Zero-length tokens never move and are
                    // kept out so they hold nothing alive.
                    readonly property bool inFlight: root.envelopesAnimate && word.started
                        && modelData.endMs > modelData.startMs
                        && root.positionMs < modelData.endMs + root.liftSettleMs
                    // By endMs + liftReleaseMs the clipped glow is as good as
                    // gone, so a halo kept alive to the settle point would be
                    // an invisible MultiEffect.
                    readonly property bool haloAlive: word.inFlight
                        && root.positionMs < modelData.endMs + root.liftReleaseMs
                    readonly property real envelope: word.inFlight
                        ? root.liftEnvelope(root.positionMs, modelData.startMs, modelData.endMs)
                        : 0
                    // The brightening and the halo take the envelope clipped to
                    // 0..1: the peak does not over-brighten, and the dip does not
                    // darken a word that has just been sung.
                    readonly property real glow: Math.max(0, Math.min(1, word.envelope))
                        * (1 - root.nextLineShare)
                    readonly property color shade: word.finished
                        ? root.sungColor
                        : (word.started ? root.activeColor : root.unsungColor)
                    readonly property real lift: root.liftEnabled
                        ? root.fontSize * root.liftEm * word.envelope * (1 - root.nextLineShare)
                        : 0
                    // The glyph's baseline at rest, the lift left out. For
                    // the particle layer, through particleLine.
                    baselineOffset: glyph.baselineOffset

                    // Several can be alive at once, and there is no cap
                    // (decision 73).
                    Loader {
                        active: root.blurGlowEnabled && word.haloAlive
                        anchors.fill: glyph
                        sourceComponent: Item {
                            // MultiEffect hides its source and maps it 1:1 onto
                            // its own geometry, and both autoPaddingEnabled and
                            // paddingRect scale the glyph down instead of
                            // growing the sampled area, so a halo wider than
                            // the glyph has to come from a source that is
                            // already that wide. Hence a padded copy of the
                            // word rather than the glyph itself.
                            Item {
                                id: haloSource
                                anchors.fill: parent
                                anchors.margins: -Math.round(root.wordPixelSize * 0.35)
                                layer.enabled: true
                                LyricText {
                                    anchors.centerIn: parent
                                    text: word.modelData.text
                                    color: word.shade
                                    font: glyph.font
                                }
                            }
                            MultiEffect {
                                source: haloSource
                                anchors.fill: haloSource
                                autoPaddingEnabled: false
                                blurEnabled: true
                                blur: 1.0
                                blurMax: 24
                                brightness: root.brightnessEnabled ? root.brightnessStrength : 0
                                opacity: word.glow
                            }
                        }
                    }

                    LyricText {
                        id: glyph
                        // What the QML tests find the word glyphs by: the
                        // whole-line Text and its stroke copies are Texts too.
                        objectName: "lyricWord"
                        y: -word.lift
                        height: word.height
                        text: word.modelData.text
                        color: root.toward(root.brightnessEnabled
                            ? root.brightened(word.shade, word.glow * root.brightnessStrength)
                            : word.shade, root.nextLineColor, root.nextLineShare)
                        font.family: root.fontFamily
                        font.pixelSize: root.wordPixelSize
                        font.weight: root.fontWeight
                        font.italic: root.fontItalic
                        // Per-word outlining uses Text's own, not the eight
                        // offset copies the whole line uses, because eight
                        // copies per word are much slower to rebuild, and that
                        // lands on the line change, the frame the eye is on.
                        // The outline it draws is thinner than the eight-copy
                        // one.
                        style: root.strokeEnabled ? Text.Outline : Text.Normal
                        styleColor: root.strokeShade
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    SequentialAnimation {
        id: marquee
        running: root.marqueeRunning
        loops: Animation.Infinite
        // Zeroes at the top of every cycle and on every re-arm, so re-entering
        // marquee mode carrying a stale offset cannot display it through the
        // lead-in pause below. Not at the tail of the sequence, because only
        // an uninterrupted cycle reaches it.
        PropertyAction { target: root; property: "marqueeOffset"; value: 0 }
        PauseAnimation { duration: 900 }
        NumberAnimation {
            target: root
            property: "marqueeOffset"
            from: 0
            to: Math.min(0, root.width - mainText.implicitWidth)
            duration: Math.max(2500, (mainText.implicitWidth - root.width) * 28)
            easing.type: Easing.Linear
        }
        PauseAnimation { duration: 900 }
    }
}
