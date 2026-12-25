import QtQuick
import org.kde.kirigami as Kirigami

import "ThemePolicy.js" as ThemePolicy

// DESIGN.md decision 76. A component of its own rather than a few properties on
// main.qml, which is a PlasmoidItem the QML test suite cannot instantiate.
QtObject {
    id: theme

    // Plasmoid.configuration, or any object with the same keys.
    required property var configuration
    // "desktop" or "panel": the key prefix, not Plasmoid.formFactor.
    required property string formFactor
    // Passed in, because this QtObject has no Kirigami.Theme of its own to
    // read.
    required property bool styleDark
    // Whether the widget's root item has a parent. Until it has one the theme
    // does not settle at all: a container that parents the item a turn after
    // creating it would otherwise have the style's colour arrive as a switch.
    property bool mounted: true
    // Kirigami makes its durations 0 or 1 ms when animations are off.
    property int transitionMs: Kirigami.Units.veryLongDuration

    readonly property bool wantDark: ThemePolicy.isDark(theme.styleDark,
        theme.configuration[ThemePolicy.modeKey(theme.formFactor)])
    // Follows wantDark by assignment, never by a binding: a switch has to set
    // `transitioning` first, so that every colour depending on `dark` sees it
    // already true when it re-evaluates. As a binding, `dark` could update
    // before or after the Behaviors' `enabled` did.
    property bool dark: false
    property bool transitioning: false
    readonly property string prefix: ThemePolicy.keyPrefix(theme.formFactor, theme.dark)

    function value(suffix) {
        return theme.configuration[theme.prefix + suffix];
    }

    property bool settled: false
    property Timer settleTimer: Timer {
        interval: theme.transitionMs
        onTriggered: theme.transitioning = false
    }

    onWantDarkChanged: {
        if (!theme.settled) {
            theme.dark = theme.wantDark;
            return;
        }
        if (theme.wantDark === theme.dark) {
            return;
        }
        if (theme.transitionMs > 1) {
            theme.transitioning = true;
            theme.settleTimer.restart();
        }
        theme.dark = theme.wantDark;
    }

    // styleDark is only right on an item that has a parent: before that the
    // widget's Kirigami.Theme reads #000000, whatever the style, and the
    // style's colour arrives in the same turn of the event loop as the parent.
    // So main.qml calls this whenever the root item's parent changes, and
    // whatever styleDark does for the rest of that turn is it settling, not a
    // switch.
    function holdStill() {
        theme.settled = false;
        theme.dark = theme.wantDark;
        Qt.callLater(theme.settle);
    }
    function settle() {
        theme.dark = theme.wantDark;
        theme.settled = theme.mounted;
    }

    Component.onCompleted: theme.holdStill()
}
