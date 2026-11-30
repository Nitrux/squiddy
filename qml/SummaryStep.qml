import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.mauikit.controls as Maui

ColumnLayout {
    id: summaryStep
    spacing: Maui.Style.space.big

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
                label2.text: installationPlan.locale || qsTr("Not selected")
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
                label1.text: qsTr("Target disk")
                label2.text: installationPlan.targetDisk || qsTr("Not selected")
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Partitioning")
                label2.text: installationPlan.partitioningMode === "automated" ? qsTr("Use the whole disk")
                    : (installationPlan.partitioningMode === "share" ? qsTr("Install alongside existing partitions")
                        : qsTr("Manual partitioning"))
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                visible: installationPlan.partitioningMode !== "manual"
                label1.text: qsTr("Suspend mode")
                label2.text: installationPlan.swapChoice === "Suspend"
                    ? qsTr("Hibernation") : qsTr("Suspension")
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                label1.text: qsTr("Encryption")
                label2.text: {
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
                visible: !installationPlan.debugMode && installationPlan.targetDiskBytes > 0
                label1.text: qsTr("Selected disk geometry")
                label2.text: qsTr("%1 GiB total; %2-byte logical sectors")
                    .arg((installationPlan.targetDiskBytes / 1073741824).toFixed(2))
                    .arg(installationPlan.logicalBlockSize)
                label2.wrapMode: Text.Wrap
            }
            Maui.SectionItem {
                Layout.fillWidth: true
                Layout.preferredWidth: Maui.Style.units.gridUnit * 16
                flat: true
                visible: installationPlan.partitioningMode === "manual"
                Layout.columnSpan: reviewGrid.columns
                label1.text: qsTr("Manual partition changes")
                label2.text: installationPlan.manualPartitionLayout.map(partition => {
                    const action = partition.action === "delete" ? qsTr("Remove")
                        : partition.action === "create" ? qsTr("Create")
                        : partition.action === "resize" ? qsTr("Resize") : qsTr("Keep")
                    const size = partition.action === "delete" ? ""
                        : partition.action === "resize"
                            ? qsTr(" · %1 → %2 GiB")
                                .arg((partition.originalSectorCount * installationPlan.logicalBlockSize / 1073741824).toFixed(2))
                                .arg((partition.sizeBytes / 1073741824).toFixed(2))
                            : qsTr(" · %1 GiB").arg((partition.sizeBytes / 1073741824).toFixed(2))
                    const role = partition.mountPoint ? qsTr(" · %1").arg(partition.mountPoint) : ""
                    const label = partition.filesystemLabel
                        ? qsTr(" · Label: %1").arg(partition.filesystemLabel) : ""
                    const format = partition.format && partition.action !== "create" ? qsTr(" · Format") : ""
                    const encrypted = partition.encrypted ? qsTr(" · Encrypted") : ""
                    return qsTr("%1: %2%3%4%5%6%7")
                        .arg(partition.device).arg(action).arg(size).arg(role).arg(label).arg(format).arg(encrypted)
                }).join("; ") || qsTr("No staged partition changes.")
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

            ColumnLayout {
                id: partitionMap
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
                    label1.text: qsTr("Planned Partitions")
                    label2.text: !partitionMap.totalBytes
                        ? qsTr("The filesystem layout is not available.")
                        : installationPlan.partitioningMode === "manual"
                            ? qsTr("Your configured partitions.")
                            : qsTr("After reserving space for EFI and swap, Nitrux allocates 23% to root, 67% to home, and 10% to system data.")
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
                                    text: [modelData.label || modelData.filesystemLabel || modelData.device,
                                        [modelData.mountPoint, modelData.filesystem].filter(value => value).join(" · "),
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
            Layout.fillWidth: true
            visible: !installationPlan.debugMode
            checked: installationPlan.acknowledgeDiskErasure
            text: installationPlan.partitioningMode === "automated"
                ? qsTr("I understand that installing will erase all data on %1.")
                    .arg(installationPlan.targetDisk || qsTr("the selected disk"))
                : (installationPlan.partitioningMode === "share"
                    ? qsTr("I understand that installing will add and format partitions in unallocated space on %1.")
                        .arg(installationPlan.targetDisk || qsTr("the selected disk"))
                    : (!installationPlan.targetDiskInfo.gpt
                        ? qsTr("I understand that installing will replace the partition table and format assigned partitions on %1.")
                            .arg(installationPlan.targetDisk || qsTr("the selected disk"))
                        : qsTr("I understand that installing will format the assigned partitions on %1, including the selected EFI partition.")
                            .arg(installationPlan.targetDisk || qsTr("the selected disk"))))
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
                iconSource: "emblem-error"
                label1.text: qsTr("Installation issue")
                label2.text: modelData
                label2.wrapMode: Text.Wrap
            }
        }
    }
}
