import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.mauikit.controls as Maui

StepCard {
    id: root

    readonly property var phases: [
        qsTr("Prepare storage"),
        qsTr("Install the base system"),
        qsTr("Configure locale, keyboard, and storage"),
        qsTr("Configure the installed system"),
        qsTr("Configure the kernel and initramfs"),
        qsTr("Configure UEFI boot"),
        qsTr("Finalize"),
        qsTr("Finish and report success")
    ]
    property bool mockStopped: false
    function requestStop() {
        if (installationPlan.debugMode) {
            previewTimer.stop()
            mockStopped = true
        } else privilegedInstaller.requestStop()
    }
    property int completedPhases: 0
    readonly property bool mockFinished: mockStopped || completedPhases === phases.length
    readonly property int percent: installationPlan.debugMode
        ? Math.round(100 * completedPhases / phases.length) : privilegedInstaller.progressPercent
    property real interpolatedPercent: 0
    readonly property bool progressComplete: Math.floor(installationProgressBar.visiblePercent) >= 100
    readonly property bool progressSucceeded: installationPlan.debugMode
        ? mockFinished && !mockStopped : privilegedInstaller.installationSucceeded
    readonly property real displayedPercent: progressSucceeded ? 100
        : Math.min(99.9, Math.max(percent, interpolatedPercent))
    readonly property real nextProgressMilestone: installationPlan.debugMode
        ? Math.min(100, 100 * (completedPhases + 1) / phases.length)
        : ([2, 8, 15, 22, 42, 61, 72, 74, 85, 96, 100].find(value => value > percent) || 100)
    onPercentChanged: interpolatedPercent = Math.max(interpolatedPercent, Math.min(percent, 99.9))

    function resetOutput() {
        interpolatedPercent = 0
        outputSwitch.checked = false
    }

    function startPreview() {
        resetOutput()
        mockStopped = false
        completedPhases = 0
        previewTimer.restart()
    }

    Timer {
        id: previewTimer
        interval: 1200
        repeat: true
        onTriggered: {
            root.completedPhases++
            if (root.mockFinished) stop()
        }
    }

    Timer {
        id: progressTimer
        interval: 1000
        repeat: true
        running: (installationPlan.debugMode ? previewTimer.running : privilegedInstaller.busy)
            && !root.progressSucceeded && root.percent < 100
        onTriggered: {
            const ceiling = root.nextProgressMilestone - 0.1
            root.interpolatedPercent = Math.max(root.displayedPercent,
                root.displayedPercent + (ceiling - root.displayedPercent) / 120)
        }
    }

    Maui.Icon {
        Layout.alignment: Qt.AlignHCenter
        Layout.preferredWidth: Maui.Style.iconSizes.large
        Layout.preferredHeight: Layout.preferredWidth
        source: "live-installer"
    }

    Label {
        id: installationStatus
        Layout.fillWidth: true
        horizontalAlignment: Text.AlignHCenter
        font: Maui.Style.h2Font
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        readonly property string statusMessage: installationPlan.debugMode
            ? (root.mockStopped ? qsTr("Simulation stopped")
                : root.mockFinished ? qsTr("Simulation complete") : root.phases[root.completedPhases])
            : (privilegedInstaller.busy
                ? (privilegedInstaller.progressPhase.length
                    ? privilegedInstaller.progressPhase : qsTr("Preparing installation…"))
                : (privilegedInstaller.installationSucceeded ? qsTr("Installation completed.")
                    : qsTr("An error occurred; see the debug output for details")))
        property string displayedStatusMessage: qsTr("Preparing installation…")
        function synchronizeStatusMessage() {
            if (Math.floor(installationProgressBar.visiblePercent) >= root.percent)
                displayedStatusMessage = statusMessage
        }
        onStatusMessageChanged: Qt.callLater(synchronizeStatusMessage)
        Component.onCompleted: synchronizeStatusMessage()
        text: displayedStatusMessage.replace(/[.…]/g, "")
            .replace(/(^|\s)\S/g, character => character.toLocaleUpperCase())
    }

    ProgressBar {
        id: installationProgressBar
        Layout.fillWidth: true
        from: 0
        to: 100
        value: root.displayedPercent
        // MauiKit animates the fill separately from the control's value.
        readonly property real visiblePercent: 100
            * (contentItem.children[0]?.animatedPosition ?? position)
        onVisiblePercentChanged: Qt.callLater(installationStatus.synchronizeStatusMessage)
        Binding {
            target: installationProgressBar.Maui.Theme
            property: "highlightColor"
            value: root.Maui.Theme.negativeTextColor
            when: !installationPlan.debugMode && privilegedInstaller.installationFinished
                && !privilegedInstaller.installationSucceeded
        }
        Behavior on value {
            NumberAnimation {
                duration: Maui.Style.enableEffects ? progressTimer.interval : 0
            }
        }
    }

    Label {
        Layout.alignment: Qt.AlignHCenter
        text: qsTr("%1%").arg(Math.floor(installationProgressBar.visiblePercent))
    }

    Label {
        Layout.fillWidth: true
        readonly property string notice: qsTr("Approve the Nitrux certificates in MokManager at reboot using your account password.")
        visible: !installationPlan.debugMode && privilegedInstaller.progressLog.some(line => line.includes(notice))
        text: notice
        wrapMode: Text.Wrap
    }

    Maui.FlexSectionItem {
        Layout.fillWidth: true
        flat: true
        label1.text: qsTr("Show install output")
        label2.text: qsTr("View messages from each installation phase.")
        label2.wrapMode: Text.WordWrap
        Switch {
            id: outputSwitch
            Accessible.name: qsTr("Show install output")
        }
    }

    Button {
        Layout.alignment: Qt.AlignLeft
        visible: installationPlan.debugMode && outputSwitch.checked
        text: qsTr("Test log fallback")
        onClicked: privilegedInstaller.testInstallerLogFallback()
    }

    TextArea {
        Layout.fillWidth: true
        visible: outputSwitch.checked
        readOnly: true
        selectByMouse: true
        textFormat: TextEdit.PlainText
        font: Maui.Style.monospacedFont
        wrapMode: TextEdit.WrapAnywhere
        text: installationPlan.debugMode
            ? root.phases.slice(0, root.completedPhases).concat(privilegedInstaller.progressLog).join("\n")
            : privilegedInstaller.progressLog.join("\n")
    }

    Maui.FlexSectionItem {
        Layout.fillWidth: true
        visible: outputSwitch.checked && (!installationPlan.debugMode || privilegedInstaller.progressLog.length > 0)
        flat: false
        iconSource: "text-x-generic"
        label1.text: qsTr("Installer log")
        label2.text: privilegedInstaller.installerLogPath
            .replace(/^\/var\//, "/System/Variable/")
            .replace(/^\/home\//, "/Users/")
        label2.wrapMode: Text.Wrap
    }
}
