// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#include "InstallerHelper.h"

#include "../InstallationPlan.h"
#include "../InstallerTranslations.h"
#include "../SystemDiscovery.h"
#include "../LvmStorage.h"
#include "InstallationExecutor.h"
#include "LogFile.h"
#include "../InstallerLogPaths.h"

#include <QDBusArgument>
#include <QDBusError>
#include <QDBusInterface>
#include <QDBusConnectionInterface>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QFileInfo>
#include <QMetaType>
#include <QPointer>
#include <QProcess>
#include <QRunnable>
#include <QRegularExpression>
#include <QThreadPool>
#include <QVariantList>
#include <QVariantMap>
#include <QUuid>

#include <polkit/polkit.h>

#include <utility>
#include <pwd.h>

#include <sys/stat.h>

namespace {

constexpr char actionId[] = "org.nitrux.squiddy.install";

bool appendInstallerLog(const QByteArray& line)
{
    const QString installerLogPath = SquiddyLog::path();
    const QFileInfo logInfo(installerLogPath);
    if (!QDir().mkpath(logInfo.absolutePath()))
        return false;

    QFile log(installerLogPath);
    if (!log.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        return false;
    if (!logInfo.exists())
        log.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner
                           | QFileDevice::ReadGroup);
    return log.write(line) == line.size() && log.flush();
}

void saveInstallationState(const QString& state)
{
    QDir().mkpath(SquiddyLog::directory());
    QSaveFile file(SquiddyLog::directory() + QStringLiteral("/installation-state"));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(state.toUtf8());
        file.commit();
    }
}

bool hasType(const QVariantMap& map, const QString& key, QMetaType::Type type)
{
    return map.contains(key) && map.value(key).metaType().id() == type;
}

bool readString(const QVariantMap& map, const QString& key, QString* value)
{
    if (!hasType(map, key, QMetaType::QString))
        return false;
    *value = map.value(key).toString();
    return !value->isEmpty() && !value->contains(QRegularExpression(QStringLiteral("[\\x00-\\x1F\\x7F]")));
}

bool readBool(const QVariantMap& map, const QString& key, bool* value)
{
    if (!hasType(map, key, QMetaType::Bool))
        return false;
    *value = map.value(key).toBool();
    return true;
}

bool readInt(const QVariantMap& map, const QString& key, int* value)
{
    if (!hasType(map, key, QMetaType::Int))
        return false;
    *value = map.value(key).toInt();
    return true;
}

bool isWholeBlockDevice(const QString& devicePath)
{
    const QFileInfo deviceInfo(devicePath);
    const QString canonicalPath = deviceInfo.canonicalFilePath();
    if (canonicalPath.isEmpty() || !canonicalPath.startsWith(QStringLiteral("/dev/")))
        return false;

    const QByteArray pathBytes = canonicalPath.toLocal8Bit();
    struct stat deviceStatus {};
    if (::stat(pathBytes.constData(), &deviceStatus) != 0 || !S_ISBLK(deviceStatus.st_mode))
        return false;

    const QString sysfsPath = QStringLiteral("/sys/class/block/%1/partition")
        .arg(QFileInfo(canonicalPath).fileName());
    return !QFileInfo::exists(sysfsPath);
}

QVariant decodePlanValue(QVariant value)
{
    if (value.metaType() == QMetaType::fromType<QDBusArgument>()) {
        const auto argument = value.value<QDBusArgument>();
        const QString signature = argument.currentSignature();
        if (signature == QStringLiteral("a{sv}"))
            value = qdbus_cast<QVariantMap>(argument);
        else if (signature == QStringLiteral("av"))
            value = qdbus_cast<QVariantList>(argument);
        else
            return value;
    }

    if (value.typeId() == QMetaType::QVariantMap) {
        auto map = value.toMap();
        for (auto it = map.begin(); it != map.end(); ++it)
            it.value() = decodePlanValue(it.value());
        return map;
    }
    if (value.typeId() == QMetaType::QVariantList) {
        auto list = value.toList();
        for (auto& item : list)
            item = decodePlanValue(item);
        return list;
    }
    return value;
}

