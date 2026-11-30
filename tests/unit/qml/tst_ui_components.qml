import QtQuick
import QtQuick.Controls
import QtTest
import "../../../qml/theme"
import "../../../qml/components"
import "../../../qml/dialogs"

Item {
    id: root
    width: 800
    height: 600

    function findChildByType(item, typeSubstring) {
        if (!item) return null
        var t = item.toString()
        if (t.indexOf(typeSubstring) !== -1) return item
        if (item.contentItem) {
            var fromContent = findChildByType(item.contentItem, typeSubstring)
            if (fromContent) return fromContent
        }
        var kids = item.children || []
        for (var i = 0; i < kids.length; ++i) {
            var found = findChildByType(kids[i], typeSubstring)
            if (found) return found
        }
        return null
    }

    function collectButtons(item, outList) {
        if (!item) return
        if (item.toString().indexOf("CustomButton") !== -1) {
            outList.push(item)
            return
        }
        if (item.contentItem) {
            collectButtons(item.contentItem, outList)
        }
        var kids = item.children || []
        for (var i = 0; i < kids.length; ++i) {
            collectButtons(kids[i], outList)
        }
    }

    Component {
        id: textFieldComp
        CustomTextField {
            width: 240
            placeholderText: "Enter your username"
        }
    }

    Component {
        id: closeDialogComp
        CloseConfirmDialog {}
    }

    Component {
        id: needReviewComp
        NeedReviewDialog {}
    }

    Component {
        id: taskDetailsComp
        TaskDetailsDialog {}
    }

    TestCase {
        name: "DeskmonUiComponentsTests"
        when: windowShown

        function test_lang_dictionary_parity_and_switching() {
            var enKeys = Object.keys(Lang.strings.en)
            var idKeys = Object.keys(Lang.strings.id)
            compare(enKeys.length, idKeys.length, "en and id dictionaries must have identical key count")
            verify(enKeys.length >= 294)

            for (var i = 0; i < enKeys.length; ++i) {
                var k = enKeys[i]
                verify(Lang.strings.id.hasOwnProperty(k), "Missing 'id' translation for key: " + k)
                verify(String(Lang.strings.en[k]).length > 0, "Empty 'en' translation for key: " + k)
                verify(String(Lang.strings.id[k]).length > 0, "Empty 'id' translation for key: " + k)
            }

            Lang.currentLanguage = "en"
            compare(Lang.t("Close Application"), "Close Application")
            compare(Lang.t("Run in Tray"), "Run in Tray")
            compare(Lang.t("Keep in Menu Bar"), "Keep in Menu Bar")

            Lang.currentLanguage = "id"
            compare(Lang.t("Close Application"), "Tutup Aplikasi")
            compare(Lang.t("Run in Tray"), "Jalankan di Tray")
            compare(Lang.t("Keep in Menu Bar"), "Biarkan di Menu Bar")

            var fallbackKey = "__non_existent_unit_test_key__"
            compare(Lang.t(fallbackKey), fallbackKey)
        }

        function test_theme_dark_and_light_palette() {
            Theme.isDarkMode = false
            compare(String(Theme.backgroundColor).toLowerCase(), "#e8edf3")
            compare(String(Theme.cardColor).toLowerCase(), "#ffffff")

            Theme.isDarkMode = true
            compare(String(Theme.backgroundColor).toLowerCase(), "#121212")
            compare(String(Theme.cardColor).toLowerCase(), "#1e1e1e")

            var semi = Theme.alpha("#ff0000", 0.5)
            fuzzyCompare(semi.a, 0.5, 0.02)
        }

        function test_custom_text_field_placeholder_hides_on_input() {
            var field = createTemporaryObject(textFieldComp, root)
            verify(field !== null)
            compare(field.leftPadding, 12)

            var bgKids = field.background.children
            var placeholderItem = null
            for (var i = 0; i < bgKids.length; ++i) {
                if (bgKids[i].toString().indexOf("QQuickText") !== -1) {
                    placeholderItem = bgKids[i]
                    break
                }
            }
            verify(placeholderItem !== null)
            compare(placeholderItem.visible, true)

            field.text = "Deskmon"
            compare(placeholderItem.visible, false, "Placeholder must hide immediately when text is non-empty")

            field.text = ""
            compare(placeholderItem.visible, true)

            field.leftIconSource = "qrc:/icons/search.svg"
            compare(field.leftPadding, 40)
        }

        function test_close_confirm_dialog_os_labels_and_signals() {
            Lang.currentLanguage = "en"
            var dlg = createTemporaryObject(closeDialogComp, root)
            verify(dlg !== null)
            compare(dlg.isMacOS, Qt.platform.os === "osx")

            var quitSpy = createTemporaryObject(signalSpyComp, root, { target: dlg, signalName: "quitRequested" })
            var traySpy = createTemporaryObject(signalSpyComp, root, { target: dlg, signalName: "minimizeToTrayRequested" })

            dlg.open()
            var buttons = []
            collectButtons(dlg.contentItem, buttons)
            compare(buttons.length, 2)
            compare(buttons[0].text, "Quit")
            compare(buttons[1].text, dlg.isMacOS ? "Keep in Menu Bar" : "Run in Tray")

            buttons[1].clicked()
            compare(traySpy.count, 1)

            dlg.open()
            buttons[0].clicked()
            compare(quitSpy.count, 1)
        }

        function test_need_review_dialog_placeholder_and_submit() {
            logger.reset()
            var dlg = createTemporaryObject(needReviewComp, root)
            verify(dlg !== null)

            dlg.openWithTaskId(321, logger)
            var textArea = findChildByType(dlg.contentItem, "TextArea")
            verify(textArea !== null)
            compare(textArea.text, "")
            verify(textArea.placeholderText.length > 0)

            var buttons = []
            collectButtons(dlg.contentItem, buttons)
            compare(buttons.length, 2)
            var submitBtn = buttons[1]
            compare(submitBtn.enabled, false)

            // Typing hides placeholderText to prevent text collision
            textArea.text = "Deskmon verification needed"
            compare(textArea.placeholderText, "")
            compare(submitBtn.enabled, true)

            // Max length clamp (500 chars)
            var overlong = new Array(551).join("a")
            textArea.text = overlong
            compare(textArea.text.length, 500)

            textArea.text = "  Need manager check  "
            submitBtn.clicked()
            compare(logger.lastSubmittedTaskId, 321)
            compare(logger.lastNeedReviewReason, "Need manager check")
            dlg.close()
        }

        function test_task_details_dialog_placeholder_and_actions() {
            logger.reset()
            var dlg = createTemporaryObject(taskDetailsComp, root)
            verify(dlg !== null)

            dlg.show(777, "finish", -1)
            var textArea = findChildByType(dlg.contentItem, "TextArea")
            verify(textArea !== null)
            compare(textArea.text, "")
            verify(textArea.placeholderText.length > 0)

            var buttons = []
            collectButtons(dlg.contentItem, buttons)
            compare(buttons.length, 2)
            var skipBtn = buttons[0]
            var submitBtn = buttons[1]
            compare(submitBtn.enabled, false)

            textArea.text = "Completed CI/CD and unit test expansion"
            compare(textArea.placeholderText, "")
            compare(submitBtn.enabled, true)

            submitBtn.clicked()
            compare(logger.lastSubmittedTaskId, 777)
            compare(logger.lastSubmittedDetails, "Completed CI/CD and unit test expansion")
            compare(logger.lastSubmittedAction, "finish")

            dlg.show(888, "switch", 889)
            skipBtn.clicked()
            compare(logger.lastClosedAction, "switch")
            dlg.close()
        }
    }

    Component {
        id: signalSpyComp
        SignalSpy {}
    }
}
