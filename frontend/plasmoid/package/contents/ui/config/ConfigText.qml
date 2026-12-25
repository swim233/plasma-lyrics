import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// These text keys are shared between the two form factors rather than being
// per-form-factor appearance (DESIGN.md decision 40), so they are not
// duplicated onto the desktop and panel tabs: the same key edited in two
// places would look like two independent settings. "Shared" there means shared
// between this widget's desktop and panel halves and nothing more -- like
// every key outside the "Global settings" and "Lyrics Service" tabs, they are
// per widget instance, which is what the banner below spells out.
Kirigami.ScrollablePage {
    id: page

    property string cfg_idleText
    property string cfg_notFoundText
    property string cfg_noLyricText
    property string cfg_networkErrorText
    property bool cfg_emptyTextUseDefault: true

    ColumnLayout {
        width: parent.width
        spacing: Kirigami.Units.largeSpacing

        // DESIGN.md decision 18: the frontend keys are per-instance, and two
        // widgets out at once is a supported arrangement (DESIGN.md section
        // 2.1). The tabs that do reach every widget say so in their own
        // banners, so silence here would read as "shared".
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: true
            type: Kirigami.MessageType.Information
            text: i18n("These settings affect this widget only; other widgets are not affected.")
        }

        Kirigami.FormLayout {
            Layout.fillWidth: true
            QQC2.CheckBox {
                objectName: "emptyTextUseDefaultCheckBox"
                Kirigami.FormData.label: i18n("Empty text:")
                text: i18n("Use localized default messages")
                checked: page.cfg_emptyTextUseDefault
                onToggled: page.cfg_emptyTextUseDefault = checked
            }
            QQC2.TextField {
                Kirigami.FormData.label: i18n("Not playing text:")
                text: page.cfg_idleText
                placeholderText: i18n("No media is playing")
                onTextEdited: page.cfg_idleText = text
            }
            QQC2.TextField {
                Kirigami.FormData.label: i18n("Lyrics not found text:")
                text: page.cfg_notFoundText
                placeholderText: i18n("Lyrics not found")
                onTextEdited: page.cfg_notFoundText = text
            }
            QQC2.TextField {
                Kirigami.FormData.label: i18n("No lyrics text:")
                text: page.cfg_noLyricText
                placeholderText: i18n("Instrumental track, enjoy the music")
                onTextEdited: page.cfg_noLyricText = text
            }
            QQC2.TextField {
                Kirigami.FormData.label: i18n("Network error text:")
                text: page.cfg_networkErrorText
                placeholderText: i18n("Network error, cannot fetch lyrics")
                onTextEdited: page.cfg_networkErrorText = text
            }
        }
    }
}