QString validatePayload(const QVariantMap& payload, InstallationPlan* outputPlan)
{
    static const QStringList requiredKeys = {
        QStringLiteral("debugOnly"), QStringLiteral("uefiEnvironmentDetected"),
        QStringLiteral("requiresUefi"), QStringLiteral("requiresGpt"),
        QStringLiteral("imagePath"), QStringLiteral("imageFormat"),
        QStringLiteral("language"), QStringLiteral("locale"), QStringLiteral("timeZone"),
        QStringLiteral("keyboardLayout"), QStringLiteral("keyboardVariant"),
        QStringLiteral("keyboardModel"), QStringLiteral("keyboardOptions"),
        QStringLiteral("fullName"), QStringLiteral("username"), QStringLiteral("hostname"),
        QStringLiteral("userPassword"), QStringLiteral("passwordConfirmation"),
        QStringLiteral("encryptionPassphrase"), QStringLiteral("encryptionPassphraseConfirmation"),
        QStringLiteral("acknowledgeDiskErasure"),
        QStringLiteral("userShell"), QStringLiteral("userGroups"),
        QStringLiteral("automaticLogin"), QStringLiteral("allowWeakPassword"),
        QStringLiteral("targetDevice"), QStringLiteral("manualAssignments"),
        QStringLiteral("manualPartitionLayout"),
        QStringLiteral("partitionLabels"), QStringLiteral("partitionSizesMiB"),
        QStringLiteral("sharedSpaceMiB"), QStringLiteral("sharedSpaceStartSector"),
        QStringLiteral("sharedResizeDevice"),
        QStringLiteral("partitioningMode"),
        QStringLiteral("swapChoice"), QStringLiteral("encryptSwap"), QStringLiteral("encryptLvm"), QStringLiteral("partitions"),
        QStringLiteral("efiMountPoint"), QStringLiteral("efiRecommendedSizeMiB"),
        QStringLiteral("storageLayout"), QStringLiteral("targetDiskBytes"),
        QStringLiteral("logicalBlockSize")
    };
    if (payload.size() != requiredKeys.size())
        return QObject::tr("The plan contains missing or unexpected fields.");
    for (const QString& key : requiredKeys) {
        if (!payload.contains(key))
            return QObject::tr("The plan contains missing or unexpected fields.");
    }

    bool debugOnly = false;
    bool uefiDetected = false;
    bool requiresUefi = false;
    bool requiresGpt = false;
    if (!readBool(payload, QStringLiteral("debugOnly"), &debugOnly)
        || !readBool(payload, QStringLiteral("uefiEnvironmentDetected"), &uefiDetected)
        || !readBool(payload, QStringLiteral("requiresUefi"), &requiresUefi)
        || !readBool(payload, QStringLiteral("requiresGpt"), &requiresGpt))
        return QObject::tr("The plan has invalid firmware flags.");
    if (debugOnly)
        return QObject::tr("Debug-only plans cannot be sent to the privileged helper.");
    if (!uefiDetected || !requiresUefi || !requiresGpt || !QFileInfo(QStringLiteral("/sys/firmware/efi")).isDir())
        return QObject::tr("This helper requires a verified UEFI environment and GPT plan.");

    QString imagePath;
    QString imageFormat;
    if (!readString(payload, QStringLiteral("imagePath"), &imagePath)
        || !readString(payload, QStringLiteral("imageFormat"), &imageFormat)
        || (imageFormat != QStringLiteral("DwarFS") && imageFormat != QStringLiteral("SquashFS")))
        return QObject::tr("The image source is invalid or unsupported.");
    const QFileInfo imageInfo(imagePath);
    if (!imageInfo.isFile() || !imageInfo.isReadable())
        return QObject::tr("The installation image is not a readable file.");

    QString language;
    QString locale;
    QString timeZone;
    QString keyboardLayout;
    QString keyboardVariant;
    QString keyboardModel;
    QString keyboardOptions;
    QString fullName;
    QString username;
    QString hostname;
    QString targetDevice;
    QString partitioningMode;
    QString swapChoice;
    QString userShell;
    QString efiMountPoint;
    if (!readString(payload, QStringLiteral("language"), &language)
        || !readString(payload, QStringLiteral("locale"), &locale)
        || !readString(payload, QStringLiteral("timeZone"), &timeZone)
        || !readString(payload, QStringLiteral("keyboardLayout"), &keyboardLayout)
        || !hasType(payload, QStringLiteral("keyboardVariant"), QMetaType::QString)
        || !hasType(payload, QStringLiteral("keyboardModel"), QMetaType::QString)
        || !hasType(payload, QStringLiteral("keyboardOptions"), QMetaType::QString)
        || !readString(payload, QStringLiteral("fullName"), &fullName)
        || !readString(payload, QStringLiteral("username"), &username)
        || !readString(payload, QStringLiteral("hostname"), &hostname)
        || !readString(payload, QStringLiteral("targetDevice"), &targetDevice)
        || !readString(payload, QStringLiteral("partitioningMode"), &partitioningMode)
        || !readString(payload, QStringLiteral("swapChoice"), &swapChoice)
        || !readString(payload, QStringLiteral("userShell"), &userShell)
        || !readString(payload, QStringLiteral("efiMountPoint"), &efiMountPoint))
        return QObject::tr("The plan contains invalid or empty configuration values.");

    static const QRegularExpression localePattern(QStringLiteral("^[A-Za-z0-9_@.+-]{1,128}$"));
    static const QRegularExpression timeZonePattern(QStringLiteral("^(UTC|[A-Za-z0-9_+-]+(/[A-Za-z0-9_+.-]+)+)$"));
    if (!localePattern.match(locale).hasMatch() || !timeZonePattern.match(timeZone).hasMatch())
        return QObject::tr("The locale or time zone identifier is invalid.");
    static const QRegularExpression xkbValuePattern(QStringLiteral("^[A-Za-z0-9_,:+-]{0,128}$"));
    if (!xkbValuePattern.match(payload.value(QStringLiteral("keyboardVariant")).toString()).hasMatch()
        || !xkbValuePattern.match(payload.value(QStringLiteral("keyboardModel")).toString()).hasMatch()
        || !xkbValuePattern.match(payload.value(QStringLiteral("keyboardOptions")).toString()).hasMatch())
        return QObject::tr("Keyboard settings contain unsupported characters.");

    const SystemDiscoveryResults discovered = SystemDiscovery::discover();
    if (!discovered.uefiEnvironmentDetected
        || discovered.imagePath != imagePath
        || discovered.imageFormat != imageFormat
        || !discovered.languages.contains(language)
        || !discovered.locales.contains(locale)
        || !discovered.timeZones.contains(timeZone)
        || !discovered.keyboardLayouts.contains(keyboardLayout)
        || (partitioningMode != QStringLiteral("lvm") && !discovered.targetDisks.contains(targetDevice)))
        return QObject::tr("The plan no longer matches the live system discovery results.");

    if (partitioningMode != QStringLiteral("automated")
        && partitioningMode != QStringLiteral("share")
        && partitioningMode != QStringLiteral("manual")
        && partitioningMode != QStringLiteral("lvm")
        && partitioningMode != QStringLiteral("lvm-automated"))
        return QObject::tr("The partitioning mode is invalid.");
    if (!hasType(payload, QStringLiteral("manualAssignments"), QMetaType::QVariantMap)
        || !hasType(payload, QStringLiteral("manualPartitionLayout"), QMetaType::QVariantList)
        || !hasType(payload, QStringLiteral("partitionLabels"), QMetaType::QVariantMap)
        || !hasType(payload, QStringLiteral("partitionSizesMiB"), QMetaType::QVariantMap)
        || !hasType(payload, QStringLiteral("sharedSpaceMiB"), QMetaType::ULongLong)
        || !hasType(payload, QStringLiteral("sharedSpaceStartSector"), QMetaType::ULongLong)
        || !hasType(payload, QStringLiteral("sharedResizeDevice"), QMetaType::QString))
        return QObject::tr("The storage selections are malformed.");
    const QVariantMap assignments = payload.value(QStringLiteral("manualAssignments")).toMap();
    const QVariantList manualLayout = payload.value(QStringLiteral("manualPartitionLayout")).toList();
    const QVariantMap labels = payload.value(QStringLiteral("partitionLabels")).toMap();
    const QVariantMap sizes = payload.value(QStringLiteral("partitionSizesMiB")).toMap();
    const quint64 sharedSpaceMiB = payload.value(QStringLiteral("sharedSpaceMiB")).toULongLong();
    const quint64 sharedSpaceStartSector = payload.value(QStringLiteral("sharedSpaceStartSector")).toULongLong();
    const QString sharedResizeDevice = payload.value(QStringLiteral("sharedResizeDevice")).toString();
    static const QStringList roles = {QStringLiteral("/boot/efi"), QStringLiteral("/"),
        QStringLiteral("/home"), QStringLiteral("/var/lib"), QStringLiteral("swap")};
    if (labels.size() != roles.size())
        return QObject::tr("The partition labels are malformed.");
    for (const QString& role : roles) {
        if (!labels.contains(role) || labels.value(role).metaType().id() != QMetaType::QString)
            return QObject::tr("The partition labels are malformed.");
    }
    for (auto it = assignments.cbegin(); it != assignments.cend(); ++it) {
        if (it.value().metaType().id() != QMetaType::QString || !roles.contains(it.value().toString()))
            return QObject::tr("A manual partition assignment is malformed.");
    }
    for (auto it = sizes.cbegin(); it != sizes.cend(); ++it) {
        if (!roles.contains(it.key()) || it.value().metaType().id() != QMetaType::ULongLong)
            return QObject::tr("A partition size is malformed.");
    }
    if (userShell != QStringLiteral("/bin/zsh") || efiMountPoint != QStringLiteral("/boot/efi"))
        return QObject::tr("The plan does not match the configured Nitrux defaults.");

    int efiSize = 0;
    if (!readInt(payload, QStringLiteral("efiRecommendedSizeMiB"), &efiSize) || efiSize != 100)
        return QObject::tr("The EFI partition recommendation is invalid.");

    bool automaticLogin = false;
    bool allowWeakPassword = false;
    bool acknowledgeDiskErasure = false;
    if (!readBool(payload, QStringLiteral("automaticLogin"), &automaticLogin)
        || !readBool(payload, QStringLiteral("allowWeakPassword"), &allowWeakPassword)
        || !readBool(payload, QStringLiteral("acknowledgeDiskErasure"), &acknowledgeDiskErasure)
        || !acknowledgeDiskErasure)
        return QObject::tr("The account options are invalid.");

    const QVariant passwordValue = payload.value(QStringLiteral("userPassword"));
    const QVariant confirmationValue = payload.value(QStringLiteral("passwordConfirmation"));
    if (passwordValue.metaType().id() != QMetaType::QString
        || confirmationValue.metaType().id() != QMetaType::QString
        || passwordValue.toString() != confirmationValue.toString())
        return QObject::tr("Password confirmation is invalid.");
    const QVariant encryptionValue = payload.value(QStringLiteral("encryptionPassphrase"));
    const QVariant encryptionConfirmation = payload.value(QStringLiteral("encryptionPassphraseConfirmation"));
    if (encryptionValue.metaType().id() != QMetaType::QString
        || encryptionConfirmation.metaType().id() != QMetaType::QString
        || encryptionValue.toString() != encryptionConfirmation.toString())
        return QObject::tr("Encryption passphrase confirmation is invalid.");

    if (!hasType(payload, QStringLiteral("userGroups"), QMetaType::QStringList)
        || payload.value(QStringLiteral("userGroups")).toStringList() != QStringList{
            QStringLiteral("adm"), QStringLiteral("bluetooth"), QStringLiteral("cdrom"),
            QStringLiteral("dip"), QStringLiteral("fuse"), QStringLiteral("gamemode"),
            QStringLiteral("input"), QStringLiteral("lpadmin"), QStringLiteral("pipewire"),
            QStringLiteral("plugdev"), QStringLiteral("sambashare"), QStringLiteral("sudo"),
            QStringLiteral("video"), QStringLiteral("wheel")})
        return QObject::tr("The user group list does not match the configured Nitrux defaults.");

    if (!isWholeBlockDevice(targetDevice)
        || (partitioningMode == QStringLiteral("lvm")
            ? !SystemDiscovery::isSuitableLvmBootDisk(targetDevice)
            : !SystemDiscovery::isSuitableTargetDisk(targetDevice, imagePath)))
        return QObject::tr("The selected target failed the read-only disk preflight.");

    bool encryptSwap = false;
    bool encryptLvm = false;
    if (!readBool(payload, QStringLiteral("encryptSwap"), &encryptSwap)
        || !readBool(payload, QStringLiteral("encryptLvm"), &encryptLvm)
        || (encryptLvm && partitioningMode != QStringLiteral("lvm-automated")))
        return QObject::tr("The encryption settings are malformed.");

    const QVariant partitionsValue = payload.value(QStringLiteral("partitions"));
    if (partitionsValue.metaType().id() != QMetaType::QVariantList)
        return QObject::tr("The partition layout is malformed.");
    const QVariantList partitions = partitionsValue.toList();
    if (partitions.size() != 3)
        return QObject::tr("The partition layout is incomplete.");

    InstallationPlanController validator(false);
    validator.setAvailableLanguages({language});
    validator.setAvailableLocales({locale});
    validator.setAvailableTimeZones({timeZone});
    validator.setAvailableKeyboardLayouts({keyboardLayout});
    validator.setAvailableTargetDisks({targetDevice});
    validator.setDetectedImage(imagePath, imageFormat);
    validator.setUefiEnvironmentDetected(true);
    validator.setLanguage(language);
    validator.setLocale(locale);
    validator.setTimeZone(timeZone);
    validator.setKeyboardLayout(keyboardLayout);
    validator.setKeyboardVariant(payload.value(QStringLiteral("keyboardVariant")).toString());
    validator.setKeyboardModel(payload.value(QStringLiteral("keyboardModel")).toString());
    validator.setKeyboardOptions(payload.value(QStringLiteral("keyboardOptions")).toString());
    validator.setFullName(fullName);
    validator.setUsername(username);
    validator.setHostname(hostname);
    if (partitioningMode == QStringLiteral("lvm")) validator.setPartitioningMode(partitioningMode);
    validator.setTargetDisk(targetDevice);
    if (partitioningMode != QStringLiteral("lvm")) validator.setPartitioningMode(partitioningMode);
    for (auto it = assignments.cbegin(); it != assignments.cend(); ++it)
        validator.setManualAssignment(it.key(), it.value().toString());
    validator.setManualPartitionLayout(manualLayout);
    for (auto it = labels.cbegin(); it != labels.cend(); ++it)
        validator.setPartitionLabel(it.key(), it.value().toString());
    for (auto it = sizes.cbegin(); it != sizes.cend(); ++it)
        validator.setPartitionSizeMiB(it.key(), it.value().toULongLong());
    validator.setSharedSpaceStartSector(sharedSpaceStartSector);
    validator.setSharedSpaceMiB(sharedSpaceMiB);
    validator.setSharedResizeDevice(sharedResizeDevice);
    validator.setSwapChoice(swapChoice);
    validator.setAutomaticLogin(automaticLogin);
    validator.setAllowWeakPassword(allowWeakPassword);
    validator.setUserPassword(passwordValue.toString());
    validator.setPasswordConfirmation(confirmationValue.toString());
    validator.setEncryptionPassphrase(encryptionValue.toString());
    validator.setEncryptionPassphraseConfirmation(encryptionConfirmation.toString());

    const QVariantMap root = partitions.at(0).toMap();
    const QVariantMap home = partitions.at(1).toMap();
    const QVariantMap varLib = partitions.at(2).toMap();
    if (!hasType(root, QStringLiteral("encrypted"), QMetaType::Bool)
        || !hasType(home, QStringLiteral("encrypted"), QMetaType::Bool)
        || !hasType(varLib, QStringLiteral("encrypted"), QMetaType::Bool))
        return QObject::tr("The encryption settings are malformed.");
    if (!hasType(payload, QStringLiteral("storageLayout"), QMetaType::QVariantList)
        || !hasType(payload, QStringLiteral("targetDiskBytes"), QMetaType::ULongLong)
        || !hasType(payload, QStringLiteral("logicalBlockSize"), QMetaType::ULongLong))
        return QObject::tr("The submitted storage preflight result is malformed.");

    QVariantList submittedStorageLayout = payload.value(QStringLiteral("storageLayout")).toList();
    const StoragePreflightResult storage = SystemDiscovery::preflightStorage(
        targetDevice, imagePath, imageFormat, swapChoice,
        root.value(QStringLiteral("encrypted")).toBool(),
        home.value(QStringLiteral("encrypted")).toBool(),
        varLib.value(QStringLiteral("encrypted")).toBool(),
        encryptSwap, encryptLvm, partitioningMode,
        assignments, manualLayout, labels, sizes, sharedSpaceMiB, sharedSpaceStartSector, sharedResizeDevice);
    if (!storage.valid)
        return QObject::tr("The privileged storage preflight failed: %1")
            .arg(storage.errors.join(QStringLiteral("\n")));
    // The UI and helper can translate the display-only note in different languages.
    const QString noteKey = QStringLiteral("note");
    for (qsizetype i = 0; i < submittedStorageLayout.size() && i < storage.layout.size(); ++i) {
        QVariantMap row = submittedStorageLayout.at(i).toMap();
        const QVariantMap expected = storage.layout.at(i).toMap();
        if (hasType(row, noteKey, QMetaType::QString) && hasType(expected, noteKey, QMetaType::QString)) {
            row.insert(noteKey, expected.value(noteKey));
            submittedStorageLayout[i] = row;
        }
    }
    if (submittedStorageLayout != storage.layout
        || payload.value(QStringLiteral("targetDiskBytes")).toULongLong() != storage.diskBytes
        || payload.value(QStringLiteral("logicalBlockSize")).toULongLong() != storage.logicalBlockSize)
        return QObject::tr("The selected disk or image no longer matches the approved storage preflight.");
    validator.setEncryptRoot(root.value(QStringLiteral("encrypted")).toBool());
    validator.setEncryptHome(home.value(QStringLiteral("encrypted")).toBool());
    validator.setEncryptVarLib(varLib.value(QStringLiteral("encrypted")).toBool());
    validator.setEncryptSwap(encryptSwap);
    if (partitioningMode == QStringLiteral("automated") || partitioningMode == QStringLiteral("share")
        || partitioningMode == QStringLiteral("lvm-automated"))
        validator.setEncryptInstallation(encryptLvm || root.value(QStringLiteral("encrypted")).toBool());
    validator.setAcknowledgeDiskErasure(acknowledgeDiskErasure);
    validator.acceptStoragePreflightResult(storage);

    if (!validator.validateAndBuildPlan())
        return QObject::tr("The helper rejected one or more plan values.");

    const auto& validated = validator.validatedPlan();
    if (!validated || validated->partitions.size() != 3)
        return QObject::tr("The helper could not construct the partition plan.");

    for (qsizetype index = 0; index < partitions.size(); ++index) {
        if (partitions.at(index).metaType().id() != QMetaType::QVariantMap)
            return QObject::tr("A partition entry is malformed.");
        const QVariantMap submitted = partitions.at(index).toMap();
        static const QStringList partitionKeys = {
            QStringLiteral("mountPoint"), QStringLiteral("filesystem"),
            QStringLiteral("sizePercent"), QStringLiteral("encrypted"),
            QStringLiteral("compressed")
        };
        if (submitted.size() != partitionKeys.size())
            return QObject::tr("A partition entry contains missing or unexpected fields.");
        for (const QString& key : partitionKeys) {
            if (!submitted.contains(key))
                return QObject::tr("A partition entry contains missing or unexpected fields.");
        }
        const PlannedPartition& expected = validated->partitions.at(static_cast<size_t>(index));
        int sizePercent = 0;
        bool encrypted = false;
        bool compressed = false;
        QString mountPoint;
        QString filesystem;
        if (!readString(submitted, QStringLiteral("mountPoint"), &mountPoint)
            || !readString(submitted, QStringLiteral("filesystem"), &filesystem)
            || !readInt(submitted, QStringLiteral("sizePercent"), &sizePercent)
            || !readBool(submitted, QStringLiteral("encrypted"), &encrypted)
            || !readBool(submitted, QStringLiteral("compressed"), &compressed)
            || mountPoint != expected.mountPoint || filesystem != expected.filesystem
            || sizePercent != expected.sizePercent || encrypted != expected.encrypted
            || compressed != expected.compressed)
            return QObject::tr("The partition layout does not match the validated Nitrux layout.");
    }

    if (outputPlan)
        *outputPlan = *validated;
    return {};
}

