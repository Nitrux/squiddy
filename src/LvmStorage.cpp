// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#include "LvmStorage.h"
#include "SystemDiscovery.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QMap>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <limits>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

namespace {

QVariant decodeValue(QVariant value)
{
    if (value.metaType() == QMetaType::fromType<QDBusArgument>()) {
        const auto argument = value.value<QDBusArgument>();
        if (argument.currentSignature() == QStringLiteral("a{sv}"))
            value = qdbus_cast<QVariantMap>(argument);
        else if (argument.currentSignature() == QStringLiteral("av"))
            value = qdbus_cast<QVariantList>(argument);
    }
    if (value.typeId() == QMetaType::QVariantMap) {
        auto map = value.toMap();
        for (auto& item : map) item = decodeValue(item);
        return map;
    }
    if (value.typeId() == QMetaType::QVariantList) {
        auto list = value.toList();
        for (auto& item : list) item = decodeValue(item);
        return list;
    }
    return value;
}

QString textFile(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).trimmed() : QString();
}

bool report(const QString& command, const QString& fields, QByteArray* output, QString* error)
{
    const QString executable = QStandardPaths::findExecutable(QStringLiteral("lvm"));
    if (executable.isEmpty()) {
        *error = QObject::tr("LVM2 is required to inspect logical volumes.");
        return false;
    }
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    process.setProcessEnvironment(environment);
    process.start(executable, {command, QStringLiteral("--reportformat"), QStringLiteral("json"),
        QStringLiteral("--binary"), QStringLiteral("--units"), QStringLiteral("b"), QStringLiteral("--nosuffix"),
        QStringLiteral("--options"), fields});
    if (!process.waitForStarted() || !process.waitForFinished(10000)) {
        process.kill();
        process.waitForFinished();
        *error = QObject::tr("LVM2 discovery could not complete.");
        return false;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        *error = QObject::tr("LVM2 discovery failed: %1")
            .arg(QString::fromLocal8Bit(process.readAllStandardError()).trimmed());
        return false;
    }
    *output = process.readAllStandardOutput();
    return true;
}

QJsonArray rows(const QByteArray& json, const QString& key, QString* error)
{
    QJsonParseError parseError;
    const auto document = QJsonDocument::fromJson(json, &parseError);
    const auto reports = document.object().value(QStringLiteral("report"));
    if (parseError.error != QJsonParseError::NoError || !reports.isArray()) {
        *error = QObject::tr("LVM2 returned an invalid JSON report.");
        return {};
    }
    QJsonArray result;
    bool found = false;
    for (const auto& entry : reports.toArray()) {
        const auto values = entry.toObject().value(key);
        if (values.isUndefined()) continue;
        if (!values.isArray()) {
            *error = QObject::tr("LVM2 returned invalid report rows.");
            return {};
        }
        found = true;
        for (const auto& value : values.toArray()) result.append(value);
    }
    if (!found) *error = QObject::tr("LVM2 returned an incomplete report.");
    return result;
}

QString field(const QJsonObject& object, const char* name)
{
    return object.value(QLatin1String(name)).toString().trimmed();
}

bool validUuid(const QString& uuid)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9]{6}(?:-[A-Za-z0-9]{4}){5}-[A-Za-z0-9]{6}$"));
    return pattern.match(uuid).hasMatch();
}

bool validName(const QString& name)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9+_.][A-Za-z0-9+_.-]{0,126}$"));
    return pattern.match(name).hasMatch() && name != QStringLiteral(".") && name != QStringLiteral("..");
}

quint64 bytes(const QString& value, bool* ok)
{
    static const QRegularExpression pattern(QStringLiteral("^[0-9]+(?:\\.0+)?$"));
    if (!pattern.match(value).hasMatch()) {
        *ok = false;
        return 0;
    }
    return value.section(QLatin1Char('.'), 0, 0).toULongLong(ok);
}

} // namespace

