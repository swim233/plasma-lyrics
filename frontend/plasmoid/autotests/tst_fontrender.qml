import QtQuick
import QtTest
import org.kde.kirigami as Kirigami
import "../package/contents/ui" as LyricsUi
import "../package/contents/ui/FontPolicy.js" as FontPolicy

// The font family the renderer draws in (DESIGN.md decision 30): which family
// reaches which drawn and measuring text item, and FontPolicy.js's rules for
// turning the stored settings into that family and a real face's weight.
//
// Every top-level object below is a Component, for the load-time reason
// tst_appearance.qml's header gives. This file sorts after that one, so a
// binding loop raised while loading it would still be caught -- but only for
// as long as it keeps sorting after it.
//
// main.qml's own wiring (the config keys it reads, and FontCatalog handed to
// FontPolicy.js) is not covered here: it is a PlasmoidItem, which this suite
// cannot instantiate. qmllint's [missing-property] covers the properties it
// sets on LyricsView; nothing covers the key names.
TestCase {
    name: "FontRender"
    when: windowShown

    // Neither is installed anywhere. font.family reads back the requested
    // family whatever fontconfig substitutes for it, so the propagation tests
    // do not depend on the fonts of the machine running them.
    readonly property string lyricTestFamily: "Lyric Test Family"
    readonly property string trackTestFamily: "Track Test Family"
    readonly property string secondaryTestFamily: "Secondary Test Family"

    readonly property var twoWords: [
        { startMs: 0, endMs: 1000, text: "ab" },
        { startMs: 1000, endMs: 2000, text: "cd" }
    ]

    // tst_appearance.qml's stand-in for LyricSource, with secondary lyrics.
    Component {
        id: fakeSourceComponent
        QtObject {
            property bool serviceAvailable: true
            property bool stale: false
            property string lyricState: "ok"
            property string playbackStatus: "Playing"
            property string trackTitle: "Title"
            property string trackArtists: "Artist"
            property string currentText: "abcd"
            property string currentTranslation: "second line"
            property string currentRomanization: ""
            property var currentWords: []
            property var currentSyntheticWords: []
            property real positionMs: 0
            function lyricPositionMs() { return positionMs; }
        }
    }

    Component {
        id: lyricsViewComponent
        LyricsUi.LyricsView {
            width: 400
            height: 300
            animationMode: "none"
            strokeEnabled: true
            trackInfoStrokeEnabled: true
            trackInfoLayout: "double"
        }
    }

    function findAll(item, predicate, found) {
        const out = found || [];
        const kids = item ? (item.children || []) : [];
        for (let i = 0; i < kids.length; ++i) {
            if (predicate(kids[i])) {
                out.push(kids[i]);
            }
            findAll(kids[i], predicate, out);
        }
        return out;
    }

    function only(list) {
        compare(list.length, 1);
        return list[0];
    }

    function lyricOf(view) {
        return only(findAll(view, o => o.shownText !== undefined));
    }

    function trackInfoOf(view) {
        return only(findAll(view, o => o.showArtistLine !== undefined));
    }

    // Every Text at any depth: whole-line texts, their eight outline copies,
    // word glyphs and the halo copies inside their Loaders.
    function textsUnder(item) {
        return findAll(item, o => o.font !== undefined && o.text !== undefined);
    }

    // The TextMetrics and FontMetrics each LyricLine sizes itself with. They
    // are not Items, so they live in `resources`, not `children`.
    function metricsUnder(item) {
        const out = [];
        const lines = findAll(item, o => o.lineText !== undefined && o.wordMode !== undefined);
        for (let i = 0; i < lines.length; ++i) {
            const resources = lines[i].resources;
            for (let j = 0; j < resources.length; ++j) {
                if (resources[j].font !== undefined) {
                    out.push(resources[j]);
                }
            }
        }
        return out;
    }

    function compareFamilies(items, family) {
        verify(items.length > 0);
        for (let i = 0; i < items.length; ++i) {
            compare(items[i].font.family, family,
                    "\"" + items[i].text + "\" (" + items[i] + ")");
        }
    }

    function createView(sourceProperties, viewProperties) {
        const source = createTemporaryObject(fakeSourceComponent, this, sourceProperties);
        const properties = viewProperties;
        properties.source = source;
        return createTemporaryObject(lyricsViewComponent, this, properties);
    }

    // ---- what the renderer draws in ----

    function test_curveRenderingIncludesOutlinesAndHalos() {
        const view = createView({ currentWords: twoWords, positionMs: 500 }, { wordBlurGlow: true });
        const lyric = lyricOf(view);
        // The secondary line has eight outline copies. The active word also
        // has a separate Text in its halo, which must use the same renderer.
        tryVerify(() => textsUnder(lyric).filter(t => t.text === "second line").length === 9);
        tryVerify(() => textsUnder(lyric).filter(t => t.text === "ab").length === 2);
        for (const item of textsUnder(view)) {
            compare(item.renderType, Text.CurveRendering ?? Text.QtRendering, item.text);
        }
    }

    function test_nothingConfiguredDrawsAndMeasuresInThePlasmaFont() {
        const view = createView({ currentWords: twoWords, positionMs: 500 }, { wordBlurGlow: true });
        const plasma = Kirigami.Theme.defaultFont.family;
        compare(view.fontFamily, plasma);
        compare(view.trackInfoFontFamily, plasma);
        tryVerify(() => findAll(view, o => o.objectName === "lyricWord").length === 2);
        compareFamilies(textsUnder(view), plasma);
        compareFamilies(metricsUnder(view), plasma);
    }

    function test_wholeLineLyricAndSecondaryLyricsUseTheLyricFamily() {
        const view = createView({}, { fontFamily: lyricTestFamily, trackInfoFontFamily: trackTestFamily });
        const lyric = lyricOf(view);
        // Each line is the Text itself plus eight outline copies; asserting
        // the counts keeps the loop below from passing over an empty list.
        tryVerify(() => textsUnder(lyric).filter(t => t.text === "abcd").length === 9);
        const texts = textsUnder(lyric);
        compare(texts.filter(t => t.text === "second line").length, 9);
        compareFamilies(texts, lyricTestFamily);
    }

    // The TextMetrics and FontMetrics of the lines showing `text`.
    function metricsOfLines(item, text) {
        const out = [];
        const lines = findAll(item, o => o.lineText === text && o.wordMode !== undefined);
        for (let i = 0; i < lines.length; ++i) {
            const resources = lines[i].resources;
            for (let j = 0; j < resources.length; ++j) {
                if (resources[j].font !== undefined) {
                    out.push(resources[j]);
                }
            }
        }
        return out;
    }

    function compareFonts(items, family, pixelSize, weight, italic) {
        verify(items.length > 0);
        for (let i = 0; i < items.length; ++i) {
            const what = "\"" + items[i].text + "\" (" + items[i] + ")";
            compare(items[i].font.family, family, what);
            compare(items[i].font.pixelSize, pixelSize, what);
            compare(items[i].font.weight, weight, what);
            compare(items[i].font.italic, italic, what);
        }
    }

    // DESIGN.md decision 78. The secondary lyrics' own font -- here given
    // to LyricsView already resolved, as main.qml does -- applies only while
    // its switch is on; off, they draw and measure in the lyric's family,
    // size and weight, upright, whatever their own keys hold. Either way the
    // lyric itself is unaffected, and the switch takes effect without a
    // rebuild.
    function test_secondaryLyricsTakeTheirOwnFontOnlyWhileItIsOn() {
        const view = createView({}, {
            fontFamily: lyricTestFamily, fontSize: 30, fontWeight: Font.Bold,
            trackInfoFontFamily: trackTestFamily,
            secondaryLyricFontFamily: secondaryTestFamily, secondaryLyricFontSize: 18,
            secondaryLyricFontWeight: Font.Light, secondaryLyricFontItalic: true
        });
        const lyric = lyricOf(view);
        tryVerify(() => textsUnder(lyric).filter(t => t.text === "second line").length === 9);
        const secondary = () => textsUnder(lyric).filter(t => t.text === "second line");
        const main = () => textsUnder(lyric).filter(t => t.text === "abcd");
        compare(main().length, 9);
        compareFonts(secondary(), lyricTestFamily, 30, Font.Bold, false);
        compareFonts(metricsOfLines(lyric, "second line"), lyricTestFamily, 30, Font.Bold, false);

        view.secondaryLyricFontEnabled = true;
        compare(secondary().length, 9);
        compareFonts(secondary(), secondaryTestFamily, 18, Font.Light, true);
        // One TextMetrics and one FontMetrics for the one block that holds
        // the secondary lyrics.
        compare(metricsOfLines(lyric, "second line").length, 2);
        compareFonts(metricsOfLines(lyric, "second line"), secondaryTestFamily, 18, Font.Light, true);
        compareFonts(main(), lyricTestFamily, 30, Font.Bold, false);
        compareFonts(metricsOfLines(lyric, "abcd"), lyricTestFamily, 30, Font.Bold, false);

        view.secondaryLyricFontEnabled = false;
        compareFonts(secondary(), lyricTestFamily, 30, Font.Bold, false);
    }

    function test_wordGlyphsAndTheirHalosUseTheLyricFamily() {
        // 500 ms is inside the first word, so its halo Loader is active.
        const view = createView({ currentWords: twoWords, positionMs: 500 },
            { fontFamily: lyricTestFamily, trackInfoFontFamily: trackTestFamily, wordBlurGlow: true });
        const lyric = lyricOf(view);
        tryVerify(() => findAll(lyric, o => o.objectName === "lyricWord").length === 2);
        const texts = textsUnder(lyric);
        compare(texts.filter(t => t.objectName === "lyricWord").length, 2);
        compare(texts.filter(t => t.text === "ab" && t.objectName !== "lyricWord").length, 1);
        compareFamilies(texts, lyricTestFamily);
    }

    // Whether a word-timed line fits or falls back to the whole line, and
    // the pixel size its words share, come from the TextMetrics; the clip
    // height comes from the FontMetrics. Measuring another family than the
    // one drawn gets the size or the clip wrong.
    function test_measuringFollowsTheFamilyThatIsDrawn() {
        const view = createView({ currentWords: twoWords }, { fontFamily: lyricTestFamily, trackInfoFontFamily: trackTestFamily });
        const lyric = lyricOf(view);
        const lyricMetrics = metricsUnder(lyric);
        // Every block of the pool has two lines, with one TextMetrics and
        // one FontMetrics each.
        const blocks = lyric.blocks().length;
        verify(blocks > 0);
        compare(lyricMetrics.length, blocks * 4);
        compare(lyricMetrics.filter(m => m.objectName === "lineMetrics").length, blocks * 2);
        compareFamilies(lyricMetrics, lyricTestFamily);
        const trackMetrics = metricsUnder(trackInfoOf(view));
        compare(trackMetrics.length, 4);
        compareFamilies(trackMetrics, trackTestFamily);
    }

    function test_trackInfoUsesItsOwnFamily() {
        const view = createView({}, { fontFamily: lyricTestFamily, trackInfoFontFamily: trackTestFamily });
        const info = trackInfoOf(view);
        tryVerify(() => textsUnder(info).filter(t => t.text === "Title").length === 9);
        const texts = textsUnder(info);
        compare(texts.filter(t => t.text === "Artist").length, 9);
        compareFamilies(texts, trackTestFamily);
    }

    function test_aFamilyChangeReachesTheRendererWithoutARebuild() {
        const view = createView({ currentWords: twoWords }, {});
        const lyric = lyricOf(view);
        tryVerify(() => findAll(lyric, o => o.objectName === "lyricWord").length === 2);
        view.fontFamily = lyricTestFamily;
        view.trackInfoFontFamily = trackTestFamily;
        compareFamilies(textsUnder(lyric), lyricTestFamily);
        compareFamilies(metricsUnder(lyric), lyricTestFamily);
        compareFamilies(textsUnder(trackInfoOf(view)), trackTestFamily);
    }

    // ---- FontPolicy.js ----

    readonly property string plasmaFamily: "Plasma Sans"

    // A stand-in for FontCatalog with a fixed set of families, so these
    // results do not depend on what is installed (CI has next to nothing).
    // "Beta Alias" is another name for "Beta Sans", the way a family saved
    // under one locale is listed under another, and "Microsoft YaHei" the
    // same for "微软雅黑". Like FontCatalog's contract, weights() knows only
    // listed names, so a weight snapped against an unlisted name shows up as
    // an empty face list in snapCalls. Only "Beta Sans" has italic faces,
    // and not the weights of its upright ones. snapWeight records its
    // arguments, keeps a weight that is one of the faces and otherwise
    // returns the heaviest face -- a rule neither nearest-weight nor CSS
    // matching follows, so such a result can only have come from here.
    function fakeCatalog() {
        const faces = { "Alpha": [400], "Beta Sans": [300, 700], "Plasma Sans": [400, 700], "微软雅黑": [400, 700] };
        const italicFaces = { "Beta Sans": [400, 500] };
        const aliases = { "Beta Alias": "Beta Sans", "Microsoft YaHei": "微软雅黑" };
        return {
            snapCalls: [],
            resolveFamily(stored) {
                if (faces[stored] !== undefined) {
                    return stored;
                }
                return aliases[stored] !== undefined ? aliases[stored] : "";
            },
            weights(family) {
                const list = faces[family] || [];
                return list.map(w => ({ weight: w, styleName: "" }));
            },
            italicWeights(family) {
                const list = italicFaces[family] || [];
                return list.map(w => ({ weight: w, styleName: "" }));
            },
            snapWeight(available, target) {
                this.snapCalls.push({ weights: available.map(a => a.weight), target: target });
                if (available.length === 0 || available.some(a => a.weight === target)) {
                    return target;
                }
                return available[available.length - 1].weight;
            }
        };
    }

    function test_policyLyricFamilyFallsBackToThePlasmaFont() {
        const catalog = fakeCatalog();
        compare(FontPolicy.lyricFamily(catalog, "", plasmaFamily), plasmaFamily);
        compare(FontPolicy.lyricFamily(catalog, "Alpha", plasmaFamily), "Alpha");
        // The listed name, not the stored one: weights() only knows listed names.
        compare(FontPolicy.lyricFamily(catalog, "Beta Alias", plasmaFamily), "Beta Sans");
        // Not installed: the Plasma font by name, never the stored name
        // left for fontconfig to substitute.
        compare(FontPolicy.lyricFamily(catalog, "Gone Font", plasmaFamily), plasmaFamily);
    }

    function test_policyTrackInfoSameAsLyricsTakesTheLyricsEffectiveFamily() {
        const catalog = fakeCatalog();
        // Its own stored family is ignored while the switch is on.
        const lyric = FontPolicy.lyricFamily(catalog, "Beta Alias", plasmaFamily);
        compare(FontPolicy.trackInfoFamily(catalog, true, "Alpha", lyric, plasmaFamily), "Beta Sans");
        // The lyric's effective family, not its stored one: with the lyric
        // font uninstalled both render in the Plasma font.
        const missing = FontPolicy.lyricFamily(catalog, "Gone Font", plasmaFamily);
        compare(FontPolicy.trackInfoFamily(catalog, true, "Alpha", missing, plasmaFamily), plasmaFamily);
    }

    function test_policyTrackInfoOwnFamilyResolvesLikeTheLyrics() {
        const catalog = fakeCatalog();
        compare(FontPolicy.trackInfoFamily(catalog, false, "Alpha", "Beta Sans", plasmaFamily), "Alpha");
        compare(FontPolicy.trackInfoFamily(catalog, false, "Beta Alias", "Alpha", plasmaFamily), "Beta Sans");
        // Empty means the Plasma font, not "same as the lyrics".
        compare(FontPolicy.trackInfoFamily(catalog, false, "", "Beta Sans", plasmaFamily), plasmaFamily);
        compare(FontPolicy.trackInfoFamily(catalog, false, "Gone Font", "Beta Sans", plasmaFamily), plasmaFamily);
    }

    function test_policyIsMissingOnlyForAStoredFamilyThatIsNotInstalled() {
        const catalog = fakeCatalog();
        compare(FontPolicy.isMissing(catalog, ""), false);
        compare(FontPolicy.isMissing(catalog, "Alpha"), false);
        compare(FontPolicy.isMissing(catalog, "Beta Alias"), false);
        compare(FontPolicy.isMissing(catalog, "Gone Font"), true);
    }

    function test_policyRenderWeightSnapsToTheFamilysFaces() {
        const catalog = fakeCatalog();
        compare(FontPolicy.renderWeight(catalog, "Beta Sans", 500), 700);
        compare(catalog.snapCalls, [{ weights: [300, 700], target: 500 }]);
        // The faces of the family actually drawn: a missing lyric font
        // snaps against the Plasma font's faces, not the stored family's.
        const family = FontPolicy.lyricFamily(catalog, "Gone Font", plasmaFamily);
        FontPolicy.renderWeight(catalog, family, 600);
        compare(catalog.snapCalls[1], { weights: [400, 700], target: 600 });
    }

    // DESIGN.md decision 78: in italic, a family with italic faces snaps
    // among those alone; one without, which Qt slants itself, among its
    // upright faces. Upright never looks at the italics.
    function test_policyRenderWeightSnapsWithinTheSlantDrawn() {
        const catalog = fakeCatalog();
        compare(FontPolicy.renderWeight(catalog, "Beta Sans", 700, true), 500);
        compare(catalog.snapCalls[0], { weights: [400, 500], target: 700 });
        compare(FontPolicy.renderWeight(catalog, "Beta Sans", 700, false), 700);
        compare(catalog.snapCalls[1], { weights: [300, 700], target: 700 });
        compare(FontPolicy.renderWeight(catalog, "Alpha", 700, true), 400);
        compare(catalog.snapCalls[2], { weights: [400], target: 700 });
        // Left out, italic is off: the callers that never draw in italic.
        compare(FontPolicy.renderWeight(catalog, "Beta Sans", 400), 700);
        compare(catalog.snapCalls[3], { weights: [300, 700], target: 400 });

        compare(FontPolicy.weightFaces(catalog, "Beta Sans", true).map(f => f.weight), [400, 500]);
        compare(FontPolicy.weightFaces(catalog, "Beta Sans", false).map(f => f.weight), [300, 700]);
        compare(FontPolicy.weightFaces(catalog, "Alpha", true).map(f => f.weight), [400]);
        compare(FontPolicy.weightFaces(catalog, "Gone Font", true), []);
    }

    function test_policyLeavesAnUnconfiguredInstanceAsItWas() {
        const catalog = fakeCatalog();
        // The defaults in config/main.xml: no family, the lyric at 700 and
        // the track info at 400, both real faces of the Plasma font.
        const lyric = FontPolicy.lyricFamily(catalog, "", plasmaFamily);
        const trackInfo = FontPolicy.trackInfoFamily(catalog, true, "", lyric, plasmaFamily);
        compare(lyric, plasmaFamily);
        compare(trackInfo, plasmaFamily);
        compare(FontPolicy.renderWeight(catalog, lyric, 700), 700);
        compare(FontPolicy.renderWeight(catalog, trackInfo, 400), 400);
        compare(catalog.snapCalls, [{ weights: [400, 700], target: 700 },
                                    { weights: [400, 700], target: 400 }]);

        // The same with the Plasma font stored under another locale's name:
        // it still renders in the Plasma font, and its weights snap against
        // that font's faces.
        const localized = FontPolicy.lyricFamily(catalog, "", "Microsoft YaHei");
        compare(localized, "微软雅黑");
        compare(FontPolicy.trackInfoFamily(catalog, true, "", localized, "Microsoft YaHei"), "微软雅黑");
        compare(FontPolicy.renderWeight(catalog, localized, 700), 700);
        compare(catalog.snapCalls[2], { weights: [400, 700], target: 700 });
    }

    // kdeglobals keeps the Plasma font under the name it was picked under,
    // which the current locale may list differently. The appearance pages
    // write a snapped weight whenever a pick changes the effective family,
    // so following the Plasma font and picking that same font from the list
    // have to give one and the same family.
    function test_policyThePlasmaFontIsNamedAsTheCatalogListsIt() {
        const catalog = fakeCatalog();
        const system = "Microsoft YaHei";
        const following = FontPolicy.lyricFamily(catalog, "", system);
        compare(following, "微软雅黑");
        compare(FontPolicy.lyricFamily(catalog, "微软雅黑", system), following);
        compare(FontPolicy.lyricFamily(catalog, "Microsoft YaHei", system), following);
        // The not-installed fallback names it the same way.
        compare(FontPolicy.lyricFamily(catalog, "Gone Font", system), "微软雅黑");
        compare(FontPolicy.trackInfoFamily(catalog, false, "", "Alpha", system), "微软雅黑");
        compare(FontPolicy.trackInfoFamily(catalog, false, "Gone Font", "Alpha", system), "微软雅黑");
        compare(FontPolicy.trackInfoFamily(catalog, false, "微软雅黑", "Alpha", system), "微软雅黑");
    }

    function test_policyAPlasmaFontTheCatalogCannotResolveIsUsedAsItIs() {
        const catalog = fakeCatalog();
        const system = "Unlisted Sans";
        compare(FontPolicy.lyricFamily(catalog, "", system), system);
        compare(FontPolicy.lyricFamily(catalog, "Gone Font", system), system);
        compare(FontPolicy.trackInfoFamily(catalog, false, "", "Alpha", system), system);
        compare(FontPolicy.trackInfoFamily(catalog, false, "Gone Font", "Alpha", system), system);
    }
}