bool checkPolkitAuthorization(const QString& caller)
{
    const QByteArray callerBytes = caller.toUtf8();
    GError* error = nullptr;
    PolkitAuthority* authority = polkit_authority_get_sync(nullptr, &error);
    if (!authority) {
        if (error)
            g_error_free(error);
        return false;
    }

    PolkitSubject* subject = polkit_system_bus_name_new(callerBytes.constData());
    if (!subject) {
        g_object_unref(authority);
        return false;
    }

    PolkitAuthorizationResult* result = polkit_authority_check_authorization_sync(
        authority,
        subject,
        actionId,
        nullptr,
        POLKIT_CHECK_AUTHORIZATION_FLAGS_NONE,
        nullptr,
        &error);

    const bool authorized = result && polkit_authorization_result_get_is_authorized(result);
    if (result)
        g_object_unref(result);
    if (error)
        g_error_free(error);
    g_object_unref(subject);
    g_object_unref(authority);
    return authorized;
}

} // namespace

InstallerHelper::InstallerHelper(QObject* parent)
    : QObject(parent)
{
    auto* watcher = new QDBusServiceWatcher(this);
    watcher->setConnection(QDBusConnection::systemBus());
    watcher->setWatchMode(QDBusServiceWatcher::WatchForUnregistration);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this](const QString& service) {
        if (m_installationActive && service == m_installationCaller) {
            m_stopRequested.store(true);
            logInstallerMessage(tr("Installer disconnected; stopping after the current phase finishes."));
        }
    });
}

