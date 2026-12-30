import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.mauikit.controls as Maui

ColumnLayout {
    id: summaryStep
    spacing: Maui.Style.space.big
    readonly property bool movingKeptPartitions: installationPlan.partitioningMode === "manual"
        && installationPlan.manualPartitionLayout.some(row => row.action !== "delete" && row.action !== "create"
            && !row.format && Number(row.startSector) !== Number(row.originalStartSector))

    function hasAssignment(role) {
        const assignments = installationPlan.manualAssignments
        for (const device in assignments) {
            if (assignments[device] === role)
                return true
        }
        return false
    }

    StepCard {
        Layout.fillWidth: true

        Maui.SectionHeader {
            Layout.fillWidth: true
            text1: qsTr("Regional Settings")
            text2: qsTr("Language, regional formats, time zone, and keyboard layout.")
            label2.wrapMode: Text.Wrap
        }

        GridLayout {
            Layout.fillWidth: true
            columns: Math.max(1, Math.min(3, Math.floor(width / (Maui.Style.units.gridUnit * 16))))
            columnSpacing: Maui.Style.space.medium
            rowSpacing: Maui.Style.space.medium

            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Language")
                label2.text: installationPlan.language || qsTr("Not selected")
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Locale")
                label2.text: installationPlan.locale ? installationPlan.localeLabel(installationPlan.locale) : qsTr("Not selected")
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Time zone")
                label2.text: installationPlan.timeZone || qsTr("Not selected")
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Keyboard")
                label2.text: [installationPlan.keyboardLayout, installationPlan.keyboardVariant,
                              installationPlan.keyboardModel, installationPlan.keyboardOptions]
                             .filter(value => value).join(" / ") || qsTr("Not selected")
                label2.wrapMode: Text.Wrap
            }
        }
    }

    StepCard {
        Layout.fillWidth: true

        Maui.SectionHeader {
            Layout.fillWidth: true
            text1: qsTr("User Account")
            text2: qsTr("Account details and sign-in settings for the installed system.")
            label2.wrapMode: Text.Wrap
        }

        GridLayout {
            Layout.fillWidth: true
            columns: Math.max(1, Math.min(3, Math.floor(width / (Maui.Style.units.gridUnit * 16))))
            columnSpacing: Maui.Style.space.medium
            rowSpacing: Maui.Style.space.medium

            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Full name")
                label2.text: installationPlan.fullName || qsTr("Not configured")
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Username")
                label2.text: installationPlan.username || qsTr("Not configured")
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Computer name")
                label2.text: installationPlan.hostname || qsTr("Not configured")
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Automatic login")
                label2.text: installationPlan.automaticLogin ? qsTr("On") : qsTr("Off")
                label2.wrapMode: Text.Wrap
            }
        }
    }

    StepCard {
        Layout.fillWidth: true

        Maui.SectionHeader {
            Layout.fillWidth: true
            id: storageHeader
            text1: qsTr("Storage")
            text2: qsTr("Selected disk and planned partition changes.")
            label2.wrapMode: Text.Wrap
        }

        GridLayout {
            id: reviewGrid
            Layout.fillWidth: true
            columns: Math.max(1, Math.min(3, Math.floor(width / (Maui.Style.units.gridUnit * 16))))
            columnSpacing: Maui.Style.space.medium
            rowSpacing: Maui.Style.space.medium

            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: installationPlan.partitioningMode === "lvm" ? qsTr("EFI disk") : qsTr("Target disk")
                label2.text: installationPlan.targetDisk || qsTr("Not selected")
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Partitioning")
                label2.text: installationPlan.partitioningMode === "lvm" ? qsTr("Use existing LVM logical volumes")
                    : installationPlan.partitioningMode === "lvm-automated" ? qsTr("Erase disk and use LVM")
                    : installationPlan.partitioningMode === "automated" ? qsTr("Use the whole disk")
                    : (installationPlan.partitioningMode === "share" ? qsTr("Install alongside existing partitions")
                        : qsTr("Manual partitioning"))
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                visible: installationPlan.partitioningMode !== "manual"
                label1.text: (installationPlan.partitioningMode === "lvm" || installationPlan.partitioningMode === "lvm-automated") ? qsTr("Swap") : qsTr("Suspend mode")
                label2.text: installationPlan.swapChoice === "Suspend"
                    ? qsTr("Hibernation") : (installationPlan.partitioningMode === "lvm" || installationPlan.partitioningMode === "lvm-automated")
                        ? (installationPlan.swapChoice === "File" ? qsTr("Swap file")
                            : installationPlan.swapChoice === "None" ? qsTr("No swap") : qsTr("Logical volume"))
                        : qsTr("Suspension")
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Encryption")
                label2.text: {
                    if (installationPlan.partitioningMode === "lvm") {
                        const encryptedLvm = installationPlan.storageLayout.some(row =>
                            row.logicalVolume && row.logicalVolume.encrypted)
                        return encryptedLvm
                            ? qsTr("Existing encrypted LVM; passphrase required at boot.") : qsTr("Off")
                    }
                    if (installationPlan.partitioningMode === "lvm-automated")
                        return installationPlan.encryptInstallation
                            ? qsTr("LVM physical volume encrypted; EFI remains unencrypted.") : qsTr("Off")
                    if (installationPlan.partitioningMode !== "manual")
                        return installationPlan.encryptInstallation
                            ? qsTr("All Nitrux partitions encrypted; EFI remains unencrypted.")
                            : qsTr("Off")
                    const encryptedRoles = []
                    if (installationPlan.encryptRoot && summaryStep.hasAssignment("/")) encryptedRoles.push("/")
                    if (installationPlan.encryptHome && summaryStep.hasAssignment("/home")) encryptedRoles.push("/home")
                    if (installationPlan.encryptVarLib && summaryStep.hasAssignment("/var/lib")) encryptedRoles.push("/var/lib")
                    if (installationPlan.encryptSwap && summaryStep.hasAssignment("swap")) encryptedRoles.push(qsTr("swap"))
                    return encryptedRoles.length > 0
                        ? qsTr("Encrypted: %1").arg(encryptedRoles.join(", ")) : qsTr("Off")
                }
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                visible: installationPlan.partitioningMode === "share"
                    && installationPlan.storageLayout.some(partition =>
                        partition.action === "resize" && partition.reclaimBytes > 0)
                Layout.columnSpan: reviewGrid.columns
                label1.text: qsTr("Existing partition size")
                label2.text: {
                    const partition = installationPlan.storageLayout.find(entry =>
                        entry.action === "resize" && entry.reclaimBytes > 0)
                    return partition
                        ? qsTr("%1 (%2): %3 GiB → %4 GiB")
                            .arg(partition.device)
                            .arg(partition.filesystem)
                            .arg((partition.originalSizeBytes / 1073741824).toFixed(2))
                            .arg((partition.sizeBytes / 1073741824).toFixed(2))
                        : ""
                }
                label2.wrapMode: Text.Wrap
            }

            Repeater {
                model: installationPlan.partitioningMode === "lvm" || installationPlan.partitioningMode === "lvm-automated"
                    ? installationPlan.storageLayout.filter(row => row.mountPoint !== "lvm-pv") : []
                delegate: Maui.SectionItem {
                    required property var modelData
                    Layout.fillWidth: true
                    Layout.columnSpan: reviewGrid.columns
                    flat: true
                    label1.text: modelData.mountPoint + " • " + modelData.device
                    label2.text: qsTr("%1 GiB • %2 • %3")
                        .arg((modelData.sizeBytes / 1073741824).toFixed(2))
                        .arg(modelData.filesystem).arg(modelData.note)
                    label2.wrapMode: Text.Wrap
                }
            }

            ColumnLayout {
                id: partitionMap
                visible: installationPlan.partitioningMode !== "lvm" && installationPlan.partitioningMode !== "lvm-automated"
                Layout.columnSpan: reviewGrid.columns
                Layout.fillWidth: true
                Layout.leftMargin: storageHeader.leftPadding
                Layout.rightMargin: storageHeader.rightPadding
                readonly property var partitions: (installationPlan.partitioningMode === "manual"
                    ? installationPlan.manualPartitionLayout : installationPlan.storageLayout)
                    .filter(row => row.action !== "delete" && row.sizeBytes > 0
                        && (installationPlan.partitioningMode === "manual" || row.partitionNumber > 0))
                    .sort((a, b) => Number(a.startSector || 0) - Number(b.startSector || 0)
                        || Number(a.partitionNumber) - Number(b.partitionNumber))
                readonly property real totalBytes: partitions.reduce((sum, row) => sum + Number(row.sizeBytes), 0)

                Maui.SectionItem {
                    Layout.fillWidth: true
                    flat: true
                    leftPadding: 0
                    rightPadding: 0
                    label1.text: qsTr("Partition layout")
                    label2.text: !partitionMap.totalBytes
                        ? (installationPlan.partitioningMode === "manual"
                            ? qsTr("Assign /boot/efi and / in the partition editor.")
                            : qsTr("The filesystem layout is not available."))
                        : installationPlan.partitioningMode === "manual"
                            ? qsTr("Your configured partitions.")
                            : qsTr("Partition sizes follow Nitrux’s recommended layout.")
                    label2.wrapMode: Text.Wrap
                }

                Flickable {
                    id: mapViewport
                    Layout.fillWidth: true
                    Layout.preferredHeight: segmentRow.implicitHeight
                    visible: partitionMap.totalBytes > 0
                    contentWidth: segmentRow.width
                    contentHeight: segmentRow.implicitHeight
                    flickableDirection: Flickable.HorizontalFlick
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    ScrollBar.horizontal: ScrollBar {}

                    RowLayout {
                        id: segmentRow
                        readonly property real labelWidth: Maui.Style.units.gridUnit * 6
                        width: Math.max(mapViewport.width, partitionMap.partitions.length * labelWidth)
                        spacing: 0

                        Repeater {
                            model: partitionMap.partitions
                            delegate: Rectangle {
                                required property int index
                                required property var modelData
                                Layout.fillHeight: true
                                Layout.preferredWidth: segmentRow.labelWidth
                                    + (segmentRow.width - partitionMap.partitions.length * segmentRow.labelWidth)
                                    * Number(modelData.sizeBytes) / partitionMap.totalBytes
                                implicitHeight: Math.max(Maui.Style.rowHeight, segmentLabel.implicitHeight
                                    + Maui.Style.contentMargins * 2)
                                topLeftRadius: index === 0 ? Maui.Style.radiusV : 0
                                bottomLeftRadius: topLeftRadius
                                topRightRadius: index === partitionMap.partitions.length - 1 ? Maui.Style.radiusV : 0
                                bottomRightRadius: topRightRadius
                                color: Qt.hsla((index * 0.19 + 0.54) % 1, 0.52, 0.48, 1)
                                border.color: Qt.hsla((index * 0.19 + 0.54) % 1, 0.52, 0.40, 1)

                                Label {
                                    id: segmentLabel
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width - Maui.Style.contentMargins * 2
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    horizontalAlignment: Text.AlignHCenter
                                    wrapMode: Text.Wrap
                                    textFormat: Text.PlainText
                                    text: [modelData.filesystemLabel || modelData.label || modelData.device,
                                        [modelData.mountPoint, modelData.filesystem].filter(value => value).join(" • "),
                                        modelData.sizeBytes < 1073741824
                                            ? qsTr("%1 MiB").arg(Math.round(modelData.sizeBytes / 1048576))
                                            : qsTr("%1 GiB").arg((modelData.sizeBytes / 1073741824).toFixed(2))]
                                        .filter(value => value).join("\n")
                                }
                            }
                        }
                    }
                }
            }
        }

        CheckBox {
            id: diskErasureAcknowledgement
            Layout.fillWidth: true
            implicitHeight: Math.max(contentItem.implicitHeight, indicator.implicitHeight)
                + topPadding + bottomPadding
            contentItem: Maui.IconLabel {
                leftPadding: diskErasureAcknowledgement.indicator && !diskErasureAcknowledgement.mirrored
                    ? diskErasureAcknowledgement.indicator.implicitWidth + diskErasureAcknowledgement.spacing : 0
                rightPadding: diskErasureAcknowledgement.indicator && diskErasureAcknowledgement.mirrored
                    ? diskErasureAcknowledgement.indicator.implicitWidth + diskErasureAcknowledgement.spacing : 0
                text: diskErasureAcknowledgement.text
                font: diskErasureAcknowledgement.font
                color: diskErasureAcknowledgement.icon.color
                icon: diskErasureAcknowledgement.icon
                label.wrapMode: Text.WordWrap
                label.elide: Text.ElideNone
            }
            visible: !installationPlan.debugMode
            checked: installationPlan.acknowledgeDiskErasure
            text: (installationPlan.partitioningMode === "lvm"
                ? qsTr("I understand that installing will format the selected logical volumes and install boot files on the selected EFI partition.")
                : installationPlan.partitioningMode === "automated" || installationPlan.partitioningMode === "lvm-automated"
                ? qsTr("I understand that installing will erase all data on %1.")
                    .arg(installationPlan.targetDisk || qsTr("the selected disk"))
                : (installationPlan.partitioningMode === "share"
                    ? qsTr("I understand that installing will add and format partitions in unallocated space on %1.")
                        .arg(installationPlan.targetDisk || qsTr("the selected disk"))
                    : (!installationPlan.targetDiskInfo.gpt
                        ? qsTr("I understand that installing will replace the partition table and format assigned partitions on %1.")
                            .arg(installationPlan.targetDisk || qsTr("the selected disk"))
                        : qsTr("I understand that installing will apply the selected partition changes on %1 and install files. Only partitions marked Format will be formatted.")
                            .arg(installationPlan.targetDisk || qsTr("the selected disk"))))) + (summaryStep.movingKeptPartitions
                ? " " + qsTr("Kept partition data will be moved. Interrupting a move can cause data loss.") : "")
            onToggled: installationPlan.acknowledgeDiskErasure = checked
        }
    }

    StepCard {
        Layout.fillWidth: true
        visible: !installationPlan.planValid

        Maui.SectionHeader {
            id: validationHeader
            Layout.fillWidth: true
            text1: qsTr("Installation Plan Validation")
            text2: qsTr("Resolve the issues below before installing.")
            label2.wrapMode: Text.Wrap
        }

        Repeater {
            model: installationPlan.validationErrors

            delegate: Maui.FlexSectionItem {
                required property string modelData
                Layout.fillWidth: true
                flat: false
                Component.onCompleted: background.color = Qt.binding(() => userPage.securityRiskBackground)
                iconSource: "emblem-error"
                label1.text: qsTr("Installation issue")
                label2.text: modelData
                label2.wrapMode: Text.Wrap
            }
        }
    }
}
