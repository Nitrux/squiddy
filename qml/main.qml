import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.mauikit.controls as Maui

Maui.ApplicationWindow {
    id: root

    title: qsTr("Nitrux Installer")
    color: "transparent"
    background: null
    Maui.Theme.colorSet: Maui.Theme.Window

    QtObject {
        id: cardPalette
        Maui.Theme.inherit: false
        Maui.Theme.colorSet: Maui.Theme.View
        readonly property color fill: Maui.Theme.alternateBackgroundColor
        readonly property color outline: Maui.Theme.backgroundColor
    }

    readonly property var steps: [
        qsTr("Welcome"),
        qsTr("User"),
        qsTr("Partitioning"),
        qsTr("Summary")
    ]
    readonly property var stepDescriptions: [
        qsTr("Prepare to install Nitrux."),
        qsTr("Create the first user account."),
        qsTr("Choose how to prepare a GPT disk for Nitrux."),
        qsTr("Review your choices before installation.")
    ]

    property int currentStep: 0
    property int footerStep: 0
    property bool installationActive: false
    readonly property bool installationRunning: installationActive
        && (installationPlan.debugMode ? !installationStep.mockFinished : privilegedInstaller.busy)
    onClosing: close => {
        if (installationRunning) {
            close.accepted = false
            stopInstallationDialog.open()
        }
    }

    Maui.InfoDialog {
        id: stopInstallationDialog
        implicitWidth: Maui.Style.units.gridUnit * 22
        template.iconSource: "dialog-warning"
        template.iconSizeHint: 32
        template.iconVisible: true
        Binding {
            target: stopInstallationDialog.footer.contentItem
            property: "layoutDirection"
            value: Qt.RightToLeft
        }
        title: qsTr("Stop Installation?")
        message: qsTr("The current phase will finish before installation stops. Changes already made cannot be undone, and the target system may be incomplete or unable to boot.")
        modal: true
        standardButtons: Dialog.Cancel | Dialog.Apply
        onOpened: {
            standardButton(Dialog.Cancel).text = qsTr("Continue Installing")
            standardButton(Dialog.Apply).text = qsTr("Stop Installation")
            standardButton(Dialog.Apply).Maui.Controls.status = Maui.Controls.Negative
        }
        onApplied: {
            installationStep.requestStop()
            close()
        }
    }

    Maui.InfoDialog {
        id: interruptionDialog
        template.iconSource: "dialog-warning"
        template.iconSizeHint: 32
        template.iconVisible: true
        title: qsTr("Previous Installation Interrupted")
        template.label2.textFormat: Text.RichText
        message: qsTr("The previous installation did not finish. The target may be incomplete or unable to boot.<br><br>Review the disk before installing again.<br><br>Last saved state:<br><tt>%1</tt><br><br>Log:<br>%2")
            .arg(privilegedInstaller.previousInterruption
                .replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
                .replace(/\n/g, "<br>"))
            .arg(privilegedInstaller.installerLogPath
                .replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;"))
        standardButtons: Dialog.Ok
    }
    Connections {
        target: privilegedInstaller
        property bool interruptionShown: false
        function onStatusChanged() {
            if (!interruptionShown && !root.installationActive && privilegedInstaller.previousInterruption.length) {
                interruptionShown = true
                interruptionDialog.open()
            }
        }
    }
    property bool showingIntro: true
    onCurrentStepChanged: {
        if (currentStep === 3)
            installationPlan.runStoragePreflight()
        Qt.callLater(syncFooterStep)
    }

    function syncFooterStep() {
        if (!stepStack.busy)
            footerStep = currentStep
    }

    function goBack() {
        if (currentStep > 0 && !stepStack.busy) {
            stepStack.popCurrentItem()
            currentStep--
        }
    }

    function goNext() {
        if (currentStep < steps.length - 1 && !stepStack.busy) {
            stepStack.pushItem([welcomePage, userPage,
                                partitioningPage, summaryPage][currentStep + 1])
            currentStep++
        }
    }

    Connections {
        target: stepStack
        function onBusyChanged() {
            if (!stepStack.busy)
                root.footerStep = root.currentStep
        }
    }

    onInstallationActiveChanged: {
        if (stepStack) {
            if (installationActive)
                stepStack.pushItem(installationPage)
            else if (stepStack.currentItem === installationPage)
                stepStack.popCurrentItem()
        }
    }

    Maui.WindowBlur {
        view: root
        geometry: Qt.rect(0, 0, root.width, root.height)
        windowRadius: Maui.Style.radiusV
        enabled: true
    }

    Rectangle {
        anchors.fill: parent
        color: Maui.Theme.backgroundColor
        opacity: 0.76
        radius: Maui.Style.radiusV
    }

    Item {
        visible: false

        WelcomeStep {
            id: welcomePage
            width: stepStack.width
        }

        UserStep {
            id: userPage
            width: stepStack.width
        }

        PartitioningStep {
            id: partitioningPage
            width: stepStack.width
        }

        ColumnLayout {
            id: summaryPage
            width: stepStack.width
            spacing: Maui.Style.space.big

            Maui.SectionHeader {
                Layout.fillWidth: true
                text1: root.steps[3]
                text2: root.stepDescriptions[3]
                label1.font.weight: Font.Normal
                label1.font.pointSize: Maui.Style.fontSizes.enormous * 2
                label1.wrapMode: Text.WordWrap
                label2.wrapMode: Text.Wrap
            }

            SummaryStep {
                Layout.fillWidth: true
            }
        }

        ColumnLayout {
            id: installationPage
            width: stepStack.width
            spacing: Maui.Style.space.big

            Maui.SectionHeader {
                Layout.fillWidth: true
                text1: qsTranslate("main", "Installation")
                label1.font.weight: Font.Normal
                label1.font.pointSize: Maui.Style.fontSizes.enormous * 2
                label1.wrapMode: Text.WordWrap
                text2: installationPlan.debugMode ? qsTranslate("main", "Preview the installation with simulated storage.")
                    : qsTranslate("main", "Follow the installation of Nitrux.")
                label2.wrapMode: Text.Wrap
            }

            InstallationStep {
                id: installationStep
                Layout.fillWidth: true
            }
        }
    }

    Maui.Page {
        id: page
        anchors.fill: parent
        title: root.title
        flickable: scrollColumn.flickable
        headerMargins: Maui.Handy.isMobile ? 0 : Maui.Style.contentMargins
        footerMargins: headerMargins
        background: null
        Maui.Theme.colorSet: Maui.Theme.View
        headBar.visible: false
        footerContainer.visible: true
        footBar.visible: true
        footBar.preferredHeight: Maui.Style.rowHeightAlt
        footBar.topPadding: Maui.Style.defaultPadding
        footBar.bottomPadding: Maui.Style.defaultPadding

        Maui.ScrollColumn {
            id: scrollColumn
            anchors.fill: parent
            visible: !root.showingIntro || introToWelcomeAnimation.running
            opacity: 0
            spacing: Maui.Style.space.big
            Item {
                Layout.fillWidth: true
                implicitHeight: Math.max(scrollColumn.availableHeight, bodyLayout.implicitHeight)

                RowLayout {
                    id: bodyLayout
                    anchors.centerIn: parent
                    readonly property real pageLimit: Maui.Style.units.gridUnit * (stepStack.currentItem === summaryPage ? 60 : 36)
                    width: Math.min(parent.width, pageLimit)
                    spacing: Maui.Style.space.big

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.maximumWidth: bodyLayout.pageLimit
                        Layout.alignment: Qt.AlignHCenter | Qt.AlignTop
                        spacing: Maui.Style.space.big

                        StackView {
                            id: stepStack
                            Layout.fillWidth: true
                            Layout.preferredHeight: implicitHeight
                            implicitHeight: currentItem ? currentItem.implicitHeight : 0
                            background: null
                            initialItem: welcomePage

                            Behavior on implicitHeight {
                                NumberAnimation {
                                    duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 2 : 0
                                    easing.type: Easing.InOutCubic
                                }
                            }

                            pushEnter: Transition {
                                NumberAnimation {
                                    property: "opacity"
                                    from: 0
                                    to: 1
                                    duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 2 : 0
                                }
                            }
                            pushExit: Transition {
                                NumberAnimation {
                                    property: "opacity"
                                    from: 1
                                    to: 0
                                    duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 2 : 0
                                }
                            }
                            popEnter: Transition {
                                NumberAnimation {
                                    property: "opacity"
                                    from: 0
                                    to: 1
                                    duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 2 : 0
                                }
                            }
                            popExit: Transition {
                                NumberAnimation {
                                    property: "opacity"
                                    from: 1
                                    to: 0
                                    duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 2 : 0
                                }
                            }
                        }
                    }
                }
            }
        }

        ColumnLayout {
            id: introLayout
            anchors.centerIn: parent
            width: Math.min(parent.width - Maui.Style.contentMargins * 2,
                            Maui.Style.units.gridUnit * 36)
            spacing: Maui.Style.space.big
            visible: root.showingIntro || introToWelcomeAnimation.running

            RowLayout {
                Layout.fillWidth: true
                spacing: Maui.Style.space.big

                Maui.IconItem {
                    id: introLogo
                    Layout.preferredWidth: 64
                    Layout.preferredHeight: 64
                    imageSource: Qt.resolvedUrl("data/squiddy_welcome_logo.svg")
                    imageSizeHint: 64
                    opacity: 0
                    scale: 0.6
                    rotation: -12
                }

                ToolSeparator {
                    id: introSeparator
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredHeight: 16
                    topPadding: 0
                    bottomPadding: 0
                    opacity: introHeader.opacity

                    Binding {
                        target: introSeparator.contentItem
                        property: "color"
                        value: Qt.rgba(introHeader.label2.color.r,
                                       introHeader.label2.color.g,
                                       introHeader.label2.color.b,
                                       introHeader.label2.color.a * introHeader.label2.opacity)
                    }
                }

                Maui.SectionHeader {
                    id: introHeader
                    Layout.fillWidth: true
                    text1: nitruxVersion.length > 0
                        ? qsTr("Installer for Nitrux %1").arg(nitruxVersion)
                        : qsTr("Installer for Nitrux")
                    text2: qsTr("This is the Squiddy installer. Let's begin the installation process of Nitrux.")
                    label1.font.weight: Font.Normal
                    label1.font.pointSize: Maui.Style.fontSizes.enormous * 2
                    label1.wrapMode: Text.WordWrap
                    label2.wrapMode: Text.WordWrap
                    opacity: 0
                    transform: Translate {
                        id: introTitleOffset
                        y: Maui.Style.units.gridUnit * 2
                    }
                }
            }

            Flow {
                Layout.fillWidth: true
                Layout.leftMargin: introHeader.x + introHeader.leftPadding
                Layout.preferredHeight: implicitHeight
                spacing: Maui.Style.space.small
                opacity: introHeader.opacity

                Repeater {
                    model: [
                        {
                            icon: systemStatus.powerSource === "battery"
                                ? "battery-good" : "squiddy-ac-power",
                            text: systemStatus.powerSource === "battery"
                                ? qsTr("Battery") : qsTr("AC"),
                            emblem: systemStatus.batteryPercent >= 0
                                && systemStatus.batteryPercent < 25
                                ? "emblem-warning" : "emblem-default"
                        },
                        {
                            icon: "memory",
                            text: systemStatus.ramCapacity.length > 0
                                ? qsTr("RAM %1").arg(systemStatus.ramCapacity)
                                : qsTr("RAM unavailable"),
                            emblem: systemStatus.lowRam ? "emblem-warning" : "emblem-default"
                        },
                        {
                            icon: systemStatus.networkIconName,
                            text: systemStatus.networkType === "wifi" ? qsTr("Wi-Fi")
                                : (systemStatus.networkType === "ethernet"
                                    ? qsTr("Ethernet") : qsTr("No network adapter")),
                            emblem: systemStatus.networkConnected
                                ? "emblem-default" : "emblem-error"
                        }
                    ]

                    delegate: Maui.Chip {
                        id: statusChip
                        required property int index
                        required property var modelData
                        enabled: index !== 2 || systemStatus.networkType !== "none"
                        hoverEnabled: false
                        focusPolicy: Qt.NoFocus
                        color: Qt.rgba(0, 0, 0, 0.3)
                        background: Rectangle {
                            color: statusChip.color
                            radius: Maui.Style.radiusV
                        }
                        label.font.weight: Font.Medium
                        implicitWidth: indicatorRow.implicitWidth + leftPadding + rightPadding
                        implicitHeight: indicatorRow.implicitHeight + Maui.Style.space.small * 2

                        contentItem: RowLayout {
                            id: indicatorRow
                            spacing: Maui.Style.space.small

                            Maui.Icon {
                                Layout.preferredWidth: Maui.Style.iconSizes.small
                                Layout.preferredHeight: Maui.Style.iconSizes.small
                                source: modelData.icon
                            }

                            Maui.IconLabel {
                                display: ToolButton.TextOnly
                                text: modelData.text
                                font.weight: Font.Medium
                            }

                            Maui.Icon {
                                Layout.preferredWidth: Maui.Style.iconSizes.small
                                Layout.preferredHeight: Maui.Style.iconSizes.small
                                source: modelData.emblem
                            }
                        }
                    }
                }
            }

            SequentialAnimation {
                id: introAnimation
                running: root.visible && root.showingIntro

                PauseAnimation {
                    duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration : 0
                }
                ParallelAnimation {
                    NumberAnimation {
                        target: introLogo
                        property: "opacity"
                        from: 0
                        to: 1
                        duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 3 : 0
                    }
                    NumberAnimation {
                        target: introLogo
                        property: "scale"
                        from: 0.6
                        to: 1
                        duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 3 : 0
                        easing.type: Easing.OutBack
                    }
                    NumberAnimation {
                        target: introLogo
                        property: "rotation"
                        from: -12
                        to: 0
                        duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 3 : 0
                        easing.type: Easing.OutCubic
                    }
                }
                ParallelAnimation {
                    NumberAnimation {
                        target: introHeader
                        property: "opacity"
                        from: 0
                        to: 1
                        duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 3 : 0
                    }
                    NumberAnimation {
                        target: introTitleOffset
                        property: "y"
                        from: Maui.Style.units.gridUnit * 2
                        to: 0
                        duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 3 : 0
                        easing.type: Easing.OutCubic
                    }
                }
            }
        }

        ParallelAnimation {
            id: introToWelcomeAnimation
            onFinished: introBackButton.opacity = Qt.binding(function() {
                return introBackButton.enabled ? 1 : 0.5
            })

            NumberAnimation {
                target: introLayout
                property: "opacity"
                from: 1
                to: 0
                duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 2 : 0
                easing.type: Easing.InOutCubic
            }
            NumberAnimation {
                target: scrollColumn
                property: "opacity"
                from: 0
                to: 1
                duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 2 : 0
                easing.type: Easing.InOutCubic
            }
            NumberAnimation {
                target: introBackButton
                property: "opacity"
                from: 1
                to: 0
                duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 2 : 0
                easing.type: Easing.InOutCubic
            }
            NumberAnimation {
                target: stepIndicator
                property: "opacity"
                from: 0
                to: 1
                duration: Maui.Style.enableEffects ? Maui.Style.units.longDuration * 2 : 0
                easing.type: Easing.InOutCubic
            }
        }

        footBar.farLeftContent: [
            Button {
                id: quitInstallerButton
                text: root.installationRunning ? qsTr("Stop Installation") : qsTr("Quit Installer")
                visible: !root.showingIntro && !introToWelcomeAnimation.running
                    && !privilegedInstaller.installationSucceeded
                Maui.Controls.status: Maui.Controls.Negative
                onClicked: {
                    if (root.installationRunning) stopInstallationDialog.open()
                    else Qt.quit()
                }
            },
            ToolSeparator {
                visible: quitInstallerButton.visible && introBackButton.shown
                topPadding: 10
                bottomPadding: 10
            }
        ]

        footBar.leftContent: Button {
            id: introBackButton
            readonly property bool shown: root.showingIntro || introToWelcomeAnimation.running
                || (!root.installationActive && root.footerStep > 0)
            text: root.showingIntro || introToWelcomeAnimation.running ? qsTr("Not Now") : qsTr("Previous Step")
            visible: shown
            enabled: shown && (root.showingIntro || introToWelcomeAnimation.running
                ? !introAnimation.running
                : !privilegedInstaller.busy && !privilegedInstaller.installationFinished)
            Maui.Controls.status: root.showingIntro || introToWelcomeAnimation.running
                ? Maui.Controls.Negative : Maui.Controls.Normal
            onClicked: {
                if (introToWelcomeAnimation.running)
                    return
                if (root.showingIntro)
                    Qt.quit()
                else
                    root.goBack()
            }
        }

        footBar.middleContent: PageIndicator {
            id: stepIndicator
            Layout.alignment: Qt.AlignHCenter
            count: root.steps.length
            currentIndex: root.footerStep
            visible: !root.showingIntro && !root.installationActive
            opacity: 0

            delegate: Rectangle {
                implicitWidth: Maui.Style.iconSizes.small / 2
                implicitHeight: implicitWidth
                radius: width / 2
                color: index === stepIndicator.currentIndex
                    ? Maui.Theme.highlightColor
                    : Maui.Theme.textColor
                opacity: index === stepIndicator.currentIndex ? 1 : 0.4
            }
        }

        footBar.rightContent: Button {
            visible: !root.installationActive || (installationPlan.debugMode ? installationStep.mockFinished
                : !privilegedInstaller.busy && (!privilegedInstaller.installationSucceeded || installationStep.progressComplete))
            text: root.installationActive && (installationPlan.debugMode || !privilegedInstaller.installationSucceeded)
                ? qsTr("Return to Summary") : privilegedInstaller.installationSucceeded ? qsTr("Restart Now")
                : root.showingIntro || introToWelcomeAnimation.running ? qsTr("Install Nitrux")
                : (root.footerStep < root.steps.length - 1
                    ? qsTr("Continue")
                    : (installationPlan.debugMode ? qsTr("Simulate installation")
                        : (privilegedInstaller.busy ? qsTr("Installing…") : qsTr("Install"))))
            enabled: root.installationActive ? !privilegedInstaller.busy : privilegedInstaller.installationSucceeded ? true : root.showingIntro ? !introAnimation.running
                : root.currentStep < root.steps.length - 1
                    ? ((root.currentStep !== 1 || !installationPlan.accountPasswordError.length)
                        && (root.currentStep !== 2 || partitioningPage.readyToContinue))
                    : (installationPlan.debugMode ? installationPlan.planValid
                        : (installationPlan.planValid && installationPlan.storagePreflightComplete
                            && !installationPlan.storagePreflightBusy && !privilegedInstaller.busy
                            && !privilegedInstaller.installationFinished))
            Maui.Controls.status: Maui.Controls.Positive
            onClicked: {
                if (introToWelcomeAnimation.running || stepStack.busy || privilegedInstaller.busy)
                    return
                if (root.installationActive && (installationPlan.debugMode || !privilegedInstaller.installationSucceeded)) {
                    root.installationActive = false
                } else if (privilegedInstaller.installationSucceeded) {
                    privilegedInstaller.restartAfterInstallation()
                } else if (root.showingIntro) {
                    introToWelcomeAnimation.start()
                    root.showingIntro = false
                } else if (root.currentStep < root.steps.length - 1)
                    root.goNext()
                else if (installationPlan.debugMode && installationPlan.validateAndBuildPlan()) {
                    installationStep.startPreview()
                    root.installationActive = true
                } else if (!installationPlan.debugMode) {
                    installationStep.resetOutput()
                    root.installationActive = true
                    privilegedInstaller.beginInstall()
                }
            }
        }
    }
}