void InstallerHelper::logInstallerMessage(const QString& message)
{
    const QString timestamp = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    QMetaObject::invokeMethod(this, [this, timestamp, message] {
        QString safeMessage = message;
        for (const QString& secret : m_logSecrets) {
            if (!secret.isEmpty()) safeMessage.replace(secret, QStringLiteral("[redacted]"));
        }
        const QByteArray line = timestamp.toUtf8() + " " + safeMessage.toUtf8() + '\n';
        bool written = !m_useUserLog && appendInstallerLog(line);
        if (!written) {
            m_useUserLog = true;
            written = m_userLog.isValid()
                && SquiddyLog::append(m_userLog.fileDescriptor(), line.constData(), static_cast<std::size_t>(line.size()));
        }
        Q_EMIT InstallerLogMessage(QString::fromUtf8(line).trimmed(), m_useUserLog && written);
        if (!written)
            Q_EMIT InstallerLogMessage(tr("Could not write the installer log to either log file."), false);
    }, Qt::AutoConnection);
}

void InstallerHelper::StopInstallation()
{
    if (!calledFromDBus() || message().service() != m_installationCaller || !m_installationActive) {
        sendErrorReply(QDBusError::AccessDenied, tr("Only the active installer may request a stop."));
        return;
    }
    m_stopRequested.store(true);
    logInstallerMessage(tr("Stop requested; waiting for the current phase to finish."));
}

