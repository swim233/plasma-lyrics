import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

import "../FontPolicy.js" as FontPolicy
import "../ThemePolicy.js" as ThemePolicy

// A bare FormLayout rather than a Card wrapping one: the tab name in the
// sidebar already carries the title a Card header would repeat (DESIGN.md
// decision 40). Being a FormLayout itself also lets the auto-hide section that
// follows it on the same page list this as one of its own twinFormLayouts, so
// the two forms' label columns line up.
Kirigami.FormLayout {
    id: root

    property string plateMode: "ksvg"
    property string solidColor: "#99000000"
    property string textColor: "#fffaf5"
    property bool strokeEnabled: false
    property string strokeColor: "#cc000000"
    // The FontCatalog singleton, passed in by the page rather than imported
    // here so the tests can hand this a stand-in whose families do not
    // depend on what the machine running them has installed.
    required property var fontCatalog
    property string fontFamily: ""
    property int fontWeight: Font.Normal
    property string overflowMode: "fit"
    property string animationMode: "slide"
    property int lineHeightPercent: 125
    // Floor for the SpinBox below, not for lineHeightPercent itself.
    property int lineHeightMin: 100
    required property var fontSizeControl

    // DESIGN.md decision 80: desktop only; the panel has no next line keys.
    property bool nextLineSupported: false
    property bool showNextLine: true
    property int nextLineBlurPercent: 25

    // DESIGN.md decision 78. The *Default properties are the defaults of the
    // keys of the set on screen, which the two switches compare against when
    // they are turned on.
    property string secondaryLyricSource: "translation"
    property bool secondaryLyricColorEnabled: false
    property string secondaryLyricColor: "#adfffaf5"
    property string secondaryLyricColorDefault
    property bool secondaryLyricFontEnabled: false
    property string secondaryLyricFontFamily: ""
    property int secondaryLyricFontSize: 34
    property int secondaryLyricFontWeight: Font.Normal
    property bool secondaryLyricFontItalic: false
    property string secondaryLyricFontFamilyDefault
    property int secondaryLyricFontSizeDefault
    property int secondaryLyricFontWeightDefault
    property bool secondaryLyricFontItalicDefault
    readonly property bool secondaryLyricShown: root.secondaryLyricSource !== "none"

    // The panel has no lift keys, so the row below stands there disabled.
    property bool liftSupported: true
    property bool wordByWord: true
    property bool syntheticWordByWord: false
    // Computed by the page rather than as a conjunction here: Kirigami reports
    // a binding loop when that row's `visible` is `wordByWord && wordLift`
    // itself, while reading one plain property is silent. Why is not
    // established -- the identically shaped brightness row does not loop, and
    // whether an expression loops depends on the binding graph around it -- so
    // re-measure rather than reason from this comment if the expression or its
    // surroundings change.
    property bool wordLiftRowVisible: true
    property string wordUnsungColor: "#8cfffaf5"
    property string wordActiveColor: "#e6fffaf5"
    property string wordSungColor: "#c4fffaf5"
    property bool wordLift: true
    property int wordLiftPercent: 14
    property bool wordBrightness: true
    property int wordBrightnessPercent: 60
    property bool wordBlurGlow: false
    property bool wordParticles: true
    property bool wordParticleColorEnabled: false
    property string wordParticleColor: "#fffaf5"

    // DESIGN.md decision 76: the track info's colours come in a light and a
    // dark copy like every row above, so their three rows are here;
    // TrackInfoSection holds the rest, which both sets share.
    property bool showTrackInfo: true
    property string trackInfoColor: "#b3fffaf5"
    property bool trackInfoStrokeEnabled: false
    property string trackInfoStrokeColor: "#cc000000"
    // For editLyricFamily. `setInEffect` is whether these rows show the set the
    // widget renders with: the track info follows the lyric font of that set
    // only.
    property bool trackInfoFontSameAsLyrics: true
    property int trackInfoFontWeight: Font.Normal
    property bool setInEffect: true

    signal plateModeEdited(string value)
    signal solidColorEdited(string value)
    signal textColorEdited(string value)
    signal strokeEnabledEdited(bool value)
    signal strokeColorEdited(string value)
    signal fontFamilyEdited(string value)
    signal fontWeightEdited(int value)
    signal overflowModeEdited(string value)
    signal animationModeEdited(string value)
    signal lineHeightPercentEdited(int value)
    signal showNextLineEdited(bool value)
    signal nextLineBlurPercentEdited(int value)
    signal secondaryLyricSourceEdited(string value)
    signal secondaryLyricColorEnabledEdited(bool value)
    signal secondaryLyricColorEdited(string value)
    signal secondaryLyricFontEnabledEdited(bool value)
    signal secondaryLyricFontFamilyEdited(string value)
    signal secondaryLyricFontSizeEdited(int value)
    signal secondaryLyricFontWeightEdited(int value)
    signal secondaryLyricFontItalicEdited(bool value)

    signal wordByWordEdited(bool value)
    signal syntheticWordByWordEdited(bool value)
    signal wordUnsungColorEdited(string value)
    signal wordActiveColorEdited(string value)
    signal wordSungColorEdited(string value)
    signal wordLiftEdited(bool value)
    signal wordLiftPercentEdited(int value)
    signal wordBrightnessEdited(bool value)
    signal wordBrightnessPercentEdited(int value)
    signal wordBlurGlowEdited(bool value)
    signal wordParticlesEdited(bool value)
    signal wordParticleColorEnabledEdited(bool value)
    signal wordParticleColorEdited(string value)

    signal trackInfoColorEdited(string value)
    signal trackInfoStrokeEnabledEdited(bool value)
    signal trackInfoStrokeColorEdited(string value)
    signal trackInfoFontWeightEdited(int value)

    // FontPolicy.lyricFamily() of the same key. Computed by the page and passed
    // in, the same remedy as wordLiftRowVisible above: computed here from
    // fontFamily instead, it loops, and so does TrackInfoSection's
    // trackInfoEffectiveFamily. The loops appear only for a stored value that
    // differs from the default declared in the component, which is why
    // tst_fontpicker.qml's test_pagesCreatedWithStoredFontKeys passes stored
    // values.
    required property string lyricEffectiveFamily
    // Computed by the page for the same reason.
    required property string secondaryLyricEffectiveFamily
    readonly property string systemFamily: Kirigami.Theme.defaultFont.family

    // A pick that moves the lyrics onto another family also writes their
    // weight, snapped onto one of the new family's real faces, and the
    // track-info weight too while the track info renders in that family. The
    // track-info weight is one key for both sets (DESIGN.md decision 76), so a
    // pick on the other set leaves it for the renderer to snap. Only from this
    // handler and TrackInfoSection's editTrackInfoFont, never from a binding:
    // the weight rows merely display the snapped value, for the reason
    // lineHeightSpinBox's comment gives. It captures what it compares against
    // before emitting, since each emit flows back into this component's
    // properties through the page.
    function editLyricFamily(stored) {
        const before = root.lyricEffectiveFamily;
        const after = FontPolicy.lyricFamily(root.fontCatalog, stored, root.systemFamily);
        const trackInfoFollows = root.trackInfoFontSameAsLyrics && root.setInEffect;
        const lyricWeight = root.fontWeight;
        const trackInfoWeight = root.trackInfoFontWeight;
        root.fontFamilyEdited(stored);
        if (after === before) {
            return;
        }
        root.fontWeightEdited(FontPolicy.renderWeight(root.fontCatalog, after, lyricWeight));
        if (trackInfoFollows) {
            root.trackInfoFontWeightEdited(FontPolicy.renderWeight(root.fontCatalog, after, trackInfoWeight));
        }
    }

    // Turning the colour switch on over a colour still at its key's default
    // copies the text colour in, at the alpha the secondary lyrics take from it
    // while the switch is off (decision 78), so nothing on screen moves. A text
    // colour that is no colour at all, as a configuration edited by hand can
    // hold, makes Qt.color() throw: the switch is written all the same, so that
    // the check box never shows a state the configuration does not have.
    function editSecondaryLyricColorEnabled(enabled) {
        if (enabled && ThemePolicy.isDefaultValue(root.secondaryLyricColor, root.secondaryLyricColorDefault)) {
            let copy = "";
            try {
                const text = Qt.color(root.textColor);
                copy = Qt.rgba(text.r, text.g, text.b, 0xad / 255).toString();
            } catch (error) {
                copy = "";
            }
            if (copy.length > 0) {
                root.secondaryLyricColorEdited(copy);
            }
        }
        root.secondaryLyricColorEnabledEdited(enabled);
    }

    // The same for the font switch (decision 78): it copies the main lyrics'
    // font in, so the preview does not move.
    function editSecondaryLyricFontEnabled(enabled) {
        const untouched = root.secondaryLyricFontFamily === root.secondaryLyricFontFamilyDefault
            && root.secondaryLyricFontSize === root.secondaryLyricFontSizeDefault
            && root.secondaryLyricFontWeight === root.secondaryLyricFontWeightDefault
            && root.secondaryLyricFontItalic === root.secondaryLyricFontItalicDefault;
        if (enabled && untouched) {
            const family = root.fontFamily;
            const size = root.fontSizeControl.value;
            const weight = root.fontWeight;
            root.secondaryLyricFontFamilyEdited(family);
            root.secondaryLyricFontSizeEdited(size);
            root.secondaryLyricFontWeightEdited(weight);
        }
        root.secondaryLyricFontEnabledEdited(enabled);
    }

    // As editLyricFamily does for the main lyrics. Turning italic on or off
    // writes no weight: the weight row and the renderer snap the stored one.
    function editSecondaryLyricFamily(stored) {
        const before = root.secondaryLyricEffectiveFamily;
        const after = FontPolicy.lyricFamily(root.fontCatalog, stored, root.systemFamily);
        const weight = root.secondaryLyricFontWeight;
        const italic = root.secondaryLyricFontItalic;
        root.secondaryLyricFontFamilyEdited(stored);
        if (after === before) {
            return;
        }
        root.secondaryLyricFontWeightEdited(FontPolicy.renderWeight(root.fontCatalog, after, weight, italic));
    }

    QQC2.ComboBox {
        Kirigami.FormData.label: i18n("Background:")
        model: [i18n("None"), i18n("Plasma theme"), i18n("Solid translucent color")]
        currentIndex: ["none", "ksvg", "solid"].indexOf(root.plateMode)
        onActivated: root.plateModeEdited(["none", "ksvg", "solid"][currentIndex])
    }
    ColorField {
        Kirigami.FormData.label: i18n("Background color:")
        visible: root.plateMode === "solid"
        value: root.solidColor
        onEdited: hexColor => root.solidColorEdited(hexColor)
    }
    ColorField {
        Kirigami.FormData.label: i18n("Text color:")
        value: root.textColor
        onEdited: hexColor => root.textColorEdited(hexColor)
    }
    FontPicker {
        objectName: "lyricFontPicker"
        Kirigami.FormData.label: i18n("Font:")
        // Fills the column up to a cap rather than sizing to its text, so no
        // family name can become what the page sizes itself to (see
        // formDescription below).
        Layout.fillWidth: true
        Layout.maximumWidth: Kirigami.Units.gridUnit * 20
        fontCatalog: root.fontCatalog
        storedFamily: root.fontFamily
        onFollowSystemPicked: root.editLyricFamily("")
        onFamilyPicked: family => root.editLyricFamily(family)
    }
    QQC2.SpinBox {
        Kirigami.FormData.label: i18n("Font size:")
        from: 10
        to: 96
        value: root.fontSizeControl.value
        onValueModified: root.fontSizeControl.value = value
    }
    WeightComboBox {
        objectName: "lyricWeightComboBox"
        Kirigami.FormData.label: i18n("Font weight:")
        fontCatalog: root.fontCatalog
        family: root.lyricEffectiveFamily
        storedWeight: root.fontWeight
        onWeightPicked: weight => root.fontWeightEdited(weight)
    }
    QQC2.SpinBox {
        objectName: "lineHeightSpinBox"
        Kirigami.FormData.label: i18n("Line height:")
        // A stored value below `from` on the desktop page is neither rejected
        // nor migrated: `value` is a one-way binding from
        // cfg_desktopLineHeight, QQC2 clamps only what it *displays*, and
        // onValueModified fires only on actual user interaction. So it stays
        // in the config file, through any number of dialog opens and saves,
        // until the user changes this control. Rendering is unaffected:
        // LyricsView's own clamp applies independently of what is stored
        // (DESIGN.md decision 69).
        from: root.lineHeightMin
        to: 200
        stepSize: 5
        value: root.lineHeightPercent
        onValueModified: root.lineHeightPercentEdited(value)
        textFromValue: (value, locale) => i18nc("@item:valuesuffix line height as a percentage of the font size", "%1%", value)
    }
    QQC2.CheckBox {
        Kirigami.FormData.label: i18n("Outline:")
        checked: root.strokeEnabled
        onToggled: root.strokeEnabledEdited(checked)
    }
    ColorField {
        Kirigami.FormData.label: i18n("Outline color:")
        visible: root.strokeEnabled
        value: root.strokeColor
        onEdited: hexColor => root.strokeColorEdited(hexColor)
    }
    // Above the secondary lyrics section, like the next line rows after them:
    // its heading would otherwise take them in.
    QQC2.ComboBox {
        Kirigami.FormData.label: i18n("Long lyrics:")
        model: [i18n("Fit text"), i18n("Wrap to two lines"), i18n("Marquee")]
        currentIndex: ["fit", "wrap", "marquee"].indexOf(root.overflowMode)
        onActivated: root.overflowModeEdited(["fit", "wrap", "marquee"][currentIndex])
    }
    QQC2.ComboBox {
        Kirigami.FormData.label: i18n("Line transition:")
        model: [i18n("None"), i18n("Fade"), i18n("Slide up")]
        currentIndex: ["none", "fade", "slide"].indexOf(root.animationMode)
        onActivated: root.animationModeEdited(["none", "fade", "slide"][currentIndex])
    }
    QQC2.CheckBox {
        objectName: "showNextLineCheckBox"
        Kirigami.FormData.label: i18n("Next line:")
        visible: root.nextLineSupported
        text: i18n("Show the next line")
        checked: root.showNextLine
        onToggled: root.showNextLineEdited(checked)
    }
    QQC2.SpinBox {
        objectName: "nextLineBlurSpinBox"
        Kirigami.FormData.label: i18n("Next line blur:")
        visible: root.nextLineSupported && root.showNextLine
        from: 0
        to: 100
        stepSize: 5
        value: root.nextLineBlurPercent
        onValueModified: root.nextLineBlurPercentEdited(value)
        textFromValue: (value, locale) => i18nc("@item:valuesuffix blur strength of the next line", "%1%", value)
    }

    Kirigami.Separator {
        objectName: "secondaryLyricSeparator"
        Kirigami.FormData.isSection: true
        Kirigami.FormData.label: i18n("Secondary lyrics")
    }
    QQC2.ComboBox {
        objectName: "secondaryLyricSourceComboBox"
        Kirigami.FormData.label: i18n("Secondary lyrics:")
        model: [i18n("Translation"), i18n("Romanization"),
                i18nc("@item:inlistbox secondary lyrics source", "None")]
        // What LyricsView shows for each value, an unknown one included.
        currentIndex: root.secondaryLyricSource === "none"
            ? 2
            : (root.secondaryLyricSource === "romanization" ? 1 : 0)
        onActivated: index => root.secondaryLyricSourceEdited(["translation", "romanization", "none"][index])
    }
    QQC2.CheckBox {
        objectName: "secondaryLyricColorCheckBox"
        Kirigami.FormData.label: i18n("Secondary lyrics color:")
        visible: root.secondaryLyricShown
        text: i18n("Set it separately from the main lyrics color")
        checked: root.secondaryLyricColorEnabled
        onToggled: root.editSecondaryLyricColorEnabled(checked)
    }
    ColorField {
        objectName: "secondaryLyricColorField"
        Kirigami.FormData.label: i18n("Color:")
        visible: root.secondaryLyricShown && root.secondaryLyricColorEnabled
        value: root.secondaryLyricColor
        onEdited: hexColor => root.secondaryLyricColorEdited(hexColor)
    }
    QQC2.CheckBox {
        objectName: "secondaryLyricFontCheckBox"
        Kirigami.FormData.label: i18n("Secondary lyrics font:")
        visible: root.secondaryLyricShown
        text: i18n("Set it separately from the main lyrics")
        checked: root.secondaryLyricFontEnabled
        onToggled: root.editSecondaryLyricFontEnabled(checked)
    }
    FontPicker {
        objectName: "secondaryLyricFontPicker"
        Kirigami.FormData.label: i18n("Font:")
        visible: root.secondaryLyricShown && root.secondaryLyricFontEnabled
        Layout.fillWidth: true
        Layout.maximumWidth: Kirigami.Units.gridUnit * 20
        fontCatalog: root.fontCatalog
        storedFamily: root.secondaryLyricFontFamily
        onFollowSystemPicked: root.editSecondaryLyricFamily("")
        onFamilyPicked: family => root.editSecondaryLyricFamily(family)
    }
    QQC2.SpinBox {
        objectName: "secondaryLyricFontSizeSpinBox"
        Kirigami.FormData.label: i18n("Font size:")
        visible: root.secondaryLyricShown && root.secondaryLyricFontEnabled
        from: 10
        to: 96
        value: root.secondaryLyricFontSize
        onValueModified: root.secondaryLyricFontSizeEdited(value)
    }
    WeightComboBox {
        objectName: "secondaryLyricWeightComboBox"
        Kirigami.FormData.label: i18n("Font weight:")
        visible: root.secondaryLyricShown && root.secondaryLyricFontEnabled
        fontCatalog: root.fontCatalog
        family: root.secondaryLyricEffectiveFamily
        storedWeight: root.secondaryLyricFontWeight
        italic: root.secondaryLyricFontItalic
        onWeightPicked: weight => root.secondaryLyricFontWeightEdited(weight)
    }
    QQC2.CheckBox {
        objectName: "secondaryLyricItalicCheckBox"
        Kirigami.FormData.label: i18n("Italic:")
        visible: root.secondaryLyricShown && root.secondaryLyricFontEnabled
        checked: root.secondaryLyricFontItalic
        onToggled: root.secondaryLyricFontItalicEdited(checked)
    }

    Kirigami.Separator {
        Kirigami.FormData.isSection: true
        Kirigami.FormData.label: i18n("Word-by-word")
    }
    QQC2.CheckBox {
        Kirigami.FormData.label: i18n("Word-by-word lyrics:")
        text: i18n("Highlight each word as it is sung")
        checked: root.wordByWord
        onToggled: root.wordByWordEdited(checked)
    }
    QQC2.Label {
        objectName: "formDescription"
        Layout.fillWidth: true
        // A wrapping Text still reports its *unwrapped* single-line width as
        // implicitWidth, and FormLayout sizes itself to the widest child's
        // preferred width, so a long enough sentence here silently widens the
        // whole config page. Neither Layout.fillWidth nor
        // Layout.preferredWidth: 0 prevents that; only an explicit cap does.
        //
        // Why this cap: Plasma's applet config dialog is gridUnit * 45 wide and
        // does not grow with its content, and FormLayout drops to one column
        // once this section's implicitWidth exceeds what the dialog leaves it,
        // which a cap only slightly wider already does in Chinese. A narrower
        // one wraps the Chinese glow and particle descriptions onto a second
        // line. With Plasma's default font, English is within a few pixels of
        // the one-column limit with all of the secondary lyrics rows shown, so
        // a longer English label or check box text on this page is likely to
        // tip it into one column.
        Layout.maximumWidth: Kirigami.Units.gridUnit * 26
        wrapMode: Text.WordWrap
        color: Kirigami.Theme.disabledTextColor
        font: Kirigami.Theme.smallFont
        text: i18n("Turn this on for word-by-word lyrics. The lyrics source has to support it (QQ Music and AMLL are the recommended first choices).")
    }
    QQC2.CheckBox {
        Kirigami.FormData.label: i18n("Simulate timing:")
        visible: root.wordByWord
        enabled: root.wordByWord
        checked: root.syntheticWordByWord
        text: i18n("Turn on simulated word-by-word for lyrics sources that do not support it")
        onToggled: root.syntheticWordByWordEdited(checked)
    }
    QQC2.Label {
        objectName: "formDescription"
        Layout.fillWidth: true
        Layout.maximumWidth: Kirigami.Units.gridUnit * 26
        wrapMode: Text.WordWrap
        visible: root.wordByWord
        color: Kirigami.Theme.disabledTextColor
        font: Kirigami.Theme.smallFont
        text: i18n("With this on, the word-by-word effect is simulated from the line timings, so it is less accurate.")
    }
    ColorField {
        visible: root.wordByWord
        Kirigami.FormData.label: i18n("Upcoming words:")
        value: root.wordUnsungColor
        onEdited: hexColor => root.wordUnsungColorEdited(hexColor)
    }
    ColorField {
        visible: root.wordByWord
        Kirigami.FormData.label: i18n("Current word:")
        value: root.wordActiveColor
        onEdited: hexColor => root.wordActiveColorEdited(hexColor)
    }
    ColorField {
        visible: root.wordByWord
        Kirigami.FormData.label: i18n("Sung words:")
        value: root.wordSungColor
        onEdited: hexColor => root.wordSungColorEdited(hexColor)
    }
    QQC2.CheckBox {
        Kirigami.FormData.label: i18n("Lift:")
        visible: root.wordByWord
        enabled: root.liftSupported
        checked: root.liftSupported && root.wordLift
        text: root.liftSupported
            ? i18n("Raise the word being sung")
            : i18n("Not available in a panel, which sets the widget height")
        onToggled: root.wordLiftEdited(checked)
    }
    QQC2.SpinBox {
        Kirigami.FormData.label: i18n("Lift height:")
        // One plain pass-through property on purpose, not a conjunction: see
        // wordLiftRowVisible's declaration.
        visible: root.wordLiftRowVisible
        from: 2
        to: 40
        value: root.wordLiftPercent
        onValueModified: root.wordLiftPercentEdited(value)
        textFromValue: (value, locale) => i18nc("@item:valuesuffix lift height as a percentage of the font size", "%1%", value)
    }
    QQC2.CheckBox {
        Kirigami.FormData.label: i18n("Brightening:")
        visible: root.wordByWord
        text: i18n("Brighten the word being sung")
        checked: root.wordBrightness
        onToggled: root.wordBrightnessEdited(checked)
    }
    QQC2.SpinBox {
        Kirigami.FormData.label: i18n("Brightness:")
        visible: root.wordByWord && root.wordBrightness
        from: 10
        to: 100
        stepSize: 5
        value: root.wordBrightnessPercent
        onValueModified: root.wordBrightnessPercentEdited(value)
        textFromValue: (value, locale) => i18nc("@item:valuesuffix how far the sung word is brightened", "%1%", value)
    }
    QQC2.CheckBox {
        Kirigami.FormData.label: i18n("Blurred glow:")
        visible: root.wordByWord
        text: i18n("Turn on lyric glow")
        checked: root.wordBlurGlow
        onToggled: root.wordBlurGlowEdited(checked)
    }
    QQC2.Label {
        objectName: "formDescription"
        Layout.fillWidth: true
        Layout.maximumWidth: Kirigami.Units.gridUnit * 26
        wrapMode: Text.WordWrap
        visible: root.wordByWord
        color: Kirigami.Theme.disabledTextColor
        font: Kirigami.Theme.smallFont
        text: i18n("With this on, a glow is overlaid on word-by-word lyrics for a more elegant look, at a slight performance cost.")
    }
    QQC2.CheckBox {
        objectName: "wordParticlesCheckBox"
        Kirigami.FormData.label: i18n("Particles:")
        visible: root.wordByWord
        text: i18n("Turn on lyric particle animation")
        checked: root.wordParticles
        onToggled: root.wordParticlesEdited(checked)
    }
    QQC2.Label {
        objectName: "formDescription"
        Layout.fillWidth: true
        Layout.maximumWidth: Kirigami.Units.gridUnit * 26
        wrapMode: Text.WordWrap
        visible: root.wordByWord
        color: Kirigami.Theme.disabledTextColor
        font: Kirigami.Theme.smallFont
        text: i18n("With this on, particles show the live progress of word-by-word lyrics, at a slight performance cost.")
    }
    QQC2.CheckBox {
        objectName: "wordParticleColorCheckBox"
        Kirigami.FormData.label: i18n("Particle color:")
        visible: root.wordByWord && root.wordParticles
        text: i18n("Use a separate particle color")
        checked: root.wordParticleColorEnabled
        onToggled: root.wordParticleColorEnabledEdited(checked)
    }
    ColorField {
        objectName: "wordParticleColorField"
        Kirigami.FormData.label: i18n("Color:")
        // The particles are drawn opaque whatever this holds.
        alphaEnabled: false
        visible: root.wordByWord && root.wordParticles && root.wordParticleColorEnabled
        value: root.wordParticleColor
        onEdited: hexColor => root.wordParticleColorEdited(hexColor)
    }

    Kirigami.Separator {
        objectName: "trackInfoColorsSeparator"
        Kirigami.FormData.isSection: true
        Kirigami.FormData.label: i18n("Track info colors")
        visible: root.showTrackInfo
    }
    ColorField {
        Kirigami.FormData.label: i18n("Text color:")
        visible: root.showTrackInfo
        value: root.trackInfoColor
        onEdited: hexColor => root.trackInfoColorEdited(hexColor)
    }
    QQC2.CheckBox {
        Kirigami.FormData.label: i18n("Outline:")
        visible: root.showTrackInfo
        checked: root.trackInfoStrokeEnabled
        onToggled: root.trackInfoStrokeEnabledEdited(checked)
    }
    ColorField {
        Kirigami.FormData.label: i18n("Outline color:")
        visible: root.showTrackInfo && root.trackInfoStrokeEnabled
        value: root.trackInfoStrokeColor
        onEdited: hexColor => root.trackInfoStrokeColorEdited(hexColor)
    }
}
