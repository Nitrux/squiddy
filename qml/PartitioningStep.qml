import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.mauikit.controls as Maui

ColumnLayout {
    id: partitioningStep
    spacing: Maui.Style.space.big

    function assignmentCount(role) {
        const assignments = installationPlan.manualAssignments
        let count = 0
        for (const device in assignments) {
            if (assignments[device] === role)
                count++
        }
        return count
    }

    function hasAssignment(role) { return assignmentCount(role) > 0 }

    function lvmOptions(role) {
        const options = [{ text: qsTr("Not assigned"), device: "", reason: "" }]
        const entries = role === "/boot/efi"
            ? (installationPlan.targetDiskInfo.partitions || []).filter(partition =>
                String(partition.typeGuid).toLowerCase() === "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"
                && partition.filesystem === "vfat")
            : installationPlan.logicalVolumes
        for (const entry of entries) {
            options.push({
                text: qsTr("%1 • %2 GiB%3").arg(entry.device)
                    .arg((entry.sizeBytes / 1073741824).toFixed(2))
                    .arg(entry.reason ? " • " + entry.reason : entry.encrypted ? " • " + qsTr("LUKS2") : ""),
                device: entry.device,
                reason: entry.reason || ""
            })
        }
        return options
    }

    function assignedDevice(role) {
        for (const device in installationPlan.manualAssignments) {
            if (installationPlan.manualAssignments[device] === role) return device
        }
        return ""
    }

    function hasShareSource() {
        const info = installationPlan.targetDiskInfo
        return (info.freeExtents || []).some(extent => extent.sizeBytes > 0)
            || (info.partitions || []).some(partition => partition.shrinkable)
    }

    function shareAreaOptions() {
        const info = installationPlan.targetDiskInfo
        const options = (info.freeExtents || []).filter(extent => extent.sizeBytes > 0).map(extent => ({
            text: qsTr("Unallocated • %1 GiB • starts at %2 GiB")
                .arg((extent.sizeBytes / 1073741824).toFixed(2))
                .arg((extent.startSector * info.sectorSize / 1073741824).toFixed(2)),
            startSector: extent.startSector,
            resizeDevice: "",
            freeMiB: Math.floor(extent.sizeBytes / 1048576),
            maximumMiB: Math.floor(extent.sizeBytes / 1048576)
        }))
        for (const partition of info.partitions || []) {
            if (!partition.shrinkable)
                continue
            options.push({
                text: qsTr("Shrink %1 (%2) • %3 GiB already free after it")
                    .arg(partition.device).arg(partition.filesystem)
                    .arg((partition.followingFreeBytes / 1073741824).toFixed(2)),
                startSector: partition.followingFreeStartSector,
                resizeDevice: partition.device,
                freeMiB: Math.floor(partition.followingFreeBytes / 1048576),
                maximumMiB: Math.floor((partition.followingFreeBytes + partition.sizeBytes - 2147483648) / 1048576)
            })
        }
        return options
    }

    function partitionTypeName(typeGuid) {
        const type = String(typeGuid).toLowerCase()
        if (type === "c12a7328-f81f-11d2-ba4b-00a0c93ec93b")
            return qsTr("EFI")
        if (type === "0fc63daf-8483-4772-8e79-3d69d8477de4")
            return qsTr("Linux")
        if (type === "ca7d7ccb-63ed-4c53-861c-1742536059cc")
            return qsTr("LUKS")
        if (type === "0657fd6d-a4ab-43c4-84e5-0933c84b4f4f")
            return qsTr("Swap")
        return qsTr("Other")
    }

    readonly property bool encryptionSelected: installationPlan.partitioningMode !== "manual"
        ? installationPlan.encryptInstallation
        : ((installationPlan.encryptRoot && hasAssignment("/"))
            || (installationPlan.encryptHome && hasAssignment("/home"))
            || (installationPlan.encryptVarLib && hasAssignment("/var/lib"))
            || (installationPlan.encryptSwap && hasAssignment("swap")))

    function encryptionDescription() {
        if (installationPlan.partitioningMode === "lvm-automated")
            return qsTr("The LVM physical volume is encrypted; the EFI partition remains unencrypted.")
        if (installationPlan.partitioningMode !== "manual")
            return installationPlan.encryptInstallation
                ? qsTr("Shared by encrypted partitions.")
                : qsTr("Encryption is disabled.")
        const roles = []
        if (installationPlan.encryptRoot && hasAssignment("/")) roles.push("/")
        if (installationPlan.encryptHome && hasAssignment("/home")) roles.push("/home")
        if (installationPlan.encryptVarLib && hasAssignment("/var/lib")) roles.push("/var/lib")
        if (installationPlan.encryptSwap && hasAssignment("swap")) roles.push(qsTr("swap"))
        return roles.length > 0
            ? qsTr("Encrypted partitions: %1.").arg(roles.join(", "))
            : qsTr("Choose encryption for each assigned partition.")
    }

    readonly property bool readyToContinue: installationPlan.targetDisk.length > 0
        && (installationPlan.partitioningMode !== "share"
            || (installationPlan.targetDiskInfo.gpt === true
                && partitioningStep.hasShareSource()))
        && ((installationPlan.partitioningMode !== "manual" && installationPlan.partitioningMode !== "lvm")
            || (assignmentCount("/boot/efi") === 1 && assignmentCount("/") === 1
                && assignmentCount("/home") <= 1 && assignmentCount("/var/lib") <= 1
                && assignmentCount("swap") <= 1))

    ButtonGroup { id: targetDiskSelectionGroup; exclusive: true }

    Maui.SectionHeader {
        Layout.fillWidth: true
        text1: qsTr("Where should Nitrux live?")
        text2: qsTr("Select a disk and partitioning method.")
        label1.font.weight: Font.Normal
        label1.font.pointSize: Maui.Style.fontSizes.enormous * 2
        label1.wrapMode: Text.WordWrap
        label2.wrapMode: Text.WordWrap
    }

    Rectangle {
        Layout.fillWidth: true
        color: cardPalette.fill
        radius: Maui.Style.radiusV
        border.color: cardPalette.outline
        implicitHeight: diskCardLayout.implicitHeight + Maui.Style.contentMargins * 2

        ColumnLayout {
            id: diskCardLayout
            anchors.fill: parent
            anchors.margins: Maui.Style.contentMargins
            spacing: Maui.Style.space.small

            Maui.SectionHeader {
                Layout.fillWidth: true
                text1: installationPlan.partitioningMode === "lvm" ? qsTr("Choose an EFI Disk") : qsTr("Choose a Disk")
                text2: installationPlan.partitioningMode === "lvm"
                    ? qsTr("Select the GPT disk containing the EFI System Partition. Its partition table will be preserved.")
                    : qsTr("Writable, unmounted disks are listed.")
                label2.wrapMode: Text.WordWrap
            }

            Repeater {
                model: installationPlan.availableTargetDisks

                delegate: CheckBox {
                    id: targetDiskChoice

                    Layout.fillWidth: true
                    LayoutMirroring.enabled: true
                    ButtonGroup.group: targetDiskSelectionGroup
                    padding: Maui.Style.contentMargins
                    text: installationPlan.diskDisplayName(modelData)
                    implicitHeight: Math.max(contentItem.implicitHeight, indicator.implicitHeight)
                        + topPadding + bottomPadding
                    Binding on checked {
                        value: installationPlan.targetDisk === modelData
                        restoreMode: Binding.RestoreBinding
                    }
                    onClicked: installationPlan.targetDisk = modelData

                    contentItem: ColumnLayout {
                        spacing: Maui.Style.space.small

                        Label {
                            Layout.fillWidth: true
                            Layout.rightMargin: targetDiskChoice.indicator.implicitWidth + targetDiskChoice.spacing
                            text: installationPlan.diskDisplayName(modelData)
                            font: Maui.Style.h2Font
                            horizontalAlignment: Text.AlignLeft
                            elide: Text.ElideRight
                        }

                        Label {
                            Layout.fillWidth: true
                            Layout.rightMargin: targetDiskChoice.indicator.implicitWidth + targetDiskChoice.spacing
                            text: qsTr("Device: %1").arg(modelData)
                            font.pointSize: Maui.Style.fontSizes.small
                            opacity: targetDiskChoice.checked ? 0.8 : 0.6
                            horizontalAlignment: Text.AlignLeft
                            elide: Text.ElideRight
                        }
                    }

                    background: Rectangle {
                        radius: Maui.Style.radiusV
                        color: cardPalette.fill
                        border.color: cardPalette.outline
                    }
                }
            }

            Label {
                Layout.fillWidth: true
                visible: installationPlan.availableTargetDisks.length === 0
                text: qsTr("No suitable target disks were found.")
                wrapMode: Text.WordWrap
            }
        }
    }

    Rectangle {
        Layout.fillWidth: true
        color: cardPalette.fill
        radius: Maui.Style.radiusV
        border.color: cardPalette.outline
        implicitHeight: modeCardLayout.implicitHeight + Maui.Style.contentMargins * 2

        ColumnLayout {
            id: modeCardLayout
            anchors.fill: parent
            anchors.margins: Maui.Style.contentMargins
            spacing: Maui.Style.space.small

            Maui.SectionHeader {
                Layout.fillWidth: true
                text1: qsTr("Partitioning Method")
                text2: qsTr("Choose how to use this disk.")
            }

            ComboBox {
                id: partitioningModeCombo
                Layout.fillWidth: true
                Layout.leftMargin: Maui.Style.space.small
                Layout.rightMargin: Maui.Style.space.small
                model: [
                    { text: qsTr("Use the whole disk"), value: "automated" },
                    { text: qsTr("Install alongside existing partitions"), value: "share" },
                    { text: qsTr("Manual partitioning"), value: "manual" }
                ].concat(installationPlan.debugMode ? [] : [
                    { text: qsTr("Erase disk and use LVM"), value: "lvm-automated" },
                    { text: qsTr("Use existing LVM logical volumes"), value: "lvm" }
                ])
                textRole: "text"
                valueRole: "value"
                currentIndex: model.findIndex(choice => choice.value === installationPlan.partitioningMode)
                onActivated: installationPlan.partitioningMode = currentValue
                popup.height: Math.min(popup.implicitHeight, Maui.Style.rowHeight * 4)
                popupScrollBar: true
                delegate: MenuItem {
                    width: ListView.view.width
                    text: partitioningModeCombo.model[index].text
                    highlighted: partitioningModeCombo.highlightedIndex === index
                }
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                visible: installationPlan.partitioningMode === "lvm"
                flat: false
                iconSource: "drive-harddisk"
                label1.text: qsTr("Existing Logical Volumes")
                label2.text: qsTr("Selected logical volumes will be formatted. Unselected volumes, volume groups, and the EFI filesystem will be preserved. Unlock encrypted LVM physical volumes before continuing. The installed system prompts for their passphrases at boot. Linear and striped volumes are supported.")
                label2.wrapMode: Text.WordWrap
                Button {
                    text: qsTr("Refresh Volumes")
                    onClicked: installationPlan.refreshLogicalVolumes()
                }
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                visible: installationPlan.partitioningMode === "lvm" && installationPlan.lvmDiscoveryError.length > 0
                flat: false
                iconSource: "emblem-error"
                label1.text: qsTr("LVM discovery failed")
                label2.text: installationPlan.lvmDiscoveryError
                label2.font: Maui.Style.monospacedFont
                label2.wrapMode: Text.WordWrap
            }

            Repeater {
                model: installationPlan.partitioningMode === "lvm"
                    ? ["/boot/efi", "/", "/home", "/var/lib", "swap"] : []
                delegate: Maui.FlexSectionItem {
                    required property string modelData
                    Layout.fillWidth: true
                    enabled: installationPlan.targetDisk.length > 0
                    flat: true
                    label1.text: modelData === "swap" ? qsTr("Swap logical volume") : modelData
                    label2.text: modelData === "/boot/efi" ? qsTr("Reuse an existing EFI System Partition without formatting it.")
                        : modelData === "/" ? qsTr("Required. Format this logical volume as XFS.")
                        : modelData === "swap" ? qsTr("Optional. Choose a volume and select volume swap below.")
                        : qsTr("Optional. Format as F2FS, or leave unassigned to keep this directory on root.")
                    label2.wrapMode: Text.WordWrap
                    ComboBox {
                        id: lvmDeviceCombo
                        Layout.fillWidth: true
                        model: partitioningStep.lvmOptions(modelData)
                        textRole: "text"
                        valueRole: "device"
                        currentIndex: model.findIndex(choice => choice.device === partitioningStep.assignedDevice(modelData))
                        onActivated: installationPlan.setLvmAssignment(modelData, currentValue)
                        popup.height: Math.min(popup.implicitHeight, Maui.Style.rowHeight * 8)
                        popupScrollBar: true
                        delegate: MenuItem {
                            width: ListView.view.width
                            text: lvmDeviceCombo.model[index].text
                            enabled: lvmDeviceCombo.model[index].reason.length === 0
                            highlighted: lvmDeviceCombo.highlightedIndex === index
                        }
                    }
                }
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                visible: installationPlan.partitioningMode === "lvm" || installationPlan.partitioningMode === "lvm-automated"
                enabled: installationPlan.targetDisk.length > 0
                flat: true
                label1.text: qsTr("Swap")
                label2.text: qsTr("Choose how to provide swap for this installation.")
                label2.wrapMode: Text.WordWrap
                ComboBox {
                    id: lvmSwapCombo
                    Layout.fillWidth: true
                    model: [
                        { text: qsTr("No swap"), value: "None" },
                        { text: qsTr("Swap file"), value: "File" },
                        { text: installationPlan.partitioningMode === "lvm-automated"
                            ? qsTr("New logical volume") : qsTr("Selected logical volume"), value: "Small" }
                    ].concat(installationPlan.hibernationAvailable
                        ? [{ text: installationPlan.partitioningMode === "lvm-automated"
                            ? qsTr("Hibernation using a new volume") : qsTr("Hibernation using selected volume"), value: "Suspend" }] : [])
                    textRole: "text"
                    valueRole: "value"
                    currentIndex: model.findIndex(choice => choice.value === installationPlan.swapChoice)
                    onActivated: installationPlan.swapChoice = currentValue
                    delegate: MenuItem {
                        width: ListView.view.width
                        text: lvmSwapCombo.model[index].text
                        highlighted: lvmSwapCombo.highlightedIndex === index
                    }
                }
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                flat: true
                visible: installationPlan.partitioningMode === "manual"
                enabled: installationPlan.targetDisk.length > 0
                label1.text: qsTr("Manual Partitioning")
                label2.text: installationPlan.manualPartitionLayout.length > 0
                    ? qsTr("%1 partition entries in the staged layout.")
                        .arg(installationPlan.manualPartitionLayout.length)
                    : qsTr("Assign partitions for Nitrux.")
                label2.wrapMode: Text.WordWrap

                Button {
                    text: qsTr("Edit Partitions")
                    onClicked: manualPartitionEditor.open()
                }
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                flat: true
                visible: installationPlan.partitioningMode === "share"
                enabled: installationPlan.targetDisk.length > 0
                label1.text: qsTr("Installation location")
                label2.text: qsTr("Choose unallocated space or a partition to shrink.")
                label2.wrapMode: Text.WordWrap

                ComboBox {
                    id: shareAreaCombo
                    Layout.fillWidth: true
                    textRole: "text"
                    model: partitioningStep.shareAreaOptions()
                    displayText: currentIndex >= 0 ? model[currentIndex].text : ""
                    contentItem: Text {
                        leftPadding: Maui.Style.contentMargins
                        rightPadding: shareAreaCombo.indicator.width + Maui.Style.contentMargins
                        text: shareAreaCombo.displayText
                        font: shareAreaCombo.font
                        color: shareAreaCombo.palette.buttonText
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                    }
                    currentIndex: model.findIndex(choice =>
                        choice.startSector === (installationPlan.sharedSpaceStartSector
                            || installationPlan.targetDiskInfo.freeStartSector)
                        && choice.resizeDevice === installationPlan.sharedResizeDevice)
                    onActivated: {
                        const choice = model[currentIndex]
                        installationPlan.sharedSpaceStartSector = choice.startSector
                        installationPlan.sharedResizeDevice = choice.resizeDevice
                        installationPlan.sharedSpaceMiB = choice.maximumMiB >= installationPlan.minimumSharedSpaceMiB
                            ? Math.max(choice.freeMiB, installationPlan.minimumSharedSpaceMiB) : choice.freeMiB
                    }
                    popup.height: Math.min(popup.implicitHeight, Maui.Style.rowHeight * 8)
                    popupScrollBar: true
                    delegate: MenuItem {
                        width: ListView.view.width
                        text: shareAreaCombo.model[index].text
                        highlighted: shareAreaCombo.highlightedIndex === index
                    }
                }
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                flat: true
                visible: installationPlan.partitioningMode === "share"
                enabled: installationPlan.targetDisk.length > 0
                label1.text: qsTr("Space allocated to Nitrux")
                label2.text: qsTr("%1 MiB selected.").arg(spaceSizeSlider.value)
                label2.wrapMode: Text.WordWrap

                Slider {
                    id: spaceSizeSlider
                    Layout.fillWidth: true
                    readonly property int maximumSpaceMiB: shareAreaCombo.currentIndex >= 0
                            && shareAreaCombo.currentIndex < shareAreaCombo.model.length
                        ? shareAreaCombo.model[shareAreaCombo.currentIndex].maximumMiB : 100
                    from: maximumSpaceMiB >= installationPlan.minimumSharedSpaceMiB
                        ? installationPlan.minimumSharedSpaceMiB : maximumSpaceMiB
                    to: maximumSpaceMiB
                    stepSize: Math.max(1, Math.floor((to - from) / 100))
                    value: maximumSpaceMiB >= installationPlan.minimumSharedSpaceMiB
                        ? Math.min(maximumSpaceMiB, Math.max(installationPlan.minimumSharedSpaceMiB,
                            installationPlan.sharedSpaceMiB > 0 ? installationPlan.sharedSpaceMiB
                                : shareAreaCombo.currentIndex >= 0
                                    ? shareAreaCombo.model[shareAreaCombo.currentIndex].freeMiB : maximumSpaceMiB))
                        : maximumSpaceMiB
                    enabled: maximumSpaceMiB >= installationPlan.minimumSharedSpaceMiB
                    onMoved: installationPlan.sharedSpaceMiB = Math.max(
                        installationPlan.minimumSharedSpaceMiB, Math.round(value))
                }
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                visible: installationPlan.partitioningMode === "share"
                    && (shareAreaCombo.currentIndex < 0
                        || shareAreaCombo.model[shareAreaCombo.currentIndex].maximumMiB
                            < installationPlan.minimumSharedSpaceMiB
                        || (installationPlan.sharedSpaceMiB > 0
                            && installationPlan.sharedSpaceMiB < installationPlan.minimumSharedSpaceMiB)
                        || (shareAreaCombo.currentIndex >= 0
                            && spaceSizeSlider.value >= spaceSizeSlider.maximumSpaceMiB))
                flat: false
                iconSource: "emblem-warning"
                label1.text: shareAreaCombo.currentIndex < 0
                    || shareAreaCombo.model[shareAreaCombo.currentIndex].maximumMiB
                        < installationPlan.minimumSharedSpaceMiB
                    || (installationPlan.sharedSpaceMiB > 0
                        && installationPlan.sharedSpaceMiB < installationPlan.minimumSharedSpaceMiB)
                    ? qsTr("Not enough space") : qsTr("Maximum space selected")
                label2.text: shareAreaCombo.currentIndex < 0
                    ? qsTr("No unallocated space or supported partition can provide the required installation area.")
                    : (shareAreaCombo.model[shareAreaCombo.currentIndex].maximumMiB
                        < installationPlan.minimumSharedSpaceMiB
                        ? qsTr("Choose a larger free area or a partition with more space to reclaim.")
                        : (installationPlan.sharedSpaceMiB > 0
                            && installationPlan.sharedSpaceMiB < installationPlan.minimumSharedSpaceMiB
                            ? qsTr("Allocate at least %1 MiB for the Nitrux partition layout.")
                                .arg(installationPlan.minimumSharedSpaceMiB)
                            : qsTr("This location has no more space available for Nitrux.")))
                label2.wrapMode: Text.WordWrap
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                flat: true
                visible: installationPlan.partitioningMode === "automated" || installationPlan.partitioningMode === "share"
                enabled: installationPlan.targetDisk.length > 0
                label1.text: qsTr("Suspend mode")
                label2.text: qsTr("Choose swap space for suspension or hibernation.")
                label2.wrapMode: Text.WordWrap

                ComboBox {
                    id: suspendModeCombo
                    Layout.fillWidth: true
                    model: installationPlan.hibernationAvailable
                        ? [
                            { text: qsTr("Suspension"), value: "Small" },
                            { text: qsTr("Hibernation"), value: "Suspend" }
                        ]
                        : [{ text: qsTr("Suspension"), value: "Small" }]
                    textRole: "text"
                    valueRole: "value"
                    currentIndex: installationPlan.swapChoice === "Suspend" ? 1 : 0
                    onActivated: installationPlan.swapChoice = currentValue
                    popup.height: Math.min(popup.implicitHeight, Maui.Style.rowHeight * 4)
                    popupScrollBar: true
                    delegate: MenuItem {
                        width: ListView.view.width
                        text: suspendModeCombo.model[index].text
                        highlighted: suspendModeCombo.highlightedIndex === index
                    }
                }
            }
        }
    }

    ManualPartitionEditor {
        id: manualPartitionEditor
        targetDevice: installationPlan.targetDisk
        diskInfo: installationPlan.targetDiskInfo
        assignments: installationPlan.manualAssignments
        labels: installationPlan.partitionLabels
        stagedLayout: installationPlan.manualPartitionLayout
        onPartitionLayoutAccepted: function(layout) { installationPlan.setManualPartitionLayout(layout) }
    }

    Rectangle {
        Layout.fillWidth: true
        enabled: installationPlan.targetDisk.length > 0
        visible: installationPlan.partitioningMode !== "manual" && installationPlan.partitioningMode !== "lvm"
        color: cardPalette.fill
        radius: Maui.Style.radiusV
        border.color: cardPalette.outline
        implicitHeight: optionsCardLayout.implicitHeight + Maui.Style.contentMargins * 2

        ColumnLayout {
            id: optionsCardLayout
            anchors.fill: parent
            anchors.margins: Maui.Style.contentMargins
            spacing: Maui.Style.space.small

            Maui.SectionHeader {
                Layout.fillWidth: true
                text1: qsTr("Encryption")
                text2: installationPlan.partitioningMode === "manual"
                    ? qsTr("Set LUKS2 encryption for assigned partitions.")
                    : installationPlan.partitioningMode === "lvm-automated"
                        ? qsTr("Optionally encrypt the LVM physical volume with LUKS2.")
                        : qsTr("Optionally encrypt Nitrux partitions with LUKS2.")
            }

            Maui.FlexSectionItem {
                Layout.fillWidth: true
                flat: true
                visible: installationPlan.partitioningMode !== "manual"
                label1.text: installationPlan.partitioningMode === "lvm-automated"
                    ? qsTr("Encrypt the LVM physical volume") : qsTr("Encrypt the Nitrux installation")
                label2.text: installationPlan.partitioningMode === "lvm-automated"
                    ? qsTr("All logical volumes are protected; the EFI partition remains unencrypted.")
                    : qsTr("System, data, and swap are encrypted; EFI stays unencrypted.")
                label2.wrapMode: Text.WordWrap

                template.content: Switch {
                    checked: installationPlan.encryptInstallation
                    onToggled: installationPlan.encryptInstallation = checked
                }
            }

            Maui.SectionHeader {
                Layout.fillWidth: true
                visible: installationPlan.partitioningMode === "manual"
                text1: qsTr("Encryption by Partition")
                text2: qsTr("Set encryption for each assigned partition.")
                label2.wrapMode: Text.WordWrap
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: partitioningStep.encryptionSelected
                spacing: Maui.Style.space.small

                Maui.FlexSectionItem {
                    Layout.fillWidth: true
                    flat: true
                    label1.text: qsTr("Shared encryption passphrase")
                    label2.text: partitioningStep.encryptionDescription()
                    label2.wrapMode: Text.WordWrap

                    Maui.TextField {
                        Layout.fillWidth: true
                        placeholderText: qsTr("Passphrase")
                        echoMode: TextInput.Password
                        onTextChanged: installationPlan.setEncryptionPassphrase(text)
                    }
                }

                Maui.FlexSectionItem {
                    Layout.fillWidth: true
                    flat: true
                    label1.text: qsTr("Confirm encryption passphrase")
                    label2.text: qsTr("Enter the same passphrase again.")
                    label2.wrapMode: Text.Wrap

                    Maui.TextField {
                        Layout.fillWidth: true
                        placeholderText: qsTr("Confirm passphrase")
                        echoMode: TextInput.Password
                        onTextChanged: installationPlan.setEncryptionPassphraseConfirmation(text)
                    }
                }
            }

        }
    }
}