void InstallerHelper::RestartAfterInstallation()
{
    if (!calledFromDBus() || m_installationActive || m_restartCaller.isEmpty()
        || message().service() != m_restartCaller) {
        sendErrorReply(QDBusError::AccessDenied, tr("Only the installer that completed installation may restart the computer."));
        return;
    }
    if (!QProcess::startDetached(QStringLiteral("/sbin/reboot"), QStringList{}))
        sendErrorReply(QDBusError::Failed, tr("Could not start the restart command."));
}

QString InstallerHelper::PreviousInterruption()
{
    if (m_installationActive) return {};
    QFile file(SquiddyLog::directory() + QStringLiteral("/installation-state"));
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QString state = QString::fromUtf8(file.readAll());
    return state.startsWith(QStringLiteral("Complete")) ? QString() : state;
}

QDBusUnixFileDescriptor InstallerHelper::OpenLiveImage()
{
    return OpenLiveImage(QStringLiteral("/cdrom/casper/filesystem.squashfs"));
}

QDBusUnixFileDescriptor InstallerHelper::OpenLiveImage(const QString& path)
{
    if (path != QStringLiteral("/cdrom/casper/filesystem.squashfs")
        && path != QStringLiteral("/cdrom/casper/filesystem.dwarfs")) {
        sendErrorReply(QDBusError::Failed, tr("The live installation image is unavailable."));
        return {};
    }
    QFile image(path);
    const QFileInfo info(image);
    struct stat attributes {};
    if (info.canonicalFilePath() != image.fileName() || !info.isFile()
        || !image.open(QIODevice::ReadOnly) || ::fstat(image.handle(), &attributes) != 0
        || !S_ISREG(attributes.st_mode) || attributes.st_uid != 0 || !(attributes.st_mode & S_IROTH)) {
        sendErrorReply(QDBusError::Failed, tr("The live installation image is unavailable."));
        return {};
    }
    return QDBusUnixFileDescriptor(image.handle());
}