QVariantList LvmStorage::parseReports(const QByteArray& logicalVolumes, const QByteArray& volumeGroups,
                                     const QByteArray& physicalVolumes, QString* error)
{
    error->clear();
    const auto lvs = rows(logicalVolumes, QStringLiteral("lv"), error);
    if (!error->isEmpty()) return {};
    const auto vgs = rows(volumeGroups, QStringLiteral("vg"), error);
    if (!error->isEmpty()) return {};
    const auto pvs = rows(physicalVolumes, QStringLiteral("pv"), error);
    if (!error->isEmpty()) return {};
    QMap<QString, QJsonObject> groups;
    QSet<QString> names;
    for (const auto& value : vgs) {
        const auto group = value.toObject();
        const QString uuid = field(group, "vg_uuid");
        const QString name = field(group, "vg_name");
        if (!validUuid(uuid) || !validName(name) || groups.contains(uuid) || names.contains(name)) {
            *error = QObject::tr("LVM2 returned ambiguous or invalid volume-group identities.");
            return {};
        }
        groups.insert(uuid, group);
        names.insert(name);
    }
    QMap<QString, QVariantList> devices;
    QSet<QString> pvUuids;
    for (const auto& value : pvs) {
        const auto pv = value.toObject();
        const QString group = field(pv, "vg_uuid");
        if (group.isEmpty()) continue;
        const QString uuid = field(pv, "pv_uuid");
        const QString device = field(pv, "pv_name");
        bool sizeOk = false;
        const quint64 size = bytes(field(pv, "pv_size"), &sizeOk);
        if (!groups.contains(group) || !validUuid(uuid) || pvUuids.contains(uuid)
            || !device.startsWith(QStringLiteral("/dev/")) || !sizeOk || !size) {
            *error = QObject::tr("LVM2 returned incomplete or duplicate physical-volume identities.");
            return {};
        }
        pvUuids.insert(uuid);
        devices[group].append(QVariantMap{{QStringLiteral("device"), device},
            {QStringLiteral("uuid"), uuid}, {QStringLiteral("sizeBytes"), QVariant::fromValue<qulonglong>(size)}});
    }
    for (auto& list : devices) {
        std::sort(list.begin(), list.end(), [](const QVariant& a, const QVariant& b) {
            return a.toMap().value(QStringLiteral("uuid")).toString()
                < b.toMap().value(QStringLiteral("uuid")).toString();
        });
    }
    QVariantList volumes;
    QSet<QString> lvUuids;
    QSet<QString> paths;
    for (const auto& value : lvs) {
        const auto lv = value.toObject();
        const QString uuid = field(lv, "lv_uuid");
        const QString groupUuid = field(lv, "vg_uuid");
        const QString groupName = field(lv, "vg_name");
        const QString name = field(lv, "lv_name");
        const QString device = QStringLiteral("/dev/%1/%2").arg(groupName, name);
        const auto group = groups.value(groupUuid);
        bool sizeOk = false;
        const quint64 size = bytes(field(lv, "lv_size"), &sizeOk);
        if (!validUuid(uuid) || lvUuids.contains(uuid) || paths.contains(device)
            || !groups.contains(groupUuid) || groupName != field(group, "vg_name")
            || !validName(name) || field(lv, "lv_path") != device || !sizeOk || !size) {
            *error = QObject::tr("LVM2 returned ambiguous or invalid logical-volume identities.");
            return {};
        }
        lvUuids.insert(uuid);
        paths.insert(device);
        const QString attributes = field(lv, "lv_attr");
        const QString layout = field(lv, "lv_layout");
        const QString groupAttributes = field(group, "vg_attr");
        bool countOk = false;
        const uint physicalVolumeCount = field(group, "pv_count").toUInt(&countOk);
        QString reason;
        if (attributes.size() != 10 || attributes.at(0) != QLatin1Char('-')
            || attributes.at(1) != QLatin1Char('w') || attributes.at(8) != QLatin1Char('-')
            || (attributes.at(4) != QLatin1Char('-') && attributes.at(4) != QLatin1Char('a'))
            || attributes.at(9) == QLatin1Char('k')
            || (layout != QStringLiteral("linear") && layout != QStringLiteral("striped"))
            || !field(lv, "origin").isEmpty() || !field(lv, "pool_lv").isEmpty())
            reason = QObject::tr("Only writable, ordinary linear or striped logical volumes are supported.");
        if (groupAttributes.size() != 6 || groupAttributes.at(0) != QLatin1Char('w')
            || groupAttributes.at(2) == QLatin1Char('x') || groupAttributes.at(3) == QLatin1Char('p')
            || groupAttributes.at(5) != QLatin1Char('-')
            || field(group, "vg_missing_pv_count") != QStringLiteral("0") || !countOk || !physicalVolumeCount
            || physicalVolumeCount != static_cast<uint>(devices.value(groupUuid).size()))
            reason = QObject::tr("The volume group must be complete, local, and writable.");
        if (reason.isEmpty() && (field(lv, "lv_autoactivation") != QStringLiteral("1")
            || field(group, "vg_autoactivation") != QStringLiteral("1")))
            reason = QObject::tr("The logical volume and its volume group must allow automatic activation at boot.");
        volumes.append(QVariantMap{{QStringLiteral("device"), device}, {QStringLiteral("lvUuid"), uuid},
            {QStringLiteral("vgUuid"), groupUuid}, {QStringLiteral("vgName"), groupName},
            {QStringLiteral("lvName"), name}, {QStringLiteral("sizeBytes"), QVariant::fromValue<qulonglong>(size)},
            {QStringLiteral("layout"), layout}, {QStringLiteral("physicalVolumes"), devices.value(groupUuid)},
            {QStringLiteral("reason"), reason}});
    }
    std::sort(volumes.begin(), volumes.end(), [](const QVariant& a, const QVariant& b) {
        return a.toMap().value(QStringLiteral("device")).toString() < b.toMap().value(QStringLiteral("device")).toString();
    });
    return volumes;
}

