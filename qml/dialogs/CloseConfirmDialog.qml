import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../theme"
import "../components"

Dialog {
    id: root
    title: ""
    parent: Overlay.overlay
    anchors.centerIn: Overlay.overlay
    modal: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    margins: 24
    implicitWidth: 430
    implicitHeight: contentCol.implicitHeight + 48
    width: Overlay.overlay ? Math.min(430, Math.max(320, Overlay.overlay.width - 48)) : 430
    height: contentCol.implicitHeight + 48

    readonly property bool isMacOS: Qt.platform.os === "osx"

    signal minimizeToTrayRequested()
    signal quitRequested()

    padding: 0
    topPadding: 0
    bottomPadding: 0
    leftPadding: 0
    rightPadding: 0
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0

    background: Rectangle {
        color: "transparent"
        radius: Theme.radiusLarge
    }

    contentItem: Rectangle {
        implicitWidth: root.width
        implicitHeight: contentCol.implicitHeight + 48
        color: Theme.cardColor
        radius: Theme.radiusLarge
        border.width: 1
        border.color: Theme.borderColor
        clip: true

        ColumnLayout {
            id: contentCol
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 24
            spacing: 16

            // Header: Icon + Title + Close button
            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Rectangle {
                    Layout.preferredWidth: 42
                    Layout.preferredHeight: 42
                    radius: Theme.radiusMedium
                    color: Qt.alpha(Theme.primaryColor, 0.14)
                    border.width: 1
                    border.color: Qt.alpha(Theme.primaryColor, 0.32)

                    Image {
                        anchors.centerIn: parent
                        width: 22
                        height: 22
                        source: "qrc:/icon.png"
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        mipmap: true
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2

                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        text: Lang.t("Close Application")
                        font.pixelSize: 17
                        font.family: "Segoe UI"
                        font.weight: Font.DemiBold
                        color: Theme.textColor
                    }

                    Label {
                        Layout.fillWidth: true
                        text: root.isMacOS ? Lang.t("macOS Menu Bar") : Lang.t("System Tray")
                        font.pixelSize: 12
                        font.family: "Segoe UI"
                        font.weight: Font.Medium
                        color: Theme.lightTextColor
                    }
                }

                Button {
                    id: dismissBtn
                    Layout.preferredWidth: 30
                    Layout.preferredHeight: 30
                    Layout.alignment: Qt.AlignTop
                    padding: 0
                    flat: true
                    onClicked: root.close()
                    background: Rectangle {
                        radius: 6
                        color: dismissBtn.hovered ? Qt.alpha(Theme.textColor, 0.08) : "transparent"
                    }
                    contentItem: Text {
                        text: "×"
                        font.pixelSize: 19
                        color: Theme.lightTextColor
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }

            // Explanation box
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: descLabel.implicitHeight + 24
                radius: Theme.radiusMedium
                color: Theme.isDarkMode ? Qt.rgba(1, 1, 1, 0.04) : Theme.cardHeaderColor
                border.width: 1
                border.color: Theme.dividerColor

                Label {
                    id: descLabel
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: 12
                    wrapMode: Text.Wrap
                    lineHeight: 1.4
                    font.pixelSize: 13
                    font.family: "Segoe UI"
                    color: Theme.textColor
                    text: root.isMacOS
                          ? Lang.t("Do you want to keep Deskmon running in the Menu Bar or quit the application completely?")
                          : Lang.t("Do you want to keep Deskmon running in the System Tray or quit the application completely?")
                }
            }

            // Footer: Quit + Run in Tray
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 2
                spacing: 10

                Item { Layout.fillWidth: true }

                CustomButton {
                    Layout.preferredWidth: 120
                    Layout.preferredHeight: 36
                    text: Lang.t("Quit")
                    btnColor: Theme.dangerColor
                    btnHoverColor: Qt.lighter(Theme.dangerColor, 1.1)
                    btnTextColor: "#ffffff"
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    onClicked: {
                        root.close()
                        root.quitRequested()
                    }
                }

                CustomButton {
                    Layout.preferredWidth: 155
                    Layout.preferredHeight: 36
                    text: root.isMacOS ? Lang.t("Keep in Menu Bar") : Lang.t("Run in Tray")
                    btnColor: Theme.primaryColor
                    btnHoverColor: Qt.lighter(Theme.primaryColor, 1.1)
                    btnTextColor: "#ffffff"
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    onClicked: {
                        root.close()
                        root.minimizeToTrayRequested()
                    }
                }
            }
        }
    }
}