QVariantMap InstallerHelper::InspectTargetDisk(const QString& devicePath)
{
    if (!calledFromDBus()) return {};
    return SystemDiscovery::inspectTargetDisk(devicePath);
}

QVariantMap InstallerHelper::InspectLvm()
{
    if (!calledFromDBus()) return {};
    return LvmStorage::discover();
}

QString InstallerHelper::AuthorizeInstall()
{
    if (!calledFromDBus())
        return {};

    const QDBusMessage request = message();
    const QDBusConnection bus = connection();
    const QString caller = request.service();
    if (caller.isEmpty())
        return {};

    setDelayedReply(true);
    QPointer<InstallerHelper> self(this);
    QThreadPool::globalInstance()->start(QRunnable::create([self, bus, request, caller] {
        const bool authorized = checkPolkitAuthorization(caller);
        if (!self)
            return;

        QMetaObject::invokeMethod(self.data(), [self, bus, request, caller, authorized] {
            if (!self)
                return;

            QString token;
            if (authorized) {
                const QDateTime now = QDateTime::currentDateTimeUtc();
                for (auto it = self->m_authorizationGrants.begin(); it != self->m_authorizationGrants.end();) {
                    if (it->expiresAt < now)
                        it = self->m_authorizationGrants.erase(it);
                    else
                        ++it;
                }
                token = QUuid::createUuid().toString(QUuid::WithoutBraces);
                self->m_authorizationGrants.insert(token, {caller, now.addSecs(120), {}});
            }
            bus.send(request.createReply(QVariant(token)));
        }, Qt::QueuedConnection);
    }));

    return {};
}

