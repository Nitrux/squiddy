import QtQuick
import QtQuick.Controls
import QtQuick.Effects
import QtQuick.Layouts
import QtQuick.Shapes
import org.mauikit.controls as Maui

Maui.PopupPage {
    id: dialog

    required property string targetDevice
    required property var diskInfo
    required property var assignments
    required property var labels
    property var draft: []
    property var stagedLayout: []
    property int selectedIndex: -1
    property bool newPartitionTableConfirmed: false
    property bool creatingPartition: false
    readonly property bool diskGeometryAvailable: Number.isFinite(Number(diskInfo.sizeBytes))
        && Number(diskInfo.sizeBytes) > 0 && Number.isFinite(Number(diskInfo.sectorSize))
        && Number(diskInfo.sectorSize) > 0 && !diskInfo.error
    readonly property var creationExtents: availableExtents().filter(extent =>
        Number.isFinite(extent.sizeBytes) && extent.sizeBytes >= 1048576)

    title: qsTr("Manual Partitioning")
    page.headerMargins: Maui.Style.defaultPadding
    page.footerMargins: Maui.Style.defaultPadding
    page.floatingHeader: false
    headBar.topPadding: Maui.Style.space.medium
    headBar.bottomPadding: Maui.Style.space.medium
    maxWidth: parent ? Math.min(parent.width - Maui.Style.contentMargins * 2,
                                Maui.Style.units.gridUnit * 58) : implicitWidth
    maxHeight: parent
        ? Math.min(parent.height - Maui.Style.contentMargins * 2, implicitHeight)
        : implicitHeight
    onOpened: {
        resetDraft()
        logState("Editor opened")
    }

    actions: [
        Action {
            text: qsTr("Cancel")
            onTriggered: {
                dialog.logState("Editor cancelled")
                dialog.close()
            }
        },
        Action {
            text: qsTr("Apply")
            enabled: !dialog.draft.some(row => row.action !== "delete" && row.mountPoint === "/etc")
            Maui.Controls.status: Maui.Controls.Positive
            onTriggered: {
                dialog.logState("Layout accepted")
                dialog.partitionLayoutAccepted(dialog.draft)
                dialog.close()
            }
        }
    ]

    signal partitionLayoutAccepted(var layout)

    function logState(event) {
        installationPlan.logPartitionEditor(event, {
            device: targetDevice,
            diskInfo: diskInfo,
            newPartitionTableConfirmed: newPartitionTableConfirmed,
            freeExtents: availableExtents(),
            draft: draft
        })
    }

    function deviceForNumber(number) {
        const disk = String(diskInfo.device || targetDevice)
        return disk + (/[0-9]$/.test(disk) ? "p" : "") + number
    }

    function defaultLabel(role) {
        if (role === "/boot/efi") return "ESP"
        if (role === "/") return "NX_ROOT"
        if (role === "/home") return "NX_HOME"
        if (role === "/var/lib") return "NX_VAR_LIB"
        if (role === "swap") return "SWAP"
        return ""
    }

    function resetDraft(clearChanges) {
        if (!clearChanges && stagedLayout.length > 0) {
            draft = stagedLayout.map(row => Object.assign({}, row))
            newPartitionTableConfirmed = !diskInfo.gpt
                || stagedLayout.every(row => row.action === "create" || row.action === "delete")
            selectedIndex = -1
            return
        }
        const parts = diskInfo.partitions || []
        if (!diskInfo.gpt) {
            draft = parts.map(partition => Object.assign({}, partition, {
                action: "keep",
                partitionNumber: partition.partitionNumber || dialog.partitionNumberFor(partition.device),
                originalStartSector: partition.startSector,
                originalSectorCount: partition.sectorCount,
                originalUuid: partition.uuid,
                originalTypeGuid: partition.typeGuid,
                originalLabel: partition.label,
                originalAttributes: partition.attributes,
                originalFilesystem: partition.filesystem,
                tableId: "",
                mountPoint: "",
                filesystemLabel: partition.filesystemLabel || "",
                encrypted: false,
                format: false
            }))
            newPartitionTableConfirmed = false
            selectedIndex = -1
            return
        }
        newPartitionTableConfirmed = false
        draft = parts.map(partition => {
            const role = clearChanges ? "" : (assignments[partition.device] || "")
            return Object.assign({}, partition, {
                action: "keep",
                tableId: diskInfo.tableId,
                partitionNumber: partition.partitionNumber || dialog.partitionNumberFor(partition.device),
                originalStartSector: partition.startSector,
                originalSectorCount: partition.sectorCount,
                originalUuid: partition.uuid,
                originalTypeGuid: partition.typeGuid,
                originalLabel: partition.label,
                originalAttributes: partition.attributes,
                originalFilesystem: partition.filesystem,
                mountPoint: role,
                filesystemLabel: role ? (labels[role] || defaultLabel(role)) : (partition.filesystemLabel || ""),
                encrypted: role === "/" ? installationPlan.encryptRoot
                    : role === "/home" ? installationPlan.encryptHome
                    : role === "/var/lib" ? installationPlan.encryptVarLib
                    : role === "swap" ? installationPlan.encryptSwap : false,
                format: !!role,
                plannedTypeGuid: role ? dialog.typeForRole(role,
                    role === "/" ? installationPlan.encryptRoot
                    : role === "/home" ? installationPlan.encryptHome
                    : role === "/var/lib" ? installationPlan.encryptVarLib
                    : role === "swap" ? installationPlan.encryptSwap : false) : partition.typeGuid
            })
        })
        selectedIndex = -1
    }

    function updateRow(index, values) {
        const next = draft.slice()
        next[index] = Object.assign({}, next[index], values)
        draft = next
        logState("Partition updated")
    }

    function partitionNumberFor(device) {
        const disk = String(diskInfo.device || targetDevice)
        const suffix = device.substring(disk.length).replace(/^p/, "")
        return Number(suffix)
    }

    function partitionDisplayName(device) {
        return String(device).split("/").pop()
    }

    function sizeDisplay(bytes) {
        const value = Number(bytes)
        if (!Number.isFinite(value) || value <= 0) return qsTr("Unknown")
        if (value >= 1073741824) return qsTr("%1 GiB").arg((value / 1073741824).toFixed(2))
        return qsTr("%1 MiB").arg(Math.max(1, Math.round(value / 1048576)))
    }

    function mountPointLabel(role) {
        if (role === "/boot/efi") return qsTr("/boot/efi")
        if (role === "/") return qsTr("/")
        if (role === "/home") return qsTr("/home")
        if (role === "/var/lib") return qsTr("/var/lib")
        if (role === "swap") return qsTr("Swap")
        return ""
    }

    function partitionFilesystem(row) {
        if (row.mountPoint === "/boot/efi") return qsTr("FAT32")
        if (row.mountPoint === "/") return qsTr("XFS")
        if (row.mountPoint === "/home" || row.mountPoint === "/var/lib") return qsTr("F2FS")
        if (row.mountPoint === "swap") return qsTr("Linuxswap")
        return row.filesystem || dialog.typeLabel(row.typeGuid)
    }

    function availableExtents() {
        if (!diskGeometryAvailable) return []
        const initialExtents = newPartitionTableConfirmed ? [{
            startSector: 2048,
            sectorCount: Math.max(0, Math.floor(Number(diskInfo.sizeBytes) / Number(diskInfo.sectorSize)) - 2048 - 33)
        }] : (diskInfo.gpt ? (diskInfo.freeExtents || []) : [])
        const extents = initialExtents.filter(extent => extent.sectorCount > 0)
            .map(extent => ({startSector: Number(extent.startSector), sectorCount: Number(extent.sectorCount)}))
        for (const partition of draft) {
            if (newPartitionTableConfirmed) break
            if (partition.action === "delete")
                extents.push({startSector: Number(partition.originalStartSector),
                    sectorCount: Number(partition.originalSectorCount)})
            else if (partition.action === "resize" && (partition.format
                     || Number(partition.startSector) !== Number(partition.originalStartSector)))
                extents.push({startSector: Number(partition.originalStartSector),
                    sectorCount: Number(partition.originalSectorCount)})
            else if (partition.action === "resize"
                     && Number(partition.sectorCount) < Number(partition.originalSectorCount))
                extents.push({startSector: Number(partition.startSector) + Number(partition.sectorCount),
                    sectorCount: Number(partition.originalStartSector) + Number(partition.originalSectorCount)
                        - Number(partition.startSector) - Number(partition.sectorCount)})
        }
        const occupied = draft.filter(partition => partition.action !== "delete")
            .map(partition => ({start: Number(partition.startSector), end: Number(partition.startSector) + Number(partition.sectorCount)}))
        const result = []
        for (const extent of extents) {
            let segments = [{start: Number(extent.startSector), end: Number(extent.startSector) + Number(extent.sectorCount)}]
            for (const part of occupied) {
                const next = []
                for (const segment of segments) {
                    if (part.end <= segment.start || part.start >= segment.end) {
                        next.push(segment)
                        continue
                    }
                    if (part.start > segment.start) next.push({start: segment.start, end: part.start})
                    if (part.end < segment.end) next.push({start: part.end, end: segment.end})
                }
                segments = next
            }
            for (const segment of segments) {
                if (segment.end > segment.start)
                    result.push({startSector: segment.start, sectorCount: segment.end - segment.start,
                                 sizeBytes: (segment.end - segment.start) * Number(diskInfo.sectorSize)})
            }
        }
        return result
    }

    function partitionPlacementAvailable(index, startSector, sectorCount) {
        if (!diskGeometryAvailable || index < 0 || index >= draft.length
                || !Number.isSafeInteger(startSector) || !Number.isSafeInteger(sectorCount)
                || startSector < 2048 || sectorCount < 1)
            return false
        const endSector = startSector + sectorCount
        const usableEnd = Math.floor(Number(diskInfo.sizeBytes) / Number(diskInfo.sectorSize)) - 33
        return Number.isSafeInteger(endSector) && endSector <= usableEnd
            && !draft.some((row, rowIndex) => rowIndex !== index && row.action !== "delete"
                && startSector < Number(row.startSector) + Number(row.sectorCount)
                && Number(row.startSector) < endSector)
    }

    function nextPartitionNumber() {
        const used = draft.filter(partition => partition.action !== "delete")
            .map(partition => Number(partition.partitionNumber))
        for (let number = 1; number <= 128; ++number)
            if (!used.includes(number)) return number
        return 0
    }

    function filesystemForRole(role) {
        if (role === "/boot/efi") return "vfat"
        if (role === "/") return "xfs"
        if (role === "/home" || role === "/var/lib") return "f2fs"
        if (role === "swap") return "swap"
        return ""
    }

    function typeForRole(role, encrypted) {
        if (role === "/boot/efi") return "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"
        if (role === "swap") return encrypted ? "ca7d7ccb-63ed-4c53-861c-1742536059cc"
                                              : "0657fd6d-a4ab-43c4-84e5-0933c84b4f4f"
        return encrypted ? "ca7d7ccb-63ed-4c53-861c-1742536059cc"
                         : "0fc63daf-8483-4772-8e79-3d69d8477de4"
    }

    function addPartition(startSector, sectorCount) {
        const number = nextPartitionNumber()
        if (number < 1 || sectorCount < 1) return
        const row = {
            device: deviceForNumber(number),
            partitionNumber: number,
            startSector: startSector,
            sectorCount: sectorCount,
            sizeBytes: sectorCount * Number(diskInfo.sectorSize),
            typeGuid: "0fc63daf-8483-4772-8e79-3d69d8477de4",
            plannedTypeGuid: "0fc63daf-8483-4772-8e79-3d69d8477de4",
            uuid: "",
            filesystem: "",
            label: "",
            attributes: "",
            action: "create",
            originalStartSector: 0,
            originalSectorCount: 0,
            originalUuid: "",
            originalTypeGuid: "",
            originalLabel: "",
            originalAttributes: "",
            originalFilesystem: "",
            tableId: String(diskInfo.tableId || ""),
            mountPoint: "",
            filesystemLabel: "",
            encrypted: false
        }
        draft = draft.concat([row])
        selectedIndex = draft.length - 1
        logState("Partition created")
    }

    stack: ColumnLayout {
        Layout.fillWidth: true
        Layout.fillHeight: true
        spacing: Maui.Style.space.small

        RowLayout {
            Layout.fillWidth: true
            Layout.rightMargin: Maui.Style.contentMargins
            Layout.topMargin: Maui.Style.space.medium
            Layout.bottomMargin: Maui.Style.space.medium
            Maui.SectionHeader {
                Layout.fillWidth: true
                text2: qsTr("Changes apply at installation. Removed or formatted partitions lose data.")
                label2.wrapMode: Text.WordWrap
            }
            Button {
                text: qsTr("Revert All Changes")
                enabled: dialog.newPartitionTableConfirmed
                    || dialog.draft.some(partition => partition.action !== "keep")
                    || dialog.draft.some(partition => !!partition.mountPoint)
                onClicked: {
                    dialog.resetDraft(true)
                    dialog.logState("Changes reverted")
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: Maui.Style.contentMargins
            Layout.rightMargin: Maui.Style.contentMargins
            spacing: Maui.Style.space.small

            Item {
                id: partitionMap
                Layout.fillWidth: true
                Layout.preferredHeight: Maui.Style.rowHeight * 0.55
                readonly property real totalSectors: Math.max(1,
                    Math.floor(Number(dialog.diskInfo.sizeBytes) / Number(dialog.diskInfo.sectorSize)))
                clip: true
                layer.enabled: true
                layer.effect: MultiEffect {
                    maskEnabled: true
                    maskSource: ShaderEffectSource {
                        sourceItem: Rectangle {
                            width: partitionMap.width
                            height: partitionMap.height
                            radius: partitionMapBackground.radius
                        }
                    }
                }

                Rectangle {
                    id: partitionMapBackground
                    anchors.fill: parent
                    radius: Math.min(Maui.Style.radiusV, 3)
                    color: Qt.rgba(Maui.Theme.textColor.r, Maui.Theme.textColor.g,
                                   Maui.Theme.textColor.b, 0.08)
                    border.color: Qt.rgba(Maui.Theme.textColor.r, Maui.Theme.textColor.g,
                                          Maui.Theme.textColor.b, 0.25)
                    border.width: 1
                }
                Repeater {
                    model: dialog.draft.filter(row => row.action !== "delete")
                    delegate: Rectangle {
                        required property int index
                        required property var modelData
                        readonly property real segmentHue: (index * 0.19 + 0.54) % 1
                        readonly property color segmentColor: Qt.hsla(segmentHue, 0.52, 0.48, 1)
                        readonly property color segmentBorderColor: Qt.hsla(segmentHue, 0.52, 0.40, 1)
                        readonly property real barBorder: partitionMapBackground.border.width
                        readonly property real barWidth: Math.max(0, partitionMap.width - barBorder * 2)
                        x: barBorder + Number(modelData.startSector) / partitionMap.totalSectors * barWidth
                        y: barBorder
                        width: Math.max(0, Number(modelData.sectorCount) / partitionMap.totalSectors * barWidth)
                        height: Math.max(0, partitionMap.height - barBorder * 2)
                        color: segmentColor
                        border.color: segmentBorderColor
                        border.width: 1
                    }
                }
            }

            Item {
                Layout.fillWidth: true
                Layout.topMargin: Maui.Style.contentMargins + Maui.Style.space.medium - Maui.Style.space.small
                implicitHeight: partitionLegend.implicitHeight
                Row {
                    id: partitionLegend
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: Maui.Style.space.small
                    Repeater {
                        model: dialog.draft.filter(row => row.action !== "delete")
                        delegate: RowLayout {
                            required property int index
                            required property var modelData
                            spacing: Maui.Style.space.tiny
                            Rectangle {
                                Layout.preferredWidth: Maui.Style.iconSizes.small
                                Layout.preferredHeight: Maui.Style.iconSizes.small
                                radius: Maui.Style.radiusV / 2
                                color: Qt.hsla((index * 0.19 + 0.54) % 1, 0.52, 0.48, 1)
                            }
                            Label {
                                text: qsTr("%1 • %2")
                                    .arg(dialog.partitionDisplayName(modelData.device))
                                    .arg(dialog.sizeDisplay(modelData.sizeBytes))
                                color: Maui.Theme.textColor
                                opacity: 0.8
                            }
                        }
                    }
                }
            }

            Rectangle {
                id: partitionTable
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: Maui.Style.contentMargins + Maui.Style.space.medium - Maui.Style.space.small
                Layout.preferredHeight: Maui.Style.rowHeight * Math.max(4, dialog.draft.length + 2)
                Layout.minimumHeight: Maui.Style.rowHeight * Math.max(4, dialog.draft.length + 2)
                color: "transparent"
                border.color: Qt.rgba(Maui.Theme.textColor.r, Maui.Theme.textColor.g,
                                      Maui.Theme.textColor.b, 0.25)
                border.width: 1
                radius: Maui.Style.radiusV

                ColumnLayout {
                    id: partitionTableContent
                    readonly property real nameStart: 0.00
                    readonly property real nameWidth: 0.23
                    readonly property real filesystemStart: 0.25
                    readonly property real filesystemWidth: 0.15
                    readonly property real labelStart: 0.42
                    readonly property real labelWidth: 0.20
                    readonly property real mountPointStart: 0.64
                    readonly property real mountPointWidth: 0.20
                    readonly property real sizeStart: 0.86
                    readonly property real sizeWidth: 0.14
                    readonly property real firstSeparator: 0.24
                    readonly property real secondSeparator: 0.41
                    readonly property real thirdSeparator: 0.63
                    readonly property real fourthSeparator: 0.85
                    readonly property color separatorColor: Qt.rgba(Maui.Theme.textColor.r,
                        Maui.Theme.textColor.g, Maui.Theme.textColor.b, 0.18)
                    anchors.fill: parent
                    anchors.bottomMargin: Maui.Style.space.small
                    anchors.leftMargin: 0
                    anchors.rightMargin: 0
                    spacing: Maui.Style.space.small

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Maui.Style.rowHeight
                        color: "transparent"
                        Shape {
                            id: headerBackground
                            anchors.fill: parent
                            anchors.margins: partitionTable.border.width
                            readonly property real cornerRadius: Math.max(0,
                                partitionTable.radius - partitionTable.border.width)

                            ShapePath {
                                fillColor: Qt.rgba(Maui.Theme.textColor.r, Maui.Theme.textColor.g,
                                                   Maui.Theme.textColor.b, 0.04)
                                strokeColor: "transparent"
                                startX: headerBackground.cornerRadius
                                startY: 0
                                PathLine { x: headerBackground.width - headerBackground.cornerRadius; y: 0 }
                                PathArc {
                                    x: headerBackground.width
                                    y: headerBackground.cornerRadius
                                    radiusX: headerBackground.cornerRadius
                                    radiusY: headerBackground.cornerRadius
                                    direction: PathArc.Clockwise
                                }
                                PathLine { x: headerBackground.width; y: headerBackground.height }
                                PathLine { x: 0; y: headerBackground.height }
                                PathLine { x: 0; y: headerBackground.cornerRadius }
                                PathArc {
                                    x: headerBackground.cornerRadius
                                    y: 0
                                    radiusX: headerBackground.cornerRadius
                                    radiusY: headerBackground.cornerRadius
                                    direction: PathArc.Clockwise
                                }
                            }
                        }
                        Item {
                            anchors.fill: parent
                            anchors.leftMargin: Maui.Style.space.tiny
                            anchors.rightMargin: Maui.Style.space.tiny
                            Label { x: parent.width * partitionTableContent.nameStart + Maui.Style.space.small; width: Math.max(0, parent.width * partitionTableContent.nameWidth - Maui.Style.space.small); anchors.verticalCenter: parent.verticalCenter; text: qsTr("Name"); font: Maui.Style.h2Font; elide: Text.ElideRight }
                            Label { x: parent.width * partitionTableContent.filesystemStart; width: parent.width * partitionTableContent.filesystemWidth; anchors.verticalCenter: parent.verticalCenter; text: qsTr("File System"); font: Maui.Style.h2Font; elide: Text.ElideRight }
                            Label { x: parent.width * partitionTableContent.labelStart; width: parent.width * partitionTableContent.labelWidth; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Label"); font: Maui.Style.h2Font; elide: Text.ElideRight }
                            Label { x: parent.width * partitionTableContent.mountPointStart; width: parent.width * partitionTableContent.mountPointWidth; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Mount Point"); font: Maui.Style.h2Font; elide: Text.ElideRight }
                            Label { x: parent.width * partitionTableContent.sizeStart + Maui.Style.space.small; width: Math.max(0, parent.width * partitionTableContent.sizeWidth - Maui.Style.space.small * 2); anchors.verticalCenter: parent.verticalCenter; text: qsTr("Size"); font: Maui.Style.h2Font; elide: Text.ElideRight }
                            Rectangle { x: parent.width * partitionTableContent.firstSeparator; width: partitionTable.border.width; height: parent.height; color: partitionTableContent.separatorColor }
                            Rectangle { x: parent.width * partitionTableContent.secondSeparator; width: partitionTable.border.width; height: parent.height; color: partitionTableContent.separatorColor }
                            Rectangle { x: parent.width * partitionTableContent.thirdSeparator; width: partitionTable.border.width; height: parent.height; color: partitionTableContent.separatorColor }
                            Rectangle { x: parent.width * partitionTableContent.fourthSeparator; width: partitionTable.border.width; height: parent.height; color: partitionTableContent.separatorColor }
                        }
                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.leftMargin: partitionTable.border.width
                            anchors.rightMargin: partitionTable.border.width
                            height: partitionTable.border.width
                            color: partitionTable.border.color
                        }
                    }

                    Item {
                        id: partitionRowsArea
                        Layout.fillWidth: true
                        Layout.fillHeight: true

                        ListView {
                            id: partitionRows
                            anchors.fill: parent
                            clip: true
                            boundsBehavior: Flickable.StopAtBounds
                            boundsMovement: Flickable.StopAtBounds
                            model: dialog.draft.map((row, draftIndex) => ({
                                draftIndex: draftIndex,
                                device: row.device,
                                mountPoint: row.mountPoint,
                                filesystemLabel: row.filesystemLabel,
                                label: row.label,
                                filesystem: row.filesystem,
                                typeGuid: row.typeGuid,
                                action: row.action,
                                sizeBytes: row.sizeBytes
                            })).filter(row => row.action !== "delete")
                            spacing: Maui.Style.space.tiny
                            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                            delegate: Rectangle {
                                required property int index
                                required property int draftIndex
                                required property string device
                                required property string mountPoint
                                required property string filesystemLabel
                                required property string label
                                required property string filesystem
                                required property string typeGuid
                                required property string action
                                required property var sizeBytes
                                width: partitionRows.width
                                height: Maui.Style.rowHeight
                                radius: Maui.Style.radiusV / 2
                                color: dialog.selectedIndex === draftIndex
                                    ? Qt.rgba(Maui.Theme.textColor.r, Maui.Theme.textColor.g,
                                              Maui.Theme.textColor.b, 0.1) : "transparent"
                                opacity: action === "delete" ? 0.5 : 1
                                border.color: dialog.selectedIndex === draftIndex
                                    ? Maui.Theme.highlightColor : "transparent"
                                border.width: 1
                                TapHandler { onTapped: dialog.selectedIndex = draftIndex }

                                Item {
                                    anchors.fill: parent
                                    anchors.leftMargin: Maui.Style.space.tiny
                                    anchors.rightMargin: Maui.Style.space.tiny
                                    Label {
                                        x: parent.width * partitionTableContent.nameStart + Maui.Style.space.small
                                        width: Math.max(0, parent.width * partitionTableContent.nameWidth - Maui.Style.space.small)
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: dialog.partitionDisplayName(device)
                                        elide: Text.ElideMiddle
                                        font.strikeout: action === "delete"
                                    }
                                    Label {
                                        x: parent.width * partitionTableContent.filesystemStart
                                        width: parent.width * partitionTableContent.filesystemWidth
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: dialog.partitionFilesystem({mountPoint: mountPoint, filesystem: filesystem, typeGuid: typeGuid})
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        x: parent.width * partitionTableContent.labelStart
                                        width: parent.width * partitionTableContent.labelWidth
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: filesystemLabel || label
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        x: parent.width * partitionTableContent.mountPointStart
                                        width: parent.width * partitionTableContent.mountPointWidth
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: dialog.mountPointLabel(mountPoint)
                                        elide: Text.ElideRight
                                    }
                                    Label {
                                        x: parent.width * partitionTableContent.sizeStart + Maui.Style.space.small
                                        width: Math.max(0, parent.width * partitionTableContent.sizeWidth - Maui.Style.space.small * 2)
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: dialog.sizeDisplay(sizeBytes)
                                        elide: Text.ElideRight
                                    }
                                }
                            }
                        }

                        Label {
                            anchors.centerIn: parent
                            visible: partitionRows.count === 0
                            text: qsTr("No partitions are present on this disk.")
                            color: Maui.Theme.textColor
                            opacity: 0.7
                        }
                    }
                }

                Repeater {
                    model: [partitionTableContent.firstSeparator,
                            partitionTableContent.secondSeparator,
                            partitionTableContent.thirdSeparator,
                            partitionTableContent.fourthSeparator]
                    delegate: Rectangle {
                        required property real modelData
                        x: partitionTableContent.x + Maui.Style.space.tiny
                            + (partitionRowsArea.width - Maui.Style.space.tiny * 2) * modelData
                        y: partitionTableContent.y + partitionRowsArea.y
                        width: partitionTable.border.width
                        height: partitionRowsArea.height
                        color: partitionTableContent.separatorColor
                    }
                }
            }
        }

        Maui.FlexSectionItem {
            Layout.fillWidth: true
            Layout.leftMargin: Maui.Style.contentMargins
            Layout.rightMargin: Maui.Style.contentMargins
            visible: !dialog.diskGeometryAvailable || ((dialog.diskInfo.gpt || dialog.newPartitionTableConfirmed)
                && dialog.creationExtents.length === 0)
            flat: false
            iconSource: dialog.diskGeometryAvailable ? "emblem-info" : "emblem-error"
            label1.text: dialog.diskGeometryAvailable ? qsTr("No space available for a new partition")
                : qsTr("Disk information is unavailable")
            label2.text: dialog.diskGeometryAvailable
                ? qsTr("No unallocated region of at least 1 MiB remains in this disk's staged layout.")
                : (dialog.diskInfo.error || qsTr("Could not read the selected disk's capacity and sector size."))
            label2.wrapMode: Text.WordWrap
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Maui.Style.contentMargins
            Layout.rightMargin: Maui.Style.contentMargins
            Layout.topMargin: Maui.Style.space.medium
            Layout.bottomMargin: Maui.Style.units.gridUnit
            Button {
                text: qsTr("New Partition Table")
                enabled: dialog.diskGeometryAvailable
                    && (!dialog.diskInfo.gpt || dialog.draft.some(partition => partition.action !== "delete"))
                onClicked: newTableDialog.open()
            }
            Item { Layout.fillWidth: true }
            Maui.ToolActions {
                display: ToolButton.IconOnly
                checkable: false
                flat: true

                Action {
                    text: qsTr("Create")
                    icon.name: "list-add"
                    enabled: (dialog.diskInfo.gpt || dialog.newPartitionTableConfirmed)
                        && dialog.creationExtents.length > 0
                    onTriggered: {
                        addDialog.refreshExtentOptions()
                        if (addDialog.extentOptions.length > 0)
                            addDialog.open()
                    }
                }
                Action {
                    text: qsTr("Edit")
                    icon.name: "document-edit"
                    enabled: dialog.selectedIndex >= 0
                        && dialog.draft[dialog.selectedIndex].action !== "delete"
                        && (dialog.diskInfo.gpt || dialog.newPartitionTableConfirmed)
                    onTriggered: {
                        dialog.creatingPartition = false
                        editPartitionDialog.open()
                    }
                }
                Action {
                    text: qsTr("Delete")
                    icon.name: "list-remove"
                    enabled: dialog.selectedIndex >= 0
                        && dialog.draft[dialog.selectedIndex].action !== "delete"
                    onTriggered: {
                        const row = dialog.draft[dialog.selectedIndex]
                        if (row.action === "create")
                            dialog.draft = dialog.draft.filter((_, index) => index !== dialog.selectedIndex)
                        else
                            dialog.updateRow(dialog.selectedIndex, {action: "delete", mountPoint: ""})
                        dialog.selectedIndex = -1
                        dialog.logState("Partition removed")
                    }
                }
            }
        }
    }

    function typeLabel(type) {
        const value = String(type).toLowerCase()
        if (value === "c12a7328-f81f-11d2-ba4b-00a0c93ec93b") return qsTr("EFI")
        if (value === "0657fd6d-a4ab-43c4-84e5-0933c84b4f4f") return qsTr("Linux swap")
        if (value === "ca7d7ccb-63ed-4c53-861c-1742536059cc") return qsTr("LUKS")
        if (value === "0fc63daf-8483-4772-8e79-3d69d8477de4" || value === "83") return qsTr("Linux")
        if (value === "ef") return qsTr("EFI")
        return qsTr("Other")
    }

    Maui.InfoDialog {
        id: editPartitionDialog
        Binding {
            target: editPartitionDialog.footer.contentItem
            property: "layoutDirection"
            value: Qt.RightToLeft
        }
        title: dialog.creatingPartition ? qsTr("Create Partition") : qsTr("Edit Partition")
        modal: true
        leftPadding: 0
        rightPadding: 0
        Binding {
            target: editPartitionDialog.contentItem
            property: "rightPadding"
            value: editPartitionDialog.padding + editPartitionDialog.contentItem.effectiveScrollBarWidth
        }
        standardButtons: Dialog.Cancel | Dialog.Apply
        width: parent ? Math.min(implicitWidth, parent.width - leftMargin - rightMargin) : implicitWidth
        height: parent ? Math.min(implicitHeight, parent.height - topMargin - bottomMargin) : implicitHeight
        property string contentValue: "keep"
        property string mountPointValue: ""
        property string sizeText: ""
        property string startText: ""
        property string labelText: ""
        property bool encryptedValue: false
        readonly property real requestedStartSector: Number(startText) * 1048576 / Number(dialog.diskInfo.sectorSize)
        readonly property real requestedSectorCount: contentValue === "keep"
            && Number(sizeText) === Math.floor(Number(dialog.draft[dialog.selectedIndex]?.sectorCount || 0)
                * Number(dialog.diskInfo.sectorSize) / 1048576)
            ? Number(dialog.draft[dialog.selectedIndex]?.sectorCount || 0)
            : Math.floor(Number(sizeText) * 1048576 / Number(dialog.diskInfo.sectorSize))
        readonly property bool validEncryptionPassphrase: installationPlan.encryptionPassphrase.length >= 12
            && installationPlan.encryptionPassphrase.length <= 128
            && !/[\x00-\x1F\x7F]/.test(installationPlan.encryptionPassphrase)
            && installationPlan.encryptionPassphrase === installationPlan.encryptionPassphraseConfirmation
        readonly property bool canApply: Number(sizeText) > 0
            && dialog.partitionPlacementAvailable(dialog.selectedIndex, requestedStartSector, requestedSectorCount)
            && (contentValue !== "format"
                || (mountPointValue.length > 0 && labelText.trim().length > 0))
            && (contentValue !== "format" || !encryptedValue || validEncryptionPassphrase)

        onOpened: {
            if (dialog.selectedIndex < 0 || dialog.selectedIndex >= dialog.draft.length)
                return
            const row = dialog.draft[dialog.selectedIndex]
            standardButton(Dialog.Apply).text = dialog.creatingPartition ? qsTr("Create") : qsTr("Apply")
            standardButton(Dialog.Apply).enabled = Qt.binding(() => editPartitionDialog.canApply)
            contentValue = row.format || row.action === "create" ? "format" : "keep"
            mountPointValue = row.mountPoint || ""
            sizeText = String(Math.floor(Number(row.sectorCount) * Number(dialog.diskInfo.sectorSize) / 1048576))
            startText = String(Number(row.startSector) * Number(dialog.diskInfo.sectorSize) / 1048576)
            labelText = row.mountPoint ? (row.filesystemLabel || "") : (row.label || "")
            encryptedValue = !!row.encrypted
        }
        onApplied: {
            if (!canApply || dialog.selectedIndex < 0 || dialog.selectedIndex >= dialog.draft.length)
                return
            const row = dialog.draft[dialog.selectedIndex]
            const sectorCount = requestedSectorCount
            if (sectorCount < 1)
                return
            const formatPartition = contentValue === "format"
            const startSector = requestedStartSector
            const role = mountPointValue
            const encrypted = formatPartition && !!role && role !== "/boot/efi" && encryptedValue
            const action = row.action === "create" ? "create"
                : (startSector !== Number(row.originalStartSector)
                    || sectorCount !== Number(row.originalSectorCount) ? "resize" : "keep")
            const label = formatPartition ? (labelText || (role ? dialog.defaultLabel(role) : ""))
                : row.originalLabel
            dialog.updateRow(dialog.selectedIndex, {
                mountPoint: role,
                startSector: startSector,
                sectorCount: sectorCount,
                sizeBytes: sectorCount * Number(dialog.diskInfo.sectorSize),
                action: action,
                label: label,
                filesystemLabel: formatPartition ? (role ? label : "")
                    : ((dialog.diskInfo.partitions || []).find(partition =>
                        partition.device === row.device)?.filesystemLabel || ""),
                encrypted: encrypted,
                format: formatPartition && !!role,
                plannedTypeGuid: formatPartition && role ? dialog.typeForRole(role, encrypted) : row.typeGuid
            })
            dialog.creatingPartition = false
            editPartitionDialog.close()
        }

        message: dialog.selectedIndex >= 0 && dialog.selectedIndex < dialog.draft.length
            ? qsTr("%1 • %2").arg(dialog.partitionDisplayName(dialog.draft[dialog.selectedIndex].device))
                .arg(dialog.sizeDisplay(dialog.draft[dialog.selectedIndex].sizeBytes)) : ""

        Maui.SectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            Layout.fillWidth: true
            label1.text: qsTr("Size (MiB)")
            label2.text: qsTr("Space to allocate to this partition.")
            label2.wrapMode: Text.Wrap
        }

        Maui.TextField {
            Layout.fillWidth: true
            text: editPartitionDialog.sizeText
            inputMethodHints: Qt.ImhDigitsOnly
            validator: RegularExpressionValidator { regularExpression: /^[0-9]{1,12}$/ }
            onTextChanged: editPartitionDialog.sizeText = text
            placeholderText: qsTr("MiB")
        }

        Maui.SectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            Layout.fillWidth: true
            label1.text: qsTr("Content")
            label2.text: qsTr("Keep existing data or erase it by formatting.")
            label2.wrapMode: Text.Wrap
        }

        RowLayout {
            Layout.fillWidth: true
            ButtonGroup { id: contentButtonGroup }
            RadioButton {
                text: qsTr("Keep")
                checked: editPartitionDialog.contentValue === "keep"
                ButtonGroup.group: contentButtonGroup
                onToggled: if (checked) editPartitionDialog.contentValue = "keep"
            }
            RadioButton {
                text: qsTr("Format")
                checked: editPartitionDialog.contentValue === "format"
                ButtonGroup.group: contentButtonGroup
                enabled: dialog.diskInfo.gpt || dialog.newPartitionTableConfirmed
                onToggled: if (checked) editPartitionDialog.contentValue = "format"
            }
        }

        Maui.SectionItem {
            flat: true
            Layout.fillWidth: true
            label1.text: qsTr("Start (MiB)")
            label2.text: editPartitionDialog.contentValue === "format"
                ? qsTr("Position from the beginning of the disk. Existing contents will be erased.")
                : qsTr("Position from the beginning of the disk. Changing the start moves existing data; the filesystem and label are preserved.")
            label2.wrapMode: Text.Wrap
        }

        Maui.TextField {
            Layout.fillWidth: true
            text: editPartitionDialog.startText
            inputMethodHints: Qt.ImhFormattedNumbersOnly
            validator: RegularExpressionValidator { regularExpression: /^[0-9]{1,12}(\.[0-9]{1,12})?$/ }
            onTextChanged: editPartitionDialog.startText = text
            placeholderText: qsTr("MiB")
        }

        Maui.FlexSectionItem {
            Layout.fillWidth: true
            visible: !dialog.partitionPlacementAvailable(dialog.selectedIndex,
                editPartitionDialog.requestedStartSector, editPartitionDialog.requestedSectorCount)
            flat: false
            iconSource: "emblem-error"
            label1.text: qsTr("Partition position or size unavailable")
            label2.text: qsTr("Choose a sector-aligned start and size within the disk without overlapping another partition. Delete or shrink adjacent partitions to make room.")
            label2.wrapMode: Text.Wrap
        }

        Maui.SectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            Layout.fillWidth: true
            label1.text: qsTr("File System")
            label2.text: qsTr("Nitrux uses FAT32 for EFI, XFS for root, F2FS for data, and Linuxswap for swap.")
            label2.wrapMode: Text.Wrap
        }

        ComboBox {
            enabled: editPartitionDialog.contentValue === "format"
            Layout.fillWidth: true
            popup.enter: Transition {
                PropertyAction { property: "scale"; value: 1 }
                NumberAnimation {
                    property: "opacity"
                    from: 0
                    to: 1
                    duration: Maui.Style.enableEffects ? Maui.Style.units.shortDuration : 0
                }
            }
            model: ["FAT32", "XFS", "F2FS", "Linuxswap"]
            currentIndex: ["vfat", "xfs", "f2fs", "swap"].indexOf(editPartitionDialog.contentValue === "format"
                ? dialog.filesystemForRole(editPartitionDialog.mountPointValue)
                : (dialog.draft[dialog.selectedIndex]?.originalFilesystem || ""))
            displayText: editPartitionDialog.contentValue === "keep"
                ? (dialog.draft[dialog.selectedIndex]?.originalFilesystem || qsTr("Unknown"))
                : currentIndex < 0 ? qsTr("Choose a file system") : currentText
            onActivated: {
                if (currentIndex === 2 && editPartitionDialog.mountPointValue === "/var/lib") return
                const homeAssigned = dialog.draft.some((row, index) => index !== dialog.selectedIndex
                    && row.action !== "delete" && row.mountPoint === "/home")
                editPartitionDialog.mountPointValue = currentIndex === 2 && homeAssigned
                    ? "/var/lib" : ["/boot/efi", "/", "/home", "swap"][currentIndex]
            }
        }

        Maui.SectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            Layout.fillWidth: true
            label1.text: qsTr("Mount Point")
            label2.text: editPartitionDialog.contentValue === "format"
                ? qsTr("Choosing a mount point also selects its file system.")
                : qsTr("Assign the existing file system without formatting or changing its label.")
            label2.wrapMode: Text.Wrap
        }

        ComboBox {
            Layout.fillWidth: true
            popup.enter: Transition {
                PropertyAction { property: "scale"; value: 1 }
                NumberAnimation {
                    property: "opacity"
                    from: 0
                    to: 1
                    duration: Maui.Style.enableEffects ? Maui.Style.units.shortDuration : 0
                }
            }
            model: [
                qsTr("Not used"),
                qsTr("EFI System Partition (/boot/efi)"),
                qsTr("Root (/)"),
                qsTr("Home (/home)"),
                qsTr("System data (/var/lib)"),
                qsTr("Linux swap")
            ]
            currentIndex: Math.max(0, ["", "/boot/efi", "/", "/home", "/var/lib", "swap"]
                .indexOf(editPartitionDialog.mountPointValue))
            onActivated: editPartitionDialog.mountPointValue =
                ["", "/boot/efi", "/", "/home", "/var/lib", "swap"][currentIndex]
            popup.height: Math.min(popup.implicitHeight, Maui.Style.rowHeight * 7)
            popupScrollBar: true
        }

        Maui.SectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            Layout.fillWidth: true
            label1.text: qsTr("Partition label")
            label2.text: qsTr("Enter a label for this partition.")
            label2.wrapMode: Text.Wrap
        }

        Maui.TextField {
            Layout.fillWidth: true
            enabled: editPartitionDialog.contentValue === "format"
            readOnly: editPartitionDialog.contentValue === "keep"
            text: editPartitionDialog.contentValue === "format" ? editPartitionDialog.labelText
                : ((dialog.diskInfo.partitions || []).find(partition =>
                    partition.device === dialog.draft[dialog.selectedIndex]?.device)?.filesystemLabel || "")
            maximumLength: editPartitionDialog.mountPointValue === "/boot/efi" ? 11 : 36
            validator: RegularExpressionValidator {
                regularExpression: editPartitionDialog.mountPointValue === "/boot/efi"
                    ? /^[A-Za-z0-9_]{1,11}$/ : /^[A-Za-z0-9 _.-]{0,36}$/
            }
            onTextChanged: if (editPartitionDialog.contentValue === "format") editPartitionDialog.labelText = text
        }

        Maui.FlexSectionItem {
            Layout.fillWidth: true
            visible: editPartitionDialog.contentValue === "format"
                && editPartitionDialog.labelText.trim().length === 0
            flat: false
            iconSource: "emblem-error"
            label1.text: qsTr("Partition label required")
            label2.text: qsTr("Enter a label before applying this partition.")
            label2.wrapMode: Text.Wrap
        }

        Maui.SectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            Layout.fillWidth: true
            visible: editPartitionDialog.contentValue === "format"
                && editPartitionDialog.mountPointValue.length > 0
                && editPartitionDialog.mountPointValue !== "/boot/efi"
            label1.text: qsTr("Encrypt")
            label2.text: qsTr("Protect this partition with LUKS2.")
            label2.wrapMode: Text.Wrap
            template.content: Switch {
                checked: editPartitionDialog.encryptedValue
                onToggled: editPartitionDialog.encryptedValue = checked
            }
        }

        Maui.TextField {
            visible: editPartitionDialog.contentValue === "format" && editPartitionDialog.encryptedValue
            Layout.fillWidth: true
            Maui.Controls.title: qsTr("Shared encryption passphrase")
            Maui.Controls.subtitle: qsTr("Used by encrypted partitions.")
            text: installationPlan.encryptionPassphrase
            placeholderText: qsTr("Passphrase")
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData
            onTextChanged: installationPlan.setEncryptionPassphrase(text)
        }

        Maui.TextField {
            visible: editPartitionDialog.contentValue === "format" && editPartitionDialog.encryptedValue
            Layout.fillWidth: true
            Maui.Controls.title: qsTr("Confirm encryption passphrase")
            Maui.Controls.subtitle: qsTr("Enter the same passphrase again.")
            text: installationPlan.encryptionPassphraseConfirmation
            placeholderText: qsTr("Confirm passphrase")
            echoMode: TextInput.Password
            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData
            onTextChanged: installationPlan.setEncryptionPassphraseConfirmation(text)
        }

        Maui.FlexSectionItem {
            Layout.fillWidth: true
            visible: editPartitionDialog.contentValue === "format" && editPartitionDialog.encryptedValue
                && !editPartitionDialog.validEncryptionPassphrase
            flat: false
            iconSource: "emblem-error"
            label1.text: !installationPlan.encryptionPassphrase.length
                && !installationPlan.encryptionPassphraseConfirmation.length
                ? qsTr("Encryption passphrase required") : qsTr("Passphrases do not match")
            label2.text: installationPlan.encryptionPassphrase !== installationPlan.encryptionPassphraseConfirmation
                && (installationPlan.encryptionPassphrase.length
                    || installationPlan.encryptionPassphraseConfirmation.length)
                ? qsTr("Enter the same passphrase in both fields.")
                : installationPlan.encryptionPassphrase.length < 12
                    ? qsTr("Use a passphrase with at least 12 characters.")
                : installationPlan.encryptionPassphrase.length > 128
                    ? qsTr("Use a passphrase with no more than 128 characters.")
                    : /[\x00-\x1F\x7F]/.test(installationPlan.encryptionPassphrase)
                        ? qsTr("The passphrase cannot contain control characters.")
                        : qsTr("The passphrases do not match.")
            label2.wrapMode: Text.Wrap
        }
    }

    Dialog {
        id: newTableDialog
        title: qsTr("Create a new GPT partition table?")
        modal: true
        standardButtons: Dialog.Cancel | Dialog.Yes
        contentItem: Label {
            text: dialog.diskInfo.gpt
                ? qsTr("This removes every existing partition from the staged layout. The changes are applied only when installation starts.")
                : qsTr("Creating a GPT partition table replaces the disk's current partition table. The changes are applied only when installation starts.")
            wrapMode: Text.WordWrap
        }
        onAccepted: {
            if (!dialog.diskInfo.gpt) {
                dialog.draft = []
            } else {
                dialog.draft = dialog.draft.filter(row => row.action !== "create")
                    .map(row => Object.assign({}, row, {action: "delete", mountPoint: "", encrypted: false}))
            }
            dialog.newPartitionTableConfirmed = true
            dialog.selectedIndex = -1
            dialog.logState("New partition table staged")
        }
    }

    Maui.InfoDialog {
        id: addDialog
        Binding {
            target: addDialog.footer.contentItem
            property: "layoutDirection"
            value: Qt.RightToLeft
        }
        title: qsTr("Create Partition")
        modal: true
        leftPadding: 0
        rightPadding: 0
        Binding {
            target: addDialog.contentItem
            property: "rightPadding"
            value: addDialog.padding + addDialog.contentItem.effectiveScrollBarWidth
        }
        standardButtons: Dialog.Cancel | Dialog.Apply
        width: parent ? Math.min(implicitWidth, parent.width - leftMargin - rightMargin) : implicitWidth
        height: parent ? Math.min(implicitHeight, parent.height - topMargin - bottomMargin) : implicitHeight
        property int extentIndex: 0
        property string sizeText: ""
        property var extentOptions: []
        readonly property var selectedExtent: extentIndex >= 0 && extentIndex < extentOptions.length
            ? extentOptions[extentIndex] : null
        readonly property real requestedSectorCount: Math.floor(
            Number(sizeText) * 1048576 / Number(dialog.diskInfo.sectorSize))
        readonly property bool validPartitionSize: selectedExtent !== null
            && requestedSectorCount > 0 && requestedSectorCount <= selectedExtent.sectorCount

        function refreshExtentOptions() {
            extentOptions = dialog.creationExtents.map(extent => ({
                text: qsTr("%1 GiB free • starts at %2 GiB")
                    .arg((extent.sizeBytes / 1073741824).toFixed(2))
                    .arg((extent.startSector * dialog.diskInfo.sectorSize / 1073741824).toFixed(2)),
                startSector: extent.startSector,
                sectorCount: extent.sectorCount
            }))
            extentIndex = 0
        }
        onOpened: {
            standardButton(Dialog.Apply).text = qsTr("Continue")
            standardButton(Dialog.Apply).enabled = Qt.binding(() => addDialog.validPartitionSize)
        }
        Maui.SectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            Layout.fillWidth: true
            label1.text: qsTr("Free space on %1").arg(dialog.targetDevice)
            label2.text: addDialog.extentOptions.length === 1
                ? qsTr("%1 GiB available. Set the size of the new partition below.")
                    .arg((addDialog.extentOptions[0].sectorCount * dialog.diskInfo.sectorSize / 1073741824).toFixed(2))
                : addDialog.extentOptions.length > 1
                    ? qsTr("Choose a free area on this disk for the new partition.")
                    : qsTr("No free space is available for a new partition.")
            label2.wrapMode: Text.Wrap
        }
        ComboBox {
            id: freeSpaceSelector
            Layout.fillWidth: true
            visible: addDialog.extentOptions.length > 1
            model: addDialog.extentOptions.map(extent => extent.text)
            currentIndex: addDialog.extentIndex
            onActivated: function(index) { addDialog.extentIndex = index }
            delegate: MenuItem {
                width: ListView.view ? ListView.view.width : freeSpaceSelector.width
                implicitHeight: Math.max(Maui.Style.rowHeight,
                    implicitContentHeight + topPadding + bottomPadding)
                text: modelData
                highlighted: freeSpaceSelector.highlightedIndex === index
            }
            popup.height: Math.min(Math.max(popup.contentItem.contentHeight, Maui.Style.rowHeight)
                + popup.topPadding + popup.bottomPadding, Maui.Style.rowHeight * 6)
            popupScrollBar: true
        }
        Maui.SectionItem {
            flat: true
            leftPadding: 0
            rightPadding: 0
            Layout.fillWidth: true
            label1.text: qsTr("Size (MiB)")
            label2.text: addDialog.selectedExtent
                ? qsTr("Use up to %1 MiB (%2 GiB). Space left over can be used for another partition.")
                    .arg(Math.floor(addDialog.selectedExtent.sectorCount * dialog.diskInfo.sectorSize / 1048576))
                    .arg((addDialog.selectedExtent.sectorCount * dialog.diskInfo.sectorSize / 1073741824).toFixed(2))
                : qsTr("No free space is available for a new partition.")
            label2.wrapMode: Text.Wrap
        }
        Maui.TextField {
            Layout.fillWidth: true
            inputMethodHints: Qt.ImhDigitsOnly
            validator: RegularExpressionValidator { regularExpression: /^[0-9]{1,12}$/ }
            text: addDialog.sizeText
            onTextChanged: addDialog.sizeText = text
        }
        onApplied: {
            const extent = selectedExtent
            if (validPartitionSize) {
                dialog.addPartition(extent.startSector, requestedSectorCount)
                dialog.creatingPartition = true
                addDialog.close()
                Qt.callLater(() => editPartitionDialog.open())
            }
        }
    }
}
