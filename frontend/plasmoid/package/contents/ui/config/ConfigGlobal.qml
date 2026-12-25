import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import io.github.swim233.lyrics

// DESIGN.md decisions 41 and 79. The global offset lives in the LyricStore
// SQLite database rather than kcfg (unlike every other tab), so this page
// cannot use the cfg_ auto-binding the other tabs rely on -- it goes through
// KDE's official non-kcfg hooks instead: `AppletConfiguration.qml`'s Apply/OK
// path calls saveConfig() and gates the Apply button on unsavedChanges.
Kirigami.ScrollablePage {
    id: page

    // Both read by AppletConfiguration.qml; OffsetSaver holds the rules.
    // unsavedChanges has to stay an alias, not a binding to
    // saver.unsavedChanges: after a failed global save OffsetSaver re-sends
    // unsavedChangesChanged with the value unchanged, and only an alias
    // passes that on to AppletConfiguration.qml. Behind a binding the page
    // would not notify, Apply would stay disabled, and no test would notice:
    // the QML tests never instantiate this page.
    readonly property alias unsavedChanges: saver.unsavedChanges
    function saveConfig() { saver.save(); }

    // The error messages below only reach the user on the Apply button's own
    // path (line numbers from plasma-desktop 6.7.5's AppletConfiguration.qml).
    // Every other way of applying leaves this page before a global failure
    // can be shown and before the per-song answer arrives. That value is
    // still written; only its answer is dropped with this page's LyricSource.
    // - OK (:454-459, and Enter at :480) calls applyAction.trigger() and then
    //   unconditionally closes the dialog. closing()'s "don't close with
    //   unsaved changes" guard (:42-47) reads applyButton.enabled, which
    //   applyAction has already cleared at :467.
    // - Apply in the shell's "the current page has unsaved changes" prompt
    //   (:388-391) applies and then goes on to the next page or closes.
    // - After Apply, Cancel or Escape (:472-481) and switching to another
    //   page (openCategory(), :290-296) no longer prompt, since Apply
    //   disabled the button, so a per-song answer still on its way is lost.
    // Kept anyway: see DESIGN.md decision 41's accepted-residue note.

    GlobalConfig { id: globalConfig }
    LyricSource { id: lyricSource }
    TrackOffsetEditor {
        id: trackOffset
        source: lyricSource
    }
    OffsetSaver {
        id: saver
        config: globalConfig
        editor: trackOffset
    }

    ColumnLayout {
        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: true
            type: Kirigami.MessageType.Information
            text: i18n("This setting affects every Desktop Lyrics widget and takes effect immediately, without restarting the lyrics service.")
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: saver.saveFailed
            type: Kirigami.MessageType.Error
            text: i18n("Could not save the global offset. The setting was not applied.")
        }

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: trackOffset.saveError.length > 0
            type: Kirigami.MessageType.Error
            // Complete sentences, each translated whole.
            text: trackOffset.saveErrorDetail.length > 0
                ? i18n("Could not save this song's offset. The setting was not applied.")
                    + "\n" + trackOffset.saveErrorDetail
                : i18n("Could not save this song's offset. The setting was not applied.")
        }

        Kirigami.FormLayout {
            Layout.fillWidth: true
            QQC2.CheckBox {
                Kirigami.FormData.label: i18n("Lyric offset:")
                text: i18n("Use one offset for all songs")
                checked: globalConfig.enabled
                onToggled: globalConfig.enabled = checked
            }
            QQC2.Label {
                visible: globalConfig.enabled
                Layout.fillWidth: true
                // Capped for the reason AppearanceSection's formDescription
                // gives.
                Layout.maximumWidth: Kirigami.Units.gridUnit * 26
                wrapMode: Text.WordWrap
                color: Kirigami.Theme.disabledTextColor
                font: Kirigami.Theme.smallFont
                text: i18n("Each song's effective offset is the global offset plus its own offset. The context menu only changes the song's own offset.")
            }
            QQC2.SpinBox {
                Kirigami.FormData.label: i18n("Global offset:")
                visible: globalConfig.enabled
                from: -globalConfig.maximumOffsetMs
                to: globalConfig.maximumOffsetMs
                stepSize: 100
                value: globalConfig.offsetMs
                textFromValue: (value, locale) => i18n("%1 ms", value)
                onValueModified: globalConfig.offsetMs = value
            }
            QQC2.Label {
                Kirigami.FormData.label: i18n("Current song:")
                Layout.fillWidth: true
                Layout.maximumWidth: Kirigami.Units.gridUnit * 26
                wrapMode: Text.Wrap
                enabled: trackOffset.disabledReason !== "no-song"
                text: trackOffset.songText
            }
            RowLayout {
                Kirigami.FormData.label: i18n("This song's offset:")
                spacing: Kirigami.Units.smallSpacing
                QQC2.SpinBox {
                    from: -globalConfig.maximumOffsetMs
                    to: globalConfig.maximumOffsetMs
                    stepSize: 100
                    enabled: trackOffset.disabledReason === ""
                    value: trackOffset.value
                    textFromValue: (value, locale) => i18n("%1 ms", value)
                    onValueModified: trackOffset.edit(value)
                }
                QQC2.Label {
                    visible: text.length > 0
                    color: Kirigami.Theme.disabledTextColor
                    text: trackOffset.disabledReasonText
                }
            }
            QQC2.Label {
                Kirigami.FormData.label: i18n("Effective offset:")
                visible: globalConfig.enabled
                text: saver.effectiveOffsetText
            }
        }
    }
}