void InstallerHelper::SetInstallerLog(const QString& token, const QDBusUnixFileDescriptor& descriptor)
{
    if (!calledFromDBus())
        return;
    auto grant = m_authorizationGrants.find(token);
    if (grant == m_authorizationGrants.end() || grant->caller != message().service()
        || grant->expiresAt < QDateTime::currentDateTimeUtc()) {
        sendErrorReply(QDBusError::AccessDenied, tr("A fresh Polkit authorization is required."));
        return;
    }
    if (!descriptor.isValid() || !SquiddyLog::isWritableAppendFile(descriptor.fileDescriptor())) {
        sendErrorReply(QDBusError::InvalidArgs, tr("The fallback log must be a writable regular file opened for appending."));
        return;
    }
    // Retain the caller's open file without opening a user-controlled path as root.
    grant->userLog = descriptor;
}

QString InstallerHelper::SubmitPlan(const QString& token, const QVariantMap& payload)
{
    if (!calledFromDBus())
        return tr("The request did not originate on D-Bus.");
    if (m_installationActive) {
        sendErrorReply(QDBusError::LimitsExceeded, tr("An installation is already running or being validated."));
        return {};
    }

    const QString caller = message().service();
    auto grant = m_authorizationGrants.find(token);
    if (grant == m_authorizationGrants.end()
        || grant->caller != caller
        || grant->expiresAt < QDateTime::currentDateTimeUtc()) {
        if (grant != m_authorizationGrants.end())
            m_authorizationGrants.erase(grant);
        sendErrorReply(QDBusError::AccessDenied, tr("A fresh Polkit authorization is required."));
        return {};
    }
    m_userLog = grant->userLog;
    m_authorizationGrants.erase(grant);

    QString liveSessionUser;
    if (connection().interface()) {
        const QDBusReply<uint> uidReply = connection().interface()->serviceUid(caller);
        if (uidReply.isValid()) {
            if (const struct passwd* entry = ::getpwuid(uidReply.value()))
                liveSessionUser = QString::fromLocal8Bit(entry->pw_name);
        }
    }

    const QVariantMap decodedPayload = decodePlanValue(payload).toMap();
    setInstallerLanguage(m_installerTranslator, decodedPayload.value(QStringLiteral("language")).toString());
    m_logSecrets = {decodedPayload.value(QStringLiteral("userPassword")).toString(),
                    decodedPayload.value(QStringLiteral("encryptionPassphrase")).toString()};
    m_useUserLog = false;
    m_installationActive = true;
    m_installationCaller = caller;
    m_restartCaller.clear();
    m_stopRequested.store(false);
    findChild<QDBusServiceWatcher*>()->setWatchedServices({caller});
    auto* busInterface = connection().interface();
    const QDBusReply<bool> callerPresent = busInterface
        ? busInterface->isServiceRegistered(caller) : QDBusReply<bool>();
    if (!callerPresent.isValid() || !callerPresent.value())
        m_stopRequested.store(true);
    QPointer<InstallerHelper> self(this);
    QThreadPool::globalInstance()->start(QRunnable::create([self, decodedPayload, liveSessionUser] {
        if (!self)
            return;
        QString error;
        bool success = false;
        QDBusUnixFileDescriptor inhibitor;
        InstallationPlan plan;
        do {
            if (self->m_stopRequested.load()) {
                error = QObject::tr("Installation stopped before validation.");
                break;
            }
            QDBusInterface login(QStringLiteral("org.freedesktop.login1"),
                QStringLiteral("/org/freedesktop/login1"),
                QStringLiteral("org.freedesktop.login1.Manager"), QDBusConnection::systemBus());
            const QDBusReply<QDBusUnixFileDescriptor> reply = login.call(QStringLiteral("Inhibit"),
                QStringLiteral("sleep:idle:handle-lid-switch"), QStringLiteral("Squiddy"),
                QObject::tr("Installing Nitrux"), QStringLiteral("block"));
            if (!reply.isValid() || !reply.value().isValid()) {
                error = QObject::tr("Could not inhibit sleep during installation: %1")
                    .arg(reply.isValid() ? QObject::tr("No inhibitor was returned.") : reply.error().message());
                break;
            }
            inhibitor = reply.value();
            self->logInstallerMessage(QObject::tr("Sleep, idle, and lid inhibition acquired."));
            self->logInstallerMessage(QObject::tr("Validating the installation plan…"));
            const QString validationError = validatePayload(decodedPayload, &plan);
            if (!validationError.isEmpty()) {
                error = QObject::tr("The privileged helper rejected the plan: %1").arg(validationError);
                break;
            }
            if (self->m_stopRequested.load()) {
                error = QObject::tr("Installation stopped after validation; no storage changes were made.");
                break;
            }
            static const QRegularExpression liveUserPattern(QStringLiteral("^[a-z_][a-z0-9_-]{0,30}\\$?$"));
            if (liveUserPattern.match(liveSessionUser).hasMatch())
                plan.liveSessionUser = liveSessionUser;
            self->logInstallerMessage(QObject::tr("Installation started for %1.").arg(plan.targetDevice));
            saveInstallationState(QObject::tr("Started: %1").arg(plan.targetDevice));
            success = InstallationExecutor::execute(plan, [self](const InstallationProgressUpdate& update) {
                saveInstallationState(update.phase);
                if (!self)
                    return;
                self->logInstallerMessage(update.phase + QStringLiteral(": ") + update.detail);
                QMetaObject::invokeMethod(self.data(), [self, update] {
                    if (self)
                        Q_EMIT self->InstallationProgressChanged(update.percent, update.phase, update.detail, false, false);
                }, Qt::QueuedConnection);
            }, &error, [self] { return !self || self->m_stopRequested.load(); },
            [self](const QString& message) {
                if (self) self->logInstallerMessage(message);
            });
        } while (false);
        if (inhibitor.isValid()) {
            inhibitor = QDBusUnixFileDescriptor();
            self->logInstallerMessage(QObject::tr("Sleep, idle, and lid inhibition released."));
        }
        saveInstallationState(success ? QStringLiteral("Complete") : error);
        if (!self)
            return;
        self->logInstallerMessage(success
            ? QObject::tr("Installation completed successfully.")
            : QObject::tr("Installation failed: %1").arg(error));
        QMetaObject::invokeMethod(self.data(), [self, success, error] {
            if (self) {
                self->m_installationActive = false;
                self->m_restartCaller = success ? self->m_installationCaller : QString();
                self->m_installationCaller.clear();
                self->findChild<QDBusServiceWatcher*>()->setWatchedServices({});
                self->m_userLog = QDBusUnixFileDescriptor();
                self->m_logSecrets.clear();
                Q_EMIT self->InstallationProgressChanged(success ? 100 : 0,
                    success ? QObject::tr("Complete") : QObject::tr("Failed"),
                    success ? QObject::tr("Nitrux was installed successfully.") : error, true, success);
            }
        }, Qt::QueuedConnection);
    }));
    return tr("Validating the installation plan…");
}