bool LvmStorage::unusedBlockDevice(const QString& device, QString* error)
{
    struct stat status {};
    const auto encoded = QFile::encodeName(device);
    if (::stat(encoded.constData(), &status) != 0 || !S_ISBLK(status.st_mode)) {
        *error = QObject::tr("%1 is not an available block device.").arg(device);
        return false;
    }
    // The helper also asks the kernel about use outside its mount namespace.
    // Unprivileged discovery cannot open raw devices, so this check is repeated
    // with privileges before installation writes to a selected device.
    if (::geteuid() == 0) {
        const int descriptor = ::open(encoded.constData(), O_RDONLY | O_EXCL | O_CLOEXEC);
        if (descriptor < 0) {
            *error = QObject::tr("%1 cannot be opened exclusively; it may be in use.").arg(device);
            return false;
        }
        ::close(descriptor);
    }
    const QString number = QStringLiteral("%1:%2").arg(major(status.st_rdev)).arg(minor(status.st_rdev));
    const QString sysfs = QFileInfo(QStringLiteral("/sys/dev/block/") + number).canonicalFilePath();
    if (sysfs.isEmpty() || textFile(sysfs + QStringLiteral("/ro")) != QStringLiteral("0")
        || !QDir(sysfs + QStringLiteral("/holders")).entryList(QDir::Dirs | QDir::System | QDir::NoDotAndDotDot).isEmpty()) {
        *error = QObject::tr("%1 is read-only or held by another block device.").arg(device);
        return false;
    }
    QFile mounts(QStringLiteral("/proc/self/mountinfo"));
    QFile swaps(QStringLiteral("/proc/swaps"));
    if (!mounts.open(QIODevice::ReadOnly) || !swaps.open(QIODevice::ReadOnly)) {
        *error = QObject::tr("Could not verify mounted filesystems and active swap.");
        return false;
    }
    for (const auto& line : QString::fromUtf8(mounts.readAll()).split(QLatin1Char('\n'))) {
        const auto fields = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (fields.size() > 2 && fields.at(2) == number) {
            *error = QObject::tr("%1 is mounted. Unmount it before installation.").arg(device);
            return false;
        }
    }
    for (const auto& line : QString::fromUtf8(swaps.readAll()).split(QLatin1Char('\n')).mid(1)) {
        const auto fields = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (fields.isEmpty() || (fields.size() > 1 && fields.at(1) == QStringLiteral("file"))) continue;
        struct stat swap {};
        if (::stat(QFile::encodeName(fields.first()).constData(), &swap) != 0) {
            *error = QObject::tr("Could not identify an active swap device.");
            return false;
        }
        if (S_ISBLK(swap.st_mode) && swap.st_rdev == status.st_rdev) {
            *error = QObject::tr("%1 is active swap. Disable it before installation.").arg(device);
            return false;
        }
    }
    return true;
}

