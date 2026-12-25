.pragma library

// DESIGN.md decision 30. Both main.qml (what is drawn) and the appearance pages
// (what the weight list offers) go through these functions, so the two cannot
// disagree. `catalog` is the FontCatalog singleton; `systemFamily` is
// Kirigami.Theme.defaultFont.family, passed in because a .pragma library script
// cannot reach Kirigami itself.

// The Plasma font under the name the catalog lists it by. kdeglobals keeps
// whatever name the font was picked under, which need not be the name the
// current locale lists ("Microsoft YaHei" where zh_CN lists "微软雅黑"); without
// this, following the Plasma font and picking the same font from the list would
// be two different effective families.
function plasmaFamily(catalog, systemFamily) {
    if (!systemFamily) {
        return systemFamily;
    }
    const listed = catalog.resolveFamily(systemFamily);
    return listed.length > 0 ? listed : systemFamily;
}

// `stored` is <form>FontFamily or <form>SecondaryLyricFontFamily (decision 78).
function lyricFamily(catalog, stored, systemFamily) {
    if (!stored) {
        return plasmaFamily(catalog, systemFamily);
    }
    const listed = catalog.resolveFamily(stored);
    return listed.length > 0 ? listed : plasmaFamily(catalog, systemFamily);
}

function trackInfoFamily(catalog, sameAsLyrics, stored, lyricEffectiveFamily, systemFamily) {
    return sameAsLyrics ? lyricEffectiveFamily : lyricFamily(catalog, stored, systemFamily);
}

function isMissing(catalog, stored) {
    return !!stored && catalog.resolveFamily(stored).length === 0;
}

// DESIGN.md decision 78: a family without italics, which Qt slants from an
// upright face itself, is weighed by its upright faces.
function weightFaces(catalog, family, italic) {
    if (italic) {
        const italics = catalog.italicWeights(family);
        if (italics.length > 0) {
            return italics;
        }
    }
    return catalog.weights(family);
}

// One of the family's real faces, so that fontconfig never synthesizes bold.
function renderWeight(catalog, family, storedWeight, italic) {
    return catalog.snapWeight(weightFaces(catalog, family, italic), storedWeight);
}
