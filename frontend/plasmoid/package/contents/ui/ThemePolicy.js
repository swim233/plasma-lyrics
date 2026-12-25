.pragma library

// DESIGN.md decision 76: the appearance keys that come in two sets. The dark
// set is the original <form><Suffix> key, the light set the <form>Light<Suffix>
// key. Every other key is shared by both sets.
//
// Each suffix maps to its dark key's default, which has to equal that key's
// <default> in main.xml: the migration below tells a customised set from an
// untouched one by comparing against these. tst_configschema reads this
// table straight out of this file and checks it against main.xml, so keep
// one `Suffix: value,` per line between the two marker comments.
//
// BEGIN darkDefaults
var darkDefaults = {
    desktop: {
        PlateMode: "ksvg",
        SolidColor: "#99000000",
        TextColor: "#fffaf5",
        Stroke: false,
        StrokeColor: "#cc000000",
        FontFamily: "",
        FontSize: 34,
        FontWeight: 700,
        Overflow: "fit",
        Animation: "slide",
        ShowNextLine: true,
        NextLineBlur: 25,
        SecondaryLyricSource: "translation",
        SecondaryLyricColorEnabled: false,
        SecondaryLyricColor: "#adfffaf5",
        SecondaryLyricFontEnabled: false,
        SecondaryLyricFontFamily: "",
        SecondaryLyricFontSize: 34,
        SecondaryLyricFontWeight: 700,
        SecondaryLyricFontItalic: false,
        LineHeight: 125,
        WordByWord: true,
        WordByWordSynthetic: false,
        WordUnsungColor: "#8cfffaf5",
        WordActiveColor: "#e6fffaf5",
        WordSungColor: "#c4fffaf5",
        WordLift: true,
        WordLiftPercent: 14,
        WordBrightness: true,
        WordBrightnessPercent: 60,
        WordBlurGlow: false,
        WordParticles: true,
        WordParticleColorEnabled: false,
        WordParticleColor: "#fffaf5",
        TrackInfoColor: "#b3fffaf5",
        TrackInfoStroke: false,
        TrackInfoStrokeColor: "#cc000000",
    },
    panel: {
        PlateMode: "ksvg",
        SolidColor: "#99000000",
        TextColor: "#fffaf5",
        Stroke: false,
        StrokeColor: "#cc000000",
        FontFamily: "",
        FontSize: 16,
        FontWeight: 400,
        Overflow: "fit",
        Animation: "fade",
        SecondaryLyricSource: "none",
        SecondaryLyricColorEnabled: false,
        SecondaryLyricColor: "#adfffaf5",
        SecondaryLyricFontEnabled: false,
        SecondaryLyricFontFamily: "",
        SecondaryLyricFontSize: 16,
        SecondaryLyricFontWeight: 400,
        SecondaryLyricFontItalic: false,
        LineHeight: 125,
        WordByWord: true,
        WordByWordSynthetic: false,
        WordUnsungColor: "#8cfffaf5",
        WordActiveColor: "#e6fffaf5",
        WordSungColor: "#c4fffaf5",
        WordBrightness: true,
        WordBrightnessPercent: 60,
        WordBlurGlow: false,
        WordParticles: true,
        WordParticleColorEnabled: false,
        WordParticleColor: "#fffaf5",
        TrackInfoColor: "#b3fffaf5",
        TrackInfoStroke: false,
        TrackInfoStrokeColor: "#cc000000",
    },
};
// END darkDefaults

// `formFactor` is "desktop" or "panel", the key prefix, not
// Plasmoid.formFactor.
function themedSuffixes(formFactor) {
    return Object.keys(darkDefaults[formFactor]);
}

function keyPrefix(formFactor, dark) {
    return dark ? formFactor : formFactor + "Light";
}

function modeKey(formFactor) {
    return formFactor + "ThemeMode";
}

// qGray() below 192, the rule plasma-integration's
// KHintsSettings::determineColorScheme() and xdg-desktop-portal-kde's
// readFdoColorScheme() apply to the window background (decision 76).
// PlasmaStyle::isDark(), for the config pages, applies the same rule in C++.
function isDarkBackground(color) {
    const gray = Math.floor((Math.round(color.r * 255) * 11
                             + Math.round(color.g * 255) * 16
                             + Math.round(color.b * 255) * 5) / 32);
    return gray < 192;
}

function isDark(styleDark, mode) {
    if (mode === "dark") {
        return true;
    }
    if (mode === "light") {
        return false;
    }
    return styleDark === true;
}

// Colours compare case-insensitively: a hand-edited "#FFFAF5" is the
// default, not a customisation.
function isDefaultValue(value, defaultValue) {
    if (typeof defaultValue === "string" && defaultValue.startsWith("#") && typeof value === "string") {
        return value.toLowerCase() === defaultValue;
    }
    return value === defaultValue;
}

// Version 2 (DESIGN.md decision 78) moves the second line onto the secondary
// lyric keys, in all four sets. The old keys stay in main.xml for this alone.
//
// Version 1 creates the light set. A customised dark set is copied across, so
// that the instance looks the same under either Plasma style. Whole sets, never
// key by key: a custom colour next to a light default of its neighbour would be
// a combination nobody picked.
//
// Decision 80's next line pair needs no version of its own, because its light
// defaults are its dark ones.
//
// A version 0 instance takes version 2's step first, so that version 1's
// judges and copies the dark set by the suffixes above, and the light copy
// lands on the new keys too.
function migrateConfiguration(configuration) {
    const currentVersion = 2;
    const version = configuration.themeConfigVersion;
    if (version >= currentVersion) {
        return false;
    }
    for (const formFactor of Object.keys(darkDefaults)) {
        for (const dark of [true, false]) {
            const prefix = keyPrefix(formFactor, dark);
            configuration[prefix + "SecondaryLyricSource"] = configuration[prefix + "ShowTranslation"]
                ? configuration[prefix + "SecondLineSource"]
                : "none";
            configuration[prefix + "SecondaryLyricColorEnabled"] = configuration[prefix + "SecondLineColorEnabled"];
            configuration[prefix + "SecondaryLyricColor"] = configuration[prefix + "SecondLineColor"];
        }
    }
    if (version < 1) {
        for (const formFactor of Object.keys(darkDefaults)) {
            const defaults = darkDefaults[formFactor];
            const suffixes = Object.keys(defaults);
            const customised = suffixes.some(
                suffix => !isDefaultValue(configuration[formFactor + suffix], defaults[suffix]));
            if (!customised) {
                continue;
            }
            for (const suffix of suffixes) {
                configuration[keyPrefix(formFactor, false) + suffix] = configuration[formFactor + suffix];
            }
        }
    }
    configuration.themeConfigVersion = currentVersion;
    return true;
}