QString LvmStorage::unlockedLuksPhysicalVolumePartition(const QString& device)
{
    const QString canonical = QFileInfo(device).canonicalFilePath();
    const QString name = QFileInfo(canonical).fileName();
    if (canonical.isEmpty() || !name.startsWith(QStringLiteral("dm-"))) return {};
    const QString sysfs = QStringLiteral("/sys/class/block/%1").arg(name);
    if (!textFile(sysfs + QStringLiteral("/dm/uuid")).startsWith(QStringLiteral("CRYPT-LUKS2-"))) return {};
    const QStringList backingDevices = QDir(sysfs + QStringLiteral("/slaves"))
        .entryList(QDir::Dirs | QDir::System | QDir::NoDotAndDotDot);
    if (backingDevices.size() != 1) return {};
    const QString backing = backingDevices.constFirst();
    const QString backingSysfs = QStringLiteral("/sys/class/block/%1").arg(backing);
    struct stat status {};
    const QString partition = QStringLiteral("/dev/") + backing;
    if (!QFileInfo::exists(backingSysfs + QStringLiteral("/partition"))
        || textFile(backingSysfs + QStringLiteral("/ro")) != QStringLiteral("0")
        || ::stat(QFile::encodeName(partition).constData(), &status) != 0 || !S_ISBLK(status.st_mode))
        return {};
    return QFileInfo(partition).canonicalFilePath();
}

bool LvmStorage::validateVolume(const QVariantMap& volume, bool requireActive, QString* error,
                                bool allowEncryptedPhysicalVolume)
{
    if (!volume.value(QStringLiteral("reason")).toString().isEmpty()) {
        *error = volume.value(QStringLiteral("reason")).toString();
        return false;
    }
    if (!validUuid(volume.value(QStringLiteral("lvUuid")).toString())
        || !validUuid(volume.value(QStringLiteral("vgUuid")).toString())
        || volume.value(QStringLiteral("physicalVolumes")).toList().isEmpty()) {
        *error = QObject::tr("The logical-volume identity or backing devices are unavailable.");
        return false;
    }
    for (const auto& value : volume.value(QStringLiteral("physicalVolumes")).toList()) {
        const QString device = value.toMap().value(QStringLiteral("device")).toString();
        const QString canonical = QFileInfo(device).canonicalFilePath();
        const QString name = QFileInfo(canonical).fileName();
        struct stat status {};
        const QString sysfs = QStringLiteral("/sys/class/block/%1").arg(name);
        const bool acceptedEncryptedMapper = allowEncryptedPhysicalVolume
            && !unlockedLuksPhysicalVolumePartition(device).isEmpty();
        if (canonical.isEmpty() || ::stat(QFile::encodeName(canonical).constData(), &status) != 0
            || !S_ISBLK(status.st_mode)
            || (name.startsWith(QStringLiteral("dm-")) && !acceptedEncryptedMapper)
            || name.startsWith(QStringLiteral("md")) || name.startsWith(QStringLiteral("loop"))
            || textFile(sysfs + QStringLiteral("/ro")) != QStringLiteral("0")) {
            *error = QObject::tr("All physical volumes must be present on writable disks or partitions; encrypted volumes must be unlocked LUKS2 mappings on one partition.");
            return false;
        }
    }
    QString uuid = volume.value(QStringLiteral("vgUuid")).toString() + volume.value(QStringLiteral("lvUuid")).toString();
    uuid.remove(QLatin1Char('-'));
    const QString expected = QStringLiteral("LVM-") + uuid;
    QString activeDevice;
    const auto entries = QDir(QStringLiteral("/sys/class/block")).entryList(
        {QStringLiteral("dm-*")}, QDir::Dirs | QDir::System | QDir::NoDotAndDotDot);
    for (const auto& name : entries) {
        if (textFile(QStringLiteral("/sys/class/block/%1/dm/uuid").arg(name)) == expected) {
            activeDevice = QStringLiteral("/dev/") + name;
            break;
        }
    }
    const QString device = volume.value(QStringLiteral("device")).toString();
    if (activeDevice.isEmpty() && !requireActive && !QFileInfo::exists(device)) return true;
    if (activeDevice.isEmpty() || QFileInfo(device).canonicalFilePath() != activeDevice) {
        *error = QObject::tr("The active device for %1 does not match its LVM identity.").arg(device);
        return false;
    }
    bool sizeOk = false;
    const quint64 sectors = textFile(QStringLiteral("/sys/class/block/%1/size")
        .arg(QFileInfo(activeDevice).fileName())).toULongLong(&sizeOk);
    if (!sizeOk || sectors > std::numeric_limits<quint64>::max() / 512
        || sectors * 512 != volume.value(QStringLiteral("sizeBytes")).toULongLong()) {
        *error = QObject::tr("The active logical-volume size differs from its LVM metadata.");
        return false;
    }
    return unusedBlockDevice(device, error);
}

QVariantMap LvmStorage::discover()
{
    if (::geteuid() != 0) {
        auto request = QDBusMessage::createMethodCall(QStringLiteral("org.nitrux.Squiddy"),
            QStringLiteral("/org/nitrux/Squiddy"), QStringLiteral("org.nitrux.Squiddy1"), QStringLiteral("InspectLvm"));
        const QDBusReply<QVariantMap> reply = QDBusConnection::systemBus().call(request);
        if (reply.isValid()) return decodeValue(reply.value()).toMap();
        return {{QStringLiteral("error"), QObject::tr("Could not inspect LVM storage: %1").arg(reply.error().message())}};
    }
    QByteArray lvs, vgs, pvs;
    QString error;
    if (!report(QStringLiteral("lvs"), QStringLiteral("lv_name,lv_uuid,lv_path,lv_size,lv_attr,lv_layout,lv_autoactivation,vg_name,vg_uuid,origin,pool_lv"), &lvs, &error)
        || !report(QStringLiteral("vgs"), QStringLiteral("vg_name,vg_uuid,vg_attr,vg_missing_pv_count,vg_autoactivation,pv_count"), &vgs, &error)
        || !report(QStringLiteral("pvs"), QStringLiteral("pv_name,pv_uuid,pv_size,vg_uuid"), &pvs, &error))
        return {{QStringLiteral("error"), error}};
    QVariantList volumes = parseReports(lvs, vgs, pvs, &error);
    if (!error.isEmpty()) return {{QStringLiteral("error"), error}};
    for (auto& value : volumes) {
        auto volume = value.toMap();
        QString reason;
        if (!validateVolume(volume, false, &reason, true)) volume.insert(QStringLiteral("reason"), reason);
        bool encrypted = false;
        for (const auto& physicalVolume : volume.value(QStringLiteral("physicalVolumes")).toList())
            encrypted = encrypted || !unlockedLuksPhysicalVolumePartition(
                physicalVolume.toMap().value(QStringLiteral("device")).toString()).isEmpty();
        volume.insert(QStringLiteral("encrypted"), encrypted);
        value = volume;
    }
    QVariantList disks;
    const auto entries = QDir(QStringLiteral("/sys/class/block")).entryList(QDir::Dirs | QDir::System | QDir::NoDotAndDotDot);
    for (const auto& name : entries) {
        const QString device = QStringLiteral("/dev/") + name;
        if (!SystemDiscovery::isSuitableLvmBootDisk(device)) continue;
        const auto disk = SystemDiscovery::inspectTargetDisk(device, {}, true);
        if (disk.value(QStringLiteral("gpt")).toBool()) disks.append(disk);
    }
    QStringList groupNames;
    const auto reports = QJsonDocument::fromJson(vgs).object().value(QStringLiteral("report")).toArray();
    for (const auto& reportValue : reports) {
        for (const auto& value : reportValue.toObject().value(QStringLiteral("vg")).toArray())
            groupNames.append(field(value.toObject(), "vg_name"));
    }
    return {{QStringLiteral("volumes"), volumes}, {QStringLiteral("bootDisks"), disks},
            {QStringLiteral("volumeGroups"), groupNames}};
}
