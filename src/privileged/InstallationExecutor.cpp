// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#include "InstallationExecutor.h"

#include "../SystemDiscovery.h"
#include "../LvmStorage.h"
#include "../ManualPartitionMoves.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDirIterator>
#include <QProcess>
#include <QMap>
#include <QTextStream>
#include <QScopeGuard>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QVariantMap>

#include <algorithm>
#include <cerrno>
#include <limits>
#include <sys/stat.h>
#include <unistd.h>

namespace {

thread_local InstallationExecutor::LogCallback commandLog;

struct MountRecord {
    QString target;
};

bool runPath(const QString& name, const QStringList& arguments, const QByteArray& input,
             QString* output, QString* error, int maximumExitCode = 0);

struct LvmActivationGuard {
    QStringList activated;
    QStringList createdGroups;

    bool close(QString* error)
    {
        while (!activated.isEmpty()) {
            const QString uuid = activated.constLast();
            QString detail;
            if (!runPath(QStringLiteral("lvm"), {QStringLiteral("lvchange"), QStringLiteral("--activate"),
                    QStringLiteral("n"), QStringLiteral("--select"), QStringLiteral("lv_uuid=") + uuid},
                    {}, nullptr, &detail)) {
                if (error) *error += QObject::tr("\nCould not deactivate a logical volume activated by the installer: %1").arg(detail);
                return false;
            }
            activated.removeLast();
        }
        while (!createdGroups.isEmpty()) {
            QString detail;
            if (!runPath(QStringLiteral("lvm"), {QStringLiteral("vgchange"), QStringLiteral("--activate"),
                    QStringLiteral("n"), createdGroups.constLast()}, {}, nullptr, &detail)) {
                if (error) *error += QObject::tr("\nCould not deactivate the created volume group: %1").arg(detail);
                return false;
            }
            createdGroups.removeLast();
        }
        return true;
    }
    ~LvmActivationGuard() { close(nullptr); }
};

struct CryptMapperGuard {
    QStringList opened;

    bool close(QString* error)
    {
        while (!opened.isEmpty()) {
            const QString name = opened.constLast();
            if (!runPath(QStringLiteral("cryptsetup"), {QStringLiteral("close"), name}, {}, nullptr, error))
                return false;
            opened.removeLast();
        }
        return true;
    }

    ~CryptMapperGuard()
    {
        close(nullptr);
    }
};

bool run(const QString& program, const QStringList& arguments, const QByteArray& input,
         QString* output, QString* error, int maximumExitCode = 0)
{
    QString localError;
    if (!error)
        error = &localError;
    if (commandLog) {
        QStringList quoted;
        for (const QString& argument : QStringList{program} + arguments) {
            QString escaped = argument;
            escaped.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
            quoted.append(QLatin1Char('\'') + escaped + QLatin1Char('\''));
        }
        commandLog(QStringLiteral("$ ") + quoted.join(QLatin1Char(' ')));
    }

    // Password input and generated password hashes must never enter the log.
    const bool privateOutput = QFileInfo(program).fileName() == QStringLiteral("openssl")
        && arguments.contains(QStringLiteral("passwd"));
    QProcess process;
    process.setProgram(program);
    process.setArguments(arguments);
    process.start();
    if (!process.waitForStarted()) {
        *error = QObject::tr("Could not start %1.").arg(QFileInfo(program).fileName());
        if (commandLog) commandLog(*error);
        return false;
    }
    if (!input.isEmpty())
        process.write(input);
    process.closeWriteChannel();

    QByteArray stdoutData;
    QByteArray stderrData;
    QByteArray pendingStdout;
    QByteArray pendingStderr;
    const auto takeOutput = [&](const QByteArray& bytes, QByteArray& pending) {
        if (!commandLog || privateOutput)
            return;
        for (const char byte : bytes) {
            if (byte == '\n' || byte == '\r') {
                if (!pending.isEmpty()) {
                    commandLog(QString::fromLocal8Bit(pending));
                    pending.clear();
                }
            } else {
                pending.append(byte);
            }
        }
    };
    const auto drain = [&] {
        const QByteArray out = process.readAllStandardOutput();
        const QByteArray err = process.readAllStandardError();
        stdoutData += out;
        stderrData += err;
        takeOutput(out, pendingStdout);
        takeOutput(err, pendingStderr);
    };
    while (process.state() != QProcess::NotRunning) {
        process.waitForReadyRead(100);
        drain();
    }
    drain();
    if (commandLog) {
        if (!pendingStdout.isEmpty()) commandLog(QString::fromLocal8Bit(pendingStdout));
        if (!pendingStderr.isEmpty()) commandLog(QString::fromLocal8Bit(pendingStderr));
        commandLog(QObject::tr("%1 exited with code %2 (%3).")
            .arg(QFileInfo(program).fileName()).arg(process.exitCode())
            .arg(process.exitStatus() == QProcess::NormalExit
                ? QObject::tr("normal exit") : QObject::tr("crashed")));
    }
    if (output)
        *output = QString::fromLocal8Bit(stdoutData).trimmed();
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() > maximumExitCode) {
        const QString detail = privateOutput ? QString()
            : QString::fromLocal8Bit(stderrData.isEmpty() ? stdoutData : stderrData).trimmed();
        *error = detail.isEmpty()
            ? QObject::tr("%1 failed with exit code %2.").arg(QFileInfo(program).fileName()).arg(process.exitCode())
            : QObject::tr("%1 failed: %2").arg(QFileInfo(program).fileName(), detail);
        return false;
    }
    return true;
}

bool runPath(const QString& name, const QStringList& arguments, const QByteArray& input,
             QString* output, QString* error, int maximumExitCode)
{
    QString localError;
    if (!error)
        error = &localError;
    const QString executable = QStandardPaths::findExecutable(name);
    if (executable.isEmpty()) {
        *error = QObject::tr("Required program %1 is unavailable.").arg(name);
        return false;
    }
    return run(executable, arguments, input, output, error, maximumExitCode);
}

QSet<QByteArray> mokFingerprints(const QString& listing)
{
    static const QRegularExpression fingerprintPattern(
        QStringLiteral("(?im)^[^\\S\\r\\n]*SHA1 Fingerprint:[^\\S\\r\\n]*([0-9a-f:]+)[^\\S\\r\\n]*$"));
    QSet<QByteArray> fingerprints;
    auto matches = fingerprintPattern.globalMatch(listing);
    while (matches.hasNext()) {
        QByteArray fingerprint = matches.next().captured(1).remove(QLatin1Char(':')).toLower().toLatin1();
        if (fingerprint.size() == 40)
            fingerprints.insert(fingerprint);
    }
    return fingerprints;
}

bool findMissingMokCertificates(const QStringList& certificates, QStringList* missing, QString* error)
{
    QSet<QByteArray> fingerprints;
    for (const QString& option : {QStringLiteral("--list-enrolled"), QStringLiteral("--list-new")}) {
        QString listing;
        if (!runPath(QStringLiteral("mokutil"), {option}, {}, &listing, error))
            return false;
        fingerprints.unite(mokFingerprints(listing));
    }
    for (const QString& certificate : certificates) {
        QFile file(certificate);
        if (!file.open(QIODevice::ReadOnly)) {
            *error = QObject::tr("Could not read Secure Boot certificate %1.").arg(certificate);
            return false;
        }
        const QByteArray der = file.readAll();
        if (der.isEmpty() || file.error() != QFileDevice::NoError) {
            *error = QObject::tr("Could not read Secure Boot certificate %1.").arg(certificate);
            return false;
        }
        const QByteArray fingerprint = QCryptographicHash::hash(der, QCryptographicHash::Sha1).toHex();
        if (!fingerprints.contains(fingerprint))
            missing->append(certificate);
    }
    return true;
}

bool writeFile(const QString& path, const QByteArray& contents, QString* error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        *error = QObject::tr("Could not write %1.").arg(path);
        return false;
    }
    const QFileInfo previous(path);
    file.setPermissions(previous.exists() ? previous.permissions()
        : QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
    if (file.write(contents) != contents.size() || !file.commit()) {
        *error = QObject::tr("Could not write %1.").arg(path);
        return false;
    }
    return true;
}

bool chrootRun(const QString& root, const QStringList& command,
               const QByteArray& input, QString* error, QString* output = nullptr,
               int maximumExitCode = 0)
{
    QStringList arguments{root};
    arguments.append(command);
    return runPath(QStringLiteral("chroot"), arguments, input, output, error, maximumExitCode);
}

bool selectKernel(const QString& root, QString* error)
{
    QFile cpuInfo(QStringLiteral("/proc/cpuinfo"));
    if (!cpuInfo.open(QIODevice::ReadOnly | QIODevice::Text)) {
        *error = QObject::tr("Could not read CPU capabilities for kernel selection.");
        return false;
    }
    QString vendor;
    QStringList flags;
    bool vendorFound = false;
    bool flagsFound = false;
    QTextStream stream(&cpuInfo);
    QString line;
    while ((!vendorFound || !flagsFound) && stream.readLineInto(&line)) {
        const qsizetype colon = line.indexOf(QLatin1Char(':'));
        if (colon < 0)
            continue;
        const QString key = line.left(colon).trimmed();
        const QString value = line.mid(colon + 1).trimmed();
        if (!vendorFound && key == QStringLiteral("vendor_id")) {
            vendor = value;
            vendorFound = true;
        } else if (!flagsFound && key == QStringLiteral("flags")) {
            flags = value.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
            flagsFound = true;
        }
    }
    const bool zenKernel = vendor == QStringLiteral("AuthenticAMD")
        && flags.contains(QStringLiteral("avx512f"));
    if (commandLog)
        commandLog(QObject::tr("Detected CPU variant: %1")
            .arg(zenKernel ? QStringLiteral("znver4") : QStringLiteral("x86-64-v3")));

    const QString archive = QStringLiteral("/opt/nitrux/kernel-variants");
    const QDir packages(root + archive);
    const auto removeArchive = [&] {
        return runPath(QStringLiteral("rm"), {QStringLiteral("-rf"), QStringLiteral("--"),
            root + archive}, {}, nullptr, error);
    };
    if (!zenKernel)
        return removeArchive();

    const QString metaPackage = QStringLiteral("linux-nitrux-amd64-znver4");
    if (!packages.exists()) {
        *error = QObject::tr("%1 is required for this CPU, but no offline kernel packages were shipped in the ISO.")
            .arg(metaPackage);
        return false;
    }
    QMap<QString, QString> packageFiles;
    const QStringList files = packages.entryList({QStringLiteral("*.deb")}, QDir::Files);
    for (const QString& file : files) {
        const QString targetPath = archive + QLatin1Char('/') + file;
        QString name;
        if (!chrootRun(root, {QStringLiteral("/usr/bin/dpkg-deb"), QStringLiteral("-f"),
                targetPath, QStringLiteral("Package")}, {}, error, &name))
            return false;
        packageFiles.insert(name, targetPath);
    }
    if (!packageFiles.contains(metaPackage)) {
        *error = QObject::tr("%1 is missing from %2.").arg(metaPackage, archive);
        return false;
    }
    const QString metaFile = packageFiles.value(metaPackage);
    QString depends;
    if (!chrootRun(root, {QStringLiteral("/usr/bin/dpkg-deb"), QStringLiteral("-f"),
            metaFile, QStringLiteral("Depends")}, {}, error, &depends))
        return false;
    QStringList kernelFiles;
    QString kernelRelease;
    for (const QString& dependency : depends.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString name = dependency.section(QLatin1Char('|'), 0, 0)
            .section(QLatin1Char('('), 0, 0).trimmed();
        if (!name.startsWith(QStringLiteral("linux-image-"))
            && !name.startsWith(QStringLiteral("linux-headers-")))
            continue;
        if (!packageFiles.contains(name)) {
            *error = QObject::tr("%1, required by %2, is missing from %3.")
                .arg(name, metaPackage, archive);
            return false;
        }
        kernelFiles.append(packageFiles.value(name));
        if (name.startsWith(QStringLiteral("linux-image-")))
            kernelRelease = name.mid(QStringLiteral("linux-image-").size());
    }
    if (kernelFiles.isEmpty()) {
        *error = QObject::tr("No kernel image or headers package was found in %1.").arg(metaPackage);
        return false;
    }
    QString installedModules;
    if (!chrootRun(root, {QStringLiteral("/usr/bin/dpkg-query"), QStringLiteral("-W"),
            QStringLiteral("-f=${db:Status-Status} ${binary:Package}\n"),
            QStringLiteral("linux-modules-nvidia-open-*")}, {}, error, &installedModules, 1))
        return false;
    static const QRegularExpression modulePackagePattern(
        QStringLiteral("^installed linux-modules-nvidia-open-([0-9]+)-"));
    QSet<QString> modulePackages;
    for (const QString& line : installedModules.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const auto match = modulePackagePattern.match(line);
        if (!match.hasMatch())
            continue;
        const QString package = QStringLiteral("linux-modules-nvidia-open-%1-%2")
            .arg(match.captured(1), kernelRelease);
        if (!packageFiles.contains(package)) {
            *error = QObject::tr("The signed NVIDIA module package %1 is missing from %2.")
                .arg(package, archive);
            return false;
        }
        modulePackages.insert(package);
    }
    for (const QString& package : modulePackages)
        kernelFiles.append(packageFiles.value(package));
    QStringList command{QStringLiteral("/usr/bin/apt"), QStringLiteral("--yes"),
        QStringLiteral("-o"), QStringLiteral("Dir::Etc::sourcelist=/dev/null"),
        QStringLiteral("-o"), QStringLiteral("Dir::Etc::sourceparts=-"), QStringLiteral("install")};
    command.append(kernelFiles);
    command.append(metaFile);
    return chrootRun(root, command, {}, error) && removeArchive();
}

QString uuidFor(const QString& device, QString* error)
{
    QString uuid;
    if (!runPath(QStringLiteral("blkid"), {QStringLiteral("-s"), QStringLiteral("UUID"),
                 QStringLiteral("-o"), QStringLiteral("value"), device}, {}, &uuid, error))
        return {};
    if (uuid.isEmpty())
        *error = QObject::tr("No filesystem UUID was found for %1.").arg(device);
    return uuid;
}

bool mountDevice(const QString& device, const QString& target, const QStringList& options,
                 QList<MountRecord>* mounts, QString* error)
{
    if (!QDir().mkpath(target)) {
        *error = QObject::tr("Could not create mount point %1.").arg(target);
        return false;
    }
    QStringList args;
    if (!options.isEmpty())
        args << QStringLiteral("-o") << options.join(QLatin1Char(','));
    args << device << target;
    if (!runPath(QStringLiteral("mount"), args, {}, nullptr, error))
        return false;
    mounts->append({target});
    return true;
}

bool mountBind(const QString& source, const QString& target, QList<MountRecord>* mounts, QString* error)
{
    if (!QDir().mkpath(target)) {
        *error = QObject::tr("Could not create system mount point %1.").arg(target);
        return false;
    }
    if (!runPath(QStringLiteral("mount"), {QStringLiteral("--bind"), source, target}, {}, nullptr, error))
        return false;
    mounts->append({target});
    return true;
}

bool mountTmpfs(const QString& target, QList<MountRecord>* mounts, QString* error)
{
    if (!QDir().mkpath(target)) {
        *error = QObject::tr("Could not create system mount point %1.").arg(target);
        return false;
    }
    if (!runPath(QStringLiteral("mount"), {QStringLiteral("-t"), QStringLiteral("tmpfs"),
            QStringLiteral("tmpfs"), target}, {}, nullptr, error)) return false;
    mounts->append({target});
    return true;
}

bool unmountAll(QList<MountRecord>* mounts, QString* error)
{
    while (!mounts->isEmpty()) {
        const QString path = mounts->constLast().target;
        QString detail;
        if (!runPath(QStringLiteral("umount"), {path}, {}, nullptr, &detail)) {
            runPath(QStringLiteral("sync"), {}, {}, nullptr, nullptr);
            if (!runPath(QStringLiteral("umount"), {path}, {}, nullptr, &detail)) {
                *error += QObject::tr("\nCould not unmount %1. The installation directory was retained. %2").arg(path, detail);
                return false;
            }
        }
        mounts->removeLast();
    }
    return true;
}

QVariantMap rowForRole(const InstallationPlan& plan, const QString& role)
{
    for (const QVariant& value : plan.storageLayout) {
        const QVariantMap row = value.toMap();
        if (row.value(QStringLiteral("mountPoint")).toString() == role
            && !row.value(QStringLiteral("device")).toString().isEmpty())
            return row;
    }
    return {};
}

bool formatsRole(const InstallationPlan& plan, const QString& role)
{
    return plan.partitioningMode != PartitioningMode::Manual
        || rowForRole(plan, role).value(QStringLiteral("action")).toString() == QStringLiteral("format");
}

QString dataMountOptions(const InstallationPlan& plan, const QString& role)
{
    return formatsRole(plan, role)
        ? QStringLiteral("defaults,compress_algorithm=zstd:6,compress_chksum,atgc,gc_merge,lazytime")
        : QStringLiteral("defaults");
}

QString deviceForRole(const InstallationPlan& plan, const QString& role)
{
    return rowForRole(plan, role).value(QStringLiteral("device")).toString();
}

QString labelForRole(const InstallationPlan& plan, const QString& role)
{
    return rowForRole(plan, role).value(QStringLiteral("label")).toString();
}

bool runAllowE2fsckRepair(const QString& device, QString* error)
{
    const QString executable = QStandardPaths::findExecutable(QStringLiteral("e2fsck"));
    if (executable.isEmpty()) {
        *error = QObject::tr("Required program e2fsck is unavailable.");
        return false;
    }
    return run(executable, {QStringLiteral("-f"), QStringLiteral("-p"), device},
               {}, nullptr, error, 1);
}

bool extFilesystemSizeBytes(const QString& device, quint64* sizeBytes, QString* error)
{
    QString details;
    if (!runPath(QStringLiteral("dumpe2fs"),
            {QStringLiteral("-h"), device}, {}, &details, error))
        return false;
    static const QRegularExpression blockCountPattern(
        QStringLiteral("(?m)^Block count:\\s*(\\d+)\\s*$"));
    static const QRegularExpression blockSizePattern(
        QStringLiteral("(?m)^Block size:\\s*(\\d+)\\s*$"));
    const auto countMatch = blockCountPattern.match(details);
    const auto sizeMatch = blockSizePattern.match(details);
    bool countOk = false;
    bool blockSizeOk = false;
    const quint64 blocks = countMatch.captured(1).toULongLong(&countOk);
    const quint64 blockSize = sizeMatch.captured(1).toULongLong(&blockSizeOk);
    if (!countOk || !blockSizeOk || blocks == 0 || blockSize == 0
        || blocks > std::numeric_limits<quint64>::max() / blockSize) {
        *error = QObject::tr("Could not read the ext filesystem size on %1.").arg(device);
        return false;
    }
    *sizeBytes = blocks * blockSize;
    return true;
}

bool shrinkSharedFilesystem(const QVariantMap& resizeRow, QString* error)
{
    const QString device = resizeRow.value(QStringLiteral("device")).toString();
    const QString filesystem = resizeRow.value(QStringLiteral("filesystem")).toString();
    const quint64 newSizeBytes = resizeRow.value(QStringLiteral("sizeBytes")).toULongLong();
    constexpr quint64 filesystemMargin = 64ULL * 1024 * 1024;
    if (newSizeBytes <= filesystemMargin) {
        *error = QObject::tr("The resized partition is too small for filesystem metadata.");
        return false;
    }
    const quint64 targetFilesystemMiB = (newSizeBytes - filesystemMargin) / (1024ULL * 1024);
    if (filesystem == QStringLiteral("ext2") || filesystem == QStringLiteral("ext3")
        || filesystem == QStringLiteral("ext4")) {
        if (!runAllowE2fsckRepair(device, error))
            return false;
        quint64 currentFilesystemBytes = 0;
        if (!extFilesystemSizeBytes(device, &currentFilesystemBytes, error))
            return false;
        if (currentFilesystemBytes > targetFilesystemMiB * (1024ULL * 1024)
            && !runPath(QStringLiteral("resize2fs"),
                {device, QStringLiteral("%1M").arg(targetFilesystemMiB)}, {}, nullptr, error))
            return false;
        return runAllowE2fsckRepair(device, error);
    }
    if (filesystem == QStringLiteral("ntfs")) {
        const QString size = QStringLiteral("%1Mi").arg(targetFilesystemMiB);
        const QStringList checkArguments{QStringLiteral("--no-action"), QStringLiteral("--size"), size, device};
        if (!runPath(QStringLiteral("ntfsresize"), checkArguments, {}, nullptr, error))
            return false;
        return runPath(QStringLiteral("ntfsresize"),
            {QStringLiteral("--size"), size, device}, {}, nullptr, error);
    }
    if (filesystem == QStringLiteral("vfat")) {
        if (targetFilesystemMiB < 512) {
            *error = QObject::tr("FAT32 partitions cannot be shrunk below 512 MiB.");
            return false;
        }
        return runPath(QStringLiteral("fatresize"),
            {QStringLiteral("--size"), QStringLiteral("%1Mi").arg(targetFilesystemMiB), device},
            {}, nullptr, error);
    }
    if (filesystem == QStringLiteral("swap"))
        return true;
    if (filesystem != QStringLiteral("btrfs")) {
        *error = QObject::tr("This existing filesystem cannot be resized by Squiddy.");
        return false;
    }

    QTemporaryDir mountPoint(QStringLiteral("/run/squiddy-resize-XXXXXX"));
    if (!mountPoint.isValid()) {
        *error = QObject::tr("Could not create a temporary filesystem mount point.");
        return false;
    }
    if (!runPath(QStringLiteral("mount"), {device, mountPoint.path()}, {}, nullptr, error))
        return false;
    QString showOutput;
    bool success = runPath(QStringLiteral("btrfs"),
        {QStringLiteral("filesystem"), QStringLiteral("show"), QStringLiteral("--raw"), mountPoint.path()},
        {}, &showOutput, error);
    static const QRegularExpression singleDevice(QStringLiteral("(?m)^\\s*Total devices\\s+1\\s*$"));
    static const QRegularExpression deviceSizePattern(
        QStringLiteral("(?m)^\\s*devid\\s+1\\s+size\\s+(\\d+)\\s+used\\s+"));
    const auto deviceSizeMatch = deviceSizePattern.match(showOutput);
    bool deviceSizeOk = false;
    const quint64 deviceSize = deviceSizeMatch.captured(1).toULongLong(&deviceSizeOk);
    if (success && (!singleDevice.match(showOutput).hasMatch() || !deviceSizeOk)) {
        *error = QObject::tr("Only a verified single-device Btrfs filesystem can be shrunk by Squiddy.");
        success = false;
    }
    if (success && deviceSize > targetFilesystemMiB * (1024ULL * 1024)) {
        success = runPath(QStringLiteral("btrfs"),
            {QStringLiteral("filesystem"), QStringLiteral("resize"),
             QStringLiteral("%1M").arg(targetFilesystemMiB), mountPoint.path()}, {}, nullptr, error);
    }
    QString unmountError;
    if (!runPath(QStringLiteral("umount"), {mountPoint.path()}, {}, nullptr, &unmountError)) {
        if (success)
            *error = unmountError;
        success = false;
    }
    return success;
}

bool growManualFilesystem(const QVariantMap& resizeRow, QString* error)
{
    const QString device = resizeRow.value(QStringLiteral("device")).toString();
    const QString filesystem = resizeRow.value(QStringLiteral("originalFilesystem")).toString();
    const quint64 sizeBytes = resizeRow.value(QStringLiteral("sizeBytes")).toULongLong();
    if (sizeBytes <= 64ULL * 1024 * 1024) {
        *error = QObject::tr("The resized partition is too small for filesystem metadata.");
        return false;
    }
    const quint64 targetMiB = (sizeBytes - 64ULL * 1024 * 1024) / (1024ULL * 1024);
    if (filesystem == QStringLiteral("ext2") || filesystem == QStringLiteral("ext3")
        || filesystem == QStringLiteral("ext4")) {
        return runAllowE2fsckRepair(device, error)
            && runPath(QStringLiteral("resize2fs"), {device}, {}, nullptr, error)
            && runAllowE2fsckRepair(device, error);
    }
    if (filesystem == QStringLiteral("ntfs")) {
        const QString size = QStringLiteral("%1Mi").arg(targetMiB);
        return runPath(QStringLiteral("ntfsresize"),
            {QStringLiteral("--no-action"), QStringLiteral("--size"), size, device}, {}, nullptr, error)
            && runPath(QStringLiteral("ntfsresize"),
                {QStringLiteral("--size"), size, device}, {}, nullptr, error);
    }
    if (filesystem == QStringLiteral("vfat"))
        return runPath(QStringLiteral("fatresize"),
            {QStringLiteral("--size"), QStringLiteral("%1Mi").arg(targetMiB), device}, {}, nullptr, error);
    if (filesystem == QStringLiteral("f2fs")) {
        return runPath(QStringLiteral("fsck.f2fs"), {QStringLiteral("-f"), device}, {}, nullptr, error)
            && runPath(QStringLiteral("resize.f2fs"), {device}, {}, nullptr, error)
            && runPath(QStringLiteral("fsck.f2fs"), {QStringLiteral("-f"), device}, {}, nullptr, error);
    }
    if (filesystem == QStringLiteral("xfs")) {
        QTemporaryDir mountPoint(QStringLiteral("/run/squiddy-xfs-grow-XXXXXX"));
        if (!mountPoint.isValid()) {
            *error = QObject::tr("Could not create a temporary filesystem mount point.");
            return false;
        }
        if (!runPath(QStringLiteral("mount"), {device, mountPoint.path()}, {}, nullptr, error)) return false;
        bool success = runPath(QStringLiteral("xfs_growfs"),
            {QStringLiteral("-d"), mountPoint.path()}, {}, nullptr, error);
        QString unmountError;
        if (!runPath(QStringLiteral("umount"), {mountPoint.path()}, {}, nullptr, &unmountError)) {
            if (success) *error = unmountError;
            success = false;
        }
        return success;
    }
    if (filesystem == QStringLiteral("swap"))
        return true;
    if (filesystem != QStringLiteral("btrfs")) {
        *error = QObject::tr("Squiddy cannot grow the existing %1 filesystem.").arg(filesystem);
        return false;
    }
    QTemporaryDir mountPoint(QStringLiteral("/run/squiddy-grow-XXXXXX"));
    if (!mountPoint.isValid()) {
        *error = QObject::tr("Could not create a temporary filesystem mount point.");
        return false;
    }
    if (!runPath(QStringLiteral("mount"), {device, mountPoint.path()}, {}, nullptr, error))
        return false;
    QString output;
    bool success = runPath(QStringLiteral("btrfs"),
        {QStringLiteral("filesystem"), QStringLiteral("show"), QStringLiteral("--raw"), mountPoint.path()},
        {}, &output, error);
    static const QRegularExpression singleDevice(QStringLiteral("(?m)^\\s*Total devices\\s+1\\s*$"));
    if (success && !singleDevice.match(output).hasMatch()) {
        *error = QObject::tr("Only a single-device Btrfs filesystem can be grown by Squiddy.");
        success = false;
    }
    if (success)
        success = runPath(QStringLiteral("btrfs"),
            {QStringLiteral("filesystem"), QStringLiteral("resize"), QStringLiteral("max"), mountPoint.path()},
            {}, nullptr, error);
    QString unmountError;
    if (!runPath(QStringLiteral("umount"), {mountPoint.path()}, {}, nullptr, &unmountError)) {
        if (success) *error = unmountError;
        success = false;
    }
    return success;
}

bool shrinkSharedPartition(const InstallationPlan& plan, const QVariantMap& resizeRow, QString* error)
{
    const QString disk = plan.targetDevice;
    const QString device = resizeRow.value(QStringLiteral("device")).toString();
    const QVariantMap info = SystemDiscovery::inspectTargetDisk(disk, plan.imagePath);
    QVariantMap currentPartition;
    for (const QVariant& value : info.value(QStringLiteral("partitions")).toList()) {
        const QVariantMap partition = value.toMap();
        if (partition.value(QStringLiteral("device")).toString() == device) {
            currentPartition = partition;
            break;
        }
    }
    if (currentPartition.isEmpty()
        || currentPartition.value(QStringLiteral("sizeBytes")).toULongLong()
            != resizeRow.value(QStringLiteral("originalSizeBytes")).toULongLong()
        || currentPartition.value(QStringLiteral("startSector")).toULongLong()
            != resizeRow.value(QStringLiteral("startSector")).toULongLong()
        || currentPartition.value(QStringLiteral("filesystem")).toString()
            != resizeRow.value(QStringLiteral("filesystem")).toString()) {
        *error = QObject::tr("The selected partition changed before it could be resized.");
        return false;
    }
    const quint64 reclaimBytes = resizeRow.value(QStringLiteral("reclaimBytes")).toULongLong();
    if (reclaimBytes == 0)
        return true;
    if (!shrinkSharedFilesystem(resizeRow, error))
        return false;

    const int partitionNumber = resizeRow.value(QStringLiteral("partitionNumber")).toInt();
    const quint64 sectors = resizeRow.value(QStringLiteral("sectorCount")).toULongLong();
    const QByteArray script = "size=" + QByteArray::number(sectors) + "\n";
    if (!runPath(QStringLiteral("sfdisk"),
            {disk, QStringLiteral("--no-reread"), QStringLiteral("--force"),
             QStringLiteral("--partno"), QString::number(partitionNumber)},
            script, nullptr, error))
        return false;
    return runPath(QStringLiteral("blockdev"), {QStringLiteral("--rereadpt"), disk}, {}, nullptr, error)
        && runPath(QStringLiteral("udevadm"), {QStringLiteral("settle")}, {}, nullptr, error);
}

bool activateManualPartitionTable(const QString& disk, QString* error)
{
    return runPath(QStringLiteral("udevadm"), {QStringLiteral("settle")}, {}, nullptr, error)
        && runPath(QStringLiteral("blockdev"), {QStringLiteral("--rereadpt"), disk}, {}, nullptr, error)
        && runPath(QStringLiteral("udevadm"), {QStringLiteral("settle")}, {}, nullptr, error);
}

bool writeManualPartitionTable(const QString& disk, const QString& tableId,
                               const QVariantList& layout, QString* error)
{
    QByteArray table = "label: gpt\n";
    if (!tableId.isEmpty())
        table += "label-id: " + tableId.toLatin1() + "\n";
    table += "unit: sectors\n\n";
    for (const QVariant& value : layout) {
        const QVariantMap row = value.toMap();
        if (row.value(QStringLiteral("action")).toString() == QStringLiteral("delete"))
            continue;
        const QString device = row.value(QStringLiteral("device")).toString();
        const quint64 start = row.value(QStringLiteral("startSector")).toULongLong();
        const quint64 count = row.value(QStringLiteral("sectorCount")).toULongLong();
        const QString type = row.value(QStringLiteral("plannedTypeGuid"),
            row.value(QStringLiteral("typeGuid")).toString()).toString();
        const QString name = row.value(QStringLiteral("label")).toString();
        table += device.toLatin1() + " : start=" + QByteArray::number(start)
            + ", size=" + QByteArray::number(count) + ", type=" + type.toLatin1();
        const QString uuid = row.value(QStringLiteral("uuid")).toString();
        if (!uuid.isEmpty()) table += ", uuid=" + uuid.toLatin1();
        const QString attributes = row.value(QStringLiteral("attributes")).toString();
        if (!attributes.isEmpty()) table += ", attrs=" + attributes.toLatin1();
        table += ", name=\"" + name.toUtf8() + "\"\n";
    }
    return runPath(QStringLiteral("sfdisk"),
        {QStringLiteral("--no-reread"), QStringLiteral("--no-tell-kernel"), QStringLiteral("--lock=yes"),
         QStringLiteral("--wipe"), QStringLiteral("never"), QStringLiteral("--wipe-partitions"), QStringLiteral("never"),
         QStringLiteral("--force"), disk}, table, nullptr, error)
        && activateManualPartitionTable(disk, error);
}

bool moveManualPartitions(const InstallationPlan& plan, const QString& tableId,
                          const std::vector<int>& order, QString* error)
{
    if (order.empty()) return true;
    QTemporaryDir records(QStringLiteral("/run/squiddy-move-XXXXXX"));
    if (!records.isValid()) {
        *error = QObject::tr("Could not create a directory for partition move logs and backups.");
        return false;
    }
    records.setAutoRemove(false);
    if (commandLog) commandLog(QObject::tr("Partition move logs and table backups: %1").arg(records.path()));
    QVariantList intermediate;
    for (const auto& value : plan.manualPartitionLayout) {
        auto row = value.toMap();
        if (row.value(QStringLiteral("action")).toString() == QStringLiteral("delete")
            || row.value(QStringLiteral("action")).toString() == QStringLiteral("create")
            || row.value(QStringLiteral("format")).toBool()) continue;
        row.insert(QStringLiteral("startSector"), row.value(QStringLiteral("originalStartSector")));
        row.insert(QStringLiteral("sectorCount"), QVariant::fromValue<qulonglong>(std::min(
            row.value(QStringLiteral("originalSectorCount")).toULongLong(),
            row.value(QStringLiteral("sectorCount")).toULongLong())));
        intermediate.append(row);
    }
    // Drop only partitions approved for deletion/formatting and apply shrinks.
    // No preserved source data is moved by this intermediate table write.
    if (!writeManualPartitionTable(plan.targetDevice, tableId, intermediate, error)) return false;
    for (const int number : order) {
        QVariantMap row;
        for (const auto& value : plan.manualPartitionLayout) {
            const auto candidate = value.toMap();
            if (candidate.value(QStringLiteral("partitionNumber")).toInt() == number
                && candidate.value(QStringLiteral("action")).toString() != QStringLiteral("delete")) row = candidate;
        }
        const quint64 count = std::min(row.value(QStringLiteral("originalSectorCount")).toULongLong(),
                                       row.value(QStringLiteral("sectorCount")).toULongLong());
        const auto before = SystemDiscovery::inspectTargetDisk(plan.targetDevice, plan.imagePath);
        QVariantMap source;
        for (const auto& value : before.value(QStringLiteral("partitions")).toList()) {
            if (value.toMap().value(QStringLiteral("partitionNumber")).toInt() == number) source = value.toMap();
        }
        const QString device = row.value(QStringLiteral("device")).toString();
        if (row.isEmpty() || before.value(QStringLiteral("tableId")).toString() != tableId
            || source.value(QStringLiteral("startSector")) != row.value(QStringLiteral("originalStartSector"))
            || source.value(QStringLiteral("sectorCount")).toULongLong() != count
            || source.value(QStringLiteral("uuid")) != row.value(QStringLiteral("originalUuid"))) {
            *error = QObject::tr("A kept partition changed before its data could be moved.");
            return false;
        }
        if (!LvmStorage::unusedBlockDevice(device, error)) return false;
        const QString prefix = records.path() + QStringLiteral("/partition-") + QString::number(number);
        const QByteArray script = "start=" + QByteArray::number(row.value(QStringLiteral("startSector")).toULongLong())
            + ", size=" + QByteArray::number(count) + "\n";
        if (commandLog) commandLog(QObject::tr("Moving kept partition %1 to sector %2")
            .arg(device).arg(row.value(QStringLiteral("startSector")).toULongLong()));
        if (!runPath(QStringLiteral("sfdisk"),
                {QStringLiteral("--no-reread"), QStringLiteral("--no-tell-kernel"), QStringLiteral("--lock=yes"),
                 QStringLiteral("--wipe"), QStringLiteral("never"), QStringLiteral("--wipe-partitions"), QStringLiteral("never"),
                 QStringLiteral("--force"), QStringLiteral("--backup"), QStringLiteral("--backup-file"), prefix + QStringLiteral(".table"),
                 QStringLiteral("--move-data=") + prefix + QStringLiteral(".move"), QStringLiteral("--move-use-fsync"),
                 QStringLiteral("--partno"), QString::number(number), plan.targetDevice}, script, nullptr, error)
            || !activateManualPartitionTable(plan.targetDevice, error)) return false;
        const auto after = SystemDiscovery::inspectTargetDisk(plan.targetDevice, plan.imagePath);
        QVariantMap moved;
        for (const auto& value : after.value(QStringLiteral("partitions")).toList()) {
            if (value.toMap().value(QStringLiteral("partitionNumber")).toInt() == number) moved = value.toMap();
        }
        if (after.value(QStringLiteral("tableId")).toString() != tableId
            || moved.value(QStringLiteral("startSector")) != row.value(QStringLiteral("startSector"))
            || moved.value(QStringLiteral("sectorCount")).toULongLong() != count
            || moved.value(QStringLiteral("uuid")) != row.value(QStringLiteral("originalUuid"))) {
            *error = QObject::tr("The moved partition does not match the approved position.");
            return false;
        }
    }
    return true;
}

bool applyManualPartitionLayout(const InstallationPlan& plan, QString* error)
{
    const QVariantMap current = SystemDiscovery::inspectTargetDisk(plan.targetDevice, plan.imagePath);
    if (plan.manualPartitionLayout.isEmpty()) {
        *error = QObject::tr("The staged manual partition table is unavailable.");
        return false;
    }
    const QString tableId = current.value(QStringLiteral("tableId")).toString();
    if (!current.value(QStringLiteral("gpt")).toBool()
        && std::any_of(plan.manualPartitionLayout.cbegin(), plan.manualPartitionLayout.cend(), [](const QVariant& value) {
            return value.toMap().value(QStringLiteral("action")).toString() != QStringLiteral("create");
        })) {
        *error = QObject::tr("Only new partitions can be staged for a new GPT partition table.");
        return false;
    }
    std::vector<ManualPartitionGeometry> preserved;
    for (const auto& value : plan.manualPartitionLayout) {
        const auto row = value.toMap();
        if (row.value(QStringLiteral("action")).toString() == QStringLiteral("delete")
            || row.value(QStringLiteral("action")).toString() == QStringLiteral("create")
            || row.value(QStringLiteral("format")).toBool()) continue;
        preserved.push_back({row.value(QStringLiteral("partitionNumber")).toInt(),
            row.value(QStringLiteral("originalStartSector")).toULongLong(),
            row.value(QStringLiteral("originalSectorCount")).toULongLong(),
            row.value(QStringLiteral("startSector")).toULongLong(),
            row.value(QStringLiteral("sectorCount")).toULongLong()});
    }
    std::vector<int> order;
    if (!planManualPartitionMoves(preserved, &order)) {
        *error = QObject::tr("The kept partitions cannot be moved without overwriting other kept data.");
        return false;
    }
    if (!formatsRole(plan, QStringLiteral("/"))) {
        const QString device = rowForRole(plan, QStringLiteral("/")).value(QStringLiteral("device")).toString();
        QTemporaryDir probe(QStringLiteral("/run/squiddy-root-XXXXXX"));
        if (!probe.isValid()) {
            *error = QObject::tr("Could not create a temporary filesystem mount point.");
            return false;
        }
        // Kept manual roots are XFS. Avoid journal replay during inspection.
        if (!runPath(QStringLiteral("mount"), {QStringLiteral("-t"), QStringLiteral("xfs"),
                QStringLiteral("-o"), QStringLiteral("ro,norecovery,nosuid,nodev,noexec,nosymfollow"),
                device, probe.path()}, {}, nullptr, error))
            return false;

        bool installed = false;
        bool inspected = true;
        for (const char* marker : {"etc/os-release", "usr/lib/os-release", "etc/fstab"}) {
            const QByteArray path = QFile::encodeName(probe.filePath(QString::fromLatin1(marker)));
            struct stat info {};
            if (::lstat(path.constData(), &info) == 0) {
                installed = true;
                break;
            }
            if (errno != ENOENT) {
                inspected = false;
                break;
            }
        }
        if (!runPath(QStringLiteral("umount"), {probe.path()}, {}, nullptr, error)) {
            probe.setAutoRemove(false);
            return false;
        }
        if (!inspected) {
            *error = QObject::tr("Could not inspect %1 for an existing operating system.").arg(device);
            return false;
        }
        if (installed) {
            *error = QObject::tr("An operating system was detected on %1. Select Format for the root partition (/) in the partition editor. Formatting erases all data on that partition.").arg(device);
            return false;
        }
    }
    for (const QVariant& value : plan.manualPartitionLayout) {
        const QVariantMap row = value.toMap();
        if (row.value(QStringLiteral("tableId")).toString() != tableId) {
            *error = QObject::tr("The target partition table changed after the editor was opened.");
            return false;
        }
        if (row.value(QStringLiteral("action")).toString() == QStringLiteral("resize")
            && row.value(QStringLiteral("sectorCount")).toULongLong()
                < row.value(QStringLiteral("originalSectorCount")).toULongLong()
            && !row.value(QStringLiteral("format")).toBool()) {
            QVariantMap resizeRow = row;
            resizeRow.insert(QStringLiteral("filesystem"), row.value(QStringLiteral("originalFilesystem")));
            resizeRow.insert(QStringLiteral("sizeBytes"), row.value(QStringLiteral("sectorCount")).toULongLong()
                * plan.logicalBlockSize);
            if (!shrinkSharedFilesystem(resizeRow, error))
                return false;
        }
    }

    if (!moveManualPartitions(plan, tableId, order, error)
        || !writeManualPartitionTable(plan.targetDevice, tableId, plan.manualPartitionLayout, error)) return false;
    for (const QVariant& value : plan.manualPartitionLayout) {
        const QVariantMap row = value.toMap();
        if (row.value(QStringLiteral("action")).toString() == QStringLiteral("create")
            && !runPath(QStringLiteral("wipefs"), {QStringLiteral("--all"), QStringLiteral("--force"),
                row.value(QStringLiteral("device")).toString()}, {}, nullptr, error))
            return false;
        if (row.value(QStringLiteral("action")).toString() == QStringLiteral("resize")
            && row.value(QStringLiteral("sectorCount")).toULongLong()
                > row.value(QStringLiteral("originalSectorCount")).toULongLong()
            && !row.value(QStringLiteral("format")).toBool()
            && !growManualFilesystem(row, error))
            return false;
    }
    return true;
}

bool createPartitions(const InstallationPlan& plan, QString* error)
{
    if (!plan.acknowledgeDiskErasure || (plan.partitioningMode == PartitioningMode::Lvm
            ? !SystemDiscovery::isSuitableLvmBootDisk(plan.targetDevice)
            : !SystemDiscovery::isSuitableTargetDisk(plan.targetDevice, plan.imagePath))) {
        *error = QObject::tr("The approved target disk is no longer suitable for installation.");
        return false;
    }
    const StoragePreflightResult current = SystemDiscovery::preflightStorage(
        plan.targetDevice, plan.imagePath,
        plan.imageFormat == ImageFormat::DwarFS ? QStringLiteral("DwarFS") : QStringLiteral("SquashFS"),
        plan.swapChoice == SwapChoice::None ? QStringLiteral("None")
            : plan.swapChoice == SwapChoice::Suspend ? QStringLiteral("Suspend")
            : plan.swapChoice == SwapChoice::File ? QStringLiteral("File") : QStringLiteral("Small"),
        plan.partitions.at(0).encrypted, plan.partitions.at(1).encrypted,
        plan.partitions.at(2).encrypted, plan.encryptSwap, plan.encryptLvm,
        plan.partitioningMode == PartitioningMode::AutomatedLvm ? QStringLiteral("lvm-automated")
            : plan.partitioningMode == PartitioningMode::Automated ? QStringLiteral("automated")
            : (plan.partitioningMode == PartitioningMode::Shared ? QStringLiteral("share")
                : (plan.partitioningMode == PartitioningMode::Lvm ? QStringLiteral("lvm") : QStringLiteral("manual"))),
        plan.manualAssignments, plan.manualPartitionLayout, plan.partitionLabels, plan.partitionSizesMiB,
        plan.sharedSpaceMiB, plan.sharedSpaceStartSector, plan.sharedResizeDevice);
    if (!current.valid || current.layout != plan.storageLayout
        || current.diskBytes != plan.targetDiskBytes || current.logicalBlockSize != plan.logicalBlockSize) {
        *error = QObject::tr("The selected disk no longer matches the approved storage preflight.");
        return false;
    }

    // Existing logical volumes and the ESP are reused without editing any partition table.
    if (plan.partitioningMode == PartitioningMode::Lvm) return true;
    if (plan.partitioningMode == PartitioningMode::Manual)
        return applyManualPartitionLayout(plan, error);
    if (plan.partitioningMode == PartitioningMode::Shared && !plan.sharedResizeDevice.isEmpty()) {
        for (const QVariant& value : plan.storageLayout) {
            const QVariantMap row = value.toMap();
            if (row.value(QStringLiteral("action")).toString() == QStringLiteral("resize")
                && row.value(QStringLiteral("device")).toString() == plan.sharedResizeDevice
                && !shrinkSharedPartition(plan, row, error))
                return false;
        }
    }
    QByteArray table = (plan.partitioningMode == PartitioningMode::Automated
        || plan.partitioningMode == PartitioningMode::AutomatedLvm)
        ? QByteArray("label: gpt\nunit: sectors\n\n") : QByteArray("unit: sectors\n\n");
    for (const QVariant& rowValue : plan.storageLayout) {
        const QVariantMap row = rowValue.toMap();
        const int number = row.value(QStringLiteral("partitionNumber")).toInt();
        if (number <= 0 || row.value(QStringLiteral("action")).toString() != QStringLiteral("create"))
            continue;
        if (plan.partitioningMode == PartitioningMode::Shared)
            table += row.value(QStringLiteral("device")).toString().toLatin1() + " : ";
        table += "start=" + row.value(QStringLiteral("startSector")).toString().toLatin1();
        table += ", size=" + row.value(QStringLiteral("sectorCount")).toString().toLatin1();
        table += ", type=" + row.value(QStringLiteral("typeGuid")).toString().toLatin1();
        table += ", name=\"" + row.value(QStringLiteral("label")).toString().toLatin1() + "\"\n";
    }
    QStringList arguments = plan.partitioningMode == PartitioningMode::Shared
        ? QStringList{QStringLiteral("--append"), QStringLiteral("--wipe"), QStringLiteral("never"),
                      QStringLiteral("--wipe-partitions"), QStringLiteral("always"), plan.targetDevice}
        : QStringList{QStringLiteral("--wipe"), QStringLiteral("always"),
                      QStringLiteral("--wipe-partitions"), QStringLiteral("always"), plan.targetDevice};
    if (plan.partitioningMode == PartitioningMode::AutomatedLvm)
        arguments = QStringList{QStringLiteral("--no-reread"), QStringLiteral("--no-tell-kernel")} + arguments;
    return runPath(QStringLiteral("sfdisk"), arguments, table, nullptr, error);
}

bool createLvmVolumes(const InstallationPlan& plan, LvmActivationGuard* guard,
                      CryptMapperGuard* mapperGuard, QString* error)
{
    const QVariantMap disk = SystemDiscovery::inspectTargetDisk(plan.targetDevice, plan.imagePath);
    const QVariantList partitions = disk.value(QStringLiteral("partitions")).toList();
    if (!disk.value(QStringLiteral("gpt")).toBool() || partitions.size() != 2) {
        *error = QObject::tr("The created LVM disk does not match the approved GPT layout.");
        return false;
    }
    for (const auto& value : plan.storageLayout) {
        const auto expected = value.toMap();
        if (expected.value(QStringLiteral("partitionNumber")).toInt() <= 0) continue;
        const auto found = std::find_if(partitions.cbegin(), partitions.cend(), [&expected](const QVariant& entry) {
            const auto actual = entry.toMap();
            return actual.value(QStringLiteral("device")) == expected.value(QStringLiteral("device"))
                && actual.value(QStringLiteral("startSector")) == expected.value(QStringLiteral("startSector"))
                && actual.value(QStringLiteral("sectorCount")) == expected.value(QStringLiteral("sectorCount"))
                && actual.value(QStringLiteral("typeGuid")).toString().compare(
                    expected.value(QStringLiteral("typeGuid")).toString(), Qt::CaseInsensitive) == 0;
        });
        if (found == partitions.cend()) {
            *error = QObject::tr("A created LVM disk partition differs from the approved layout.");
            return false;
        }
    }
    const auto pv = rowForRole(plan, QStringLiteral("lvm-pv"));
    const QString device = pv.value(QStringLiteral("device")).toString();
    const QString group = pv.value(QStringLiteral("volumeGroup")).toString();
    if (device.isEmpty() || group.isEmpty() || !LvmStorage::unusedBlockDevice(device, error)) return false;
    const QString mapper = QStringLiteral("nx_lvm");
    if (plan.encryptLvm && QFileInfo::exists(QStringLiteral("/dev/mapper/") + mapper)) {
        *error = QObject::tr("The LUKS mapping name nx_lvm is already in use.");
        return false;
    }
    if (!runPath(QStringLiteral("wipefs"), {QStringLiteral("--all"), QStringLiteral("--force"), device}, {}, nullptr, error))
        return false;
    QString pvDevice = device;
    if (plan.encryptLvm) {
        if (!runPath(QStringLiteral("cryptsetup"), {QStringLiteral("luksFormat"), QStringLiteral("--type"),
                QStringLiteral("luks2"), QStringLiteral("--offset"),
                QString::number(LvmStorage::luksPayloadOffsetBytes / 512),
                QStringLiteral("--pbkdf"), QStringLiteral("pbkdf2"),
                QStringLiteral("--batch-mode"), QStringLiteral("--key-file"), QStringLiteral("-"), device},
                plan.encryptionPassphrase.toUtf8(), nullptr, error)
            || !runPath(QStringLiteral("cryptsetup"), {QStringLiteral("open"), QStringLiteral("--key-file"),
                QStringLiteral("-"), device, mapper}, plan.encryptionPassphrase.toUtf8(), nullptr, error))
            return false;
        mapperGuard->opened.append(mapper);
        pvDevice = QStringLiteral("/dev/mapper/") + mapper;
    }
    if (!runPath(QStringLiteral("lvm"), {QStringLiteral("pvcreate"), QStringLiteral("--yes"),
            QStringLiteral("--metadatasize"), QStringLiteral("1m"), QStringLiteral("--dataalignment"),
            QStringLiteral("1m"), pvDevice}, {}, nullptr, error)
        || !runPath(QStringLiteral("lvm"), {QStringLiteral("vgcreate"), QStringLiteral("--physicalextentsize"),
            QStringLiteral("1m"), group, pvDevice}, {}, nullptr, error)) return false;
    guard->createdGroups.append(group);
    for (const auto& value : plan.storageLayout) {
        const auto row = value.toMap();
        if (row.value(QStringLiteral("action")).toString() != QStringLiteral("create-lv")) continue;
        const QString size = QString::number(row.value(QStringLiteral("sizeBytes")).toULongLong()) + QLatin1Char('B');
        if (!runPath(QStringLiteral("lvm"), {QStringLiteral("lvcreate"), QStringLiteral("--yes"),
                QStringLiteral("--type"), QStringLiteral("linear"), QStringLiteral("--activate"), QStringLiteral("y"),
                QStringLiteral("--zero"), QStringLiteral("y"),
                QStringLiteral("--wipesignatures"), QStringLiteral("y"), QStringLiteral("--size"), size,
                QStringLiteral("--name"), row.value(QStringLiteral("logicalVolumeName")).toString(), group},
                {}, nullptr, error)) return false;
    }
    if (!runPath(QStringLiteral("udevadm"), {QStringLiteral("settle")}, {}, nullptr, error)) return false;
    const auto discovery = LvmStorage::discover();
    if (!discovery.value(QStringLiteral("error")).toString().isEmpty()) {
        *error = discovery.value(QStringLiteral("error")).toString();
        return false;
    }
    for (const auto& value : plan.storageLayout) {
        const auto expected = value.toMap();
        if (expected.value(QStringLiteral("action")).toString() != QStringLiteral("create-lv")) continue;
        QVariantMap volume;
        for (const auto& entry : discovery.value(QStringLiteral("volumes")).toList()) {
            if (entry.toMap().value(QStringLiteral("device")) == expected.value(QStringLiteral("device")))
                volume = entry.toMap();
        }
        const auto physicalVolumes = volume.value(QStringLiteral("physicalVolumes")).toList();
        if (volume.isEmpty() || volume.value(QStringLiteral("vgName")).toString() != group
            || volume.value(QStringLiteral("sizeBytes")) != expected.value(QStringLiteral("sizeBytes"))
            || physicalVolumes.size() != 1 || physicalVolumes.constFirst().toMap().value(QStringLiteral("device")).toString() != pvDevice) {
            *error = QObject::tr("A created logical volume differs from the approved LVM layout.");
            return false;
        }
        if (!LvmStorage::validateVolume(volume, true, error, plan.encryptLvm)) return false;
    }
    return true;
}

bool copyNetworkProfiles(const InstallationPlan& plan, const QString& root, QString* error)
{
    const QString sourceDirectory = QStringLiteral("/var/lib/NetworkManager");
    const QString targetDirectory = root + sourceDirectory;
    if (!QFileInfo(sourceDirectory).isDir() || !QFileInfo(targetDirectory).isDir())
        return true;

    QDirIterator files(sourceDirectory, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot);
    while (files.hasNext()) {
        const QString sourcePath = files.next();
        const QFileInfo sourceInfo = files.fileInfo();
        if (sourceInfo.isSymLink() || sourceInfo.fileName() == QStringLiteral("LTSP"))
            continue;
        const QString targetPath = targetDirectory + QLatin1Char('/') + sourceInfo.fileName();
        if (QFileInfo::exists(targetPath) || QFileInfo(targetPath).isSymLink())
            continue;
        QFile source(sourcePath);
        if (!source.open(QIODevice::ReadOnly)) {
            *error = source.errorString();
            return false;
        }
        QByteArray contents = source.readAll();
        const QByteArray oldPermission = "permissions=user:" + plan.liveSessionUser.toUtf8() + ":;";
        const QByteArray newPermission = "permissions=user:" + plan.username.toUtf8() + ":;";
        if (source.error() != QFileDevice::NoError) {
            *error = source.errorString();
            return false;
        }
        if (!plan.liveSessionUser.isEmpty())
            contents.replace(oldPermission, newPermission);
        QSaveFile target(targetPath);
        if (!target.open(QIODevice::WriteOnly)
            || !target.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
            || target.write(contents) != contents.size() || !target.commit()) {
            *error = QObject::tr("Could not save network profile %1: %2").arg(sourceInfo.fileName(), target.errorString());
            return false;
        }
    }
    return true;
}

bool applyConfig(const InstallationPlan& plan, const QString& root, const QString& espDevice,
                 const QString& rootDevice, const QString& rootLuks,
                 const QString& homeLuks, const QString& varLuks, const QString& swapLuks,
                 const QString& lvmLuks, QString* error)
{
    const QString espUuid = uuidFor(espDevice, error);
    const QString rootUuid = uuidFor(rootDevice, error);
    if (espUuid.isEmpty() || rootUuid.isEmpty()) return false;

    QString rootLuksUuid, homeUuid, varUuid, swapLuksUuid, lvmLuksUuid;
    if (!rootLuks.isEmpty()) {
        rootLuksUuid = uuidFor(rootLuks, error);
        if (rootLuksUuid.isEmpty()) return false;
    }
    if (!homeLuks.isEmpty()) {
        homeUuid = uuidFor(homeLuks, error);
        if (homeUuid.isEmpty()) return false;
    }
    if (!varLuks.isEmpty()) {
        varUuid = uuidFor(varLuks, error);
        if (varUuid.isEmpty()) return false;
    }
    if (!swapLuks.isEmpty()) {
        swapLuksUuid = uuidFor(swapLuks, error);
        if (swapLuksUuid.isEmpty()) return false;
    }
    if (!lvmLuks.isEmpty()) {
        lvmLuksUuid = uuidFor(lvmLuks, error);
        if (lvmLuksUuid.isEmpty()) return false;
    }

    QByteArray fstab;
    fstab += "UUID=" + espUuid.toLatin1() + " /boot/efi vfat umask=0077 0 1\n";
    const QByteArray rootSource = rootLuks.isEmpty()
        ? QByteArray("UUID=") + rootUuid.toLatin1()
        : QByteArray("/dev/mapper/nx_root");
    fstab += rootSource + " / xfs defaults,inode64 0 1\n";

    const QString homePartition = deviceForRole(plan, QStringLiteral("/home"));
    const QString varPartition = deviceForRole(plan, QStringLiteral("/var/lib"));
    const QString homeFilesystemUuid = !homePartition.isEmpty() && homeLuks.isEmpty()
        ? uuidFor(homePartition, error) : QString();
    const QString varFilesystemUuid = !varPartition.isEmpty() && varLuks.isEmpty()
        ? uuidFor(varPartition, error) : QString();
    if ((!homePartition.isEmpty() && homeLuks.isEmpty() && homeFilesystemUuid.isEmpty())
        || (!varPartition.isEmpty() && varLuks.isEmpty() && varFilesystemUuid.isEmpty())) return false;
    if (!homePartition.isEmpty()) {
        const QByteArray source = homeLuks.isEmpty()
            ? QByteArray("UUID=") + homeFilesystemUuid.toLatin1()
            : QByteArray("/dev/mapper/nx_home");
        fstab += source + " /home f2fs " + dataMountOptions(plan, QStringLiteral("/home")).toLatin1() + " 0 2\n";
    }
    if (!varPartition.isEmpty()) {
        const QByteArray source = varLuks.isEmpty()
            ? QByteArray("UUID=") + varFilesystemUuid.toLatin1()
            : QByteArray("/dev/mapper/nx_var_lib");
        fstab += source + " /var/lib f2fs " + dataMountOptions(plan, QStringLiteral("/var/lib")).toLatin1() + " 0 2\n";
    }

    const QString swapPartition = deviceForRole(plan, QStringLiteral("swap"));
    QString swapUuid;
    if (plan.swapChoice == SwapChoice::File) {
        fstab += "/swapfile none swap defaults 0 0\n";
    } else if (!swapPartition.isEmpty()) {
        if (swapLuks.isEmpty()) {
            swapUuid = uuidFor(swapPartition, error);
            if (swapUuid.isEmpty()) return false;
            fstab += "UUID=" + swapUuid.toLatin1() + " none swap sw,discard 0 0\n";
        } else {
            fstab += "/dev/mapper/nx_swap none swap sw,discard 0 0\n";
        }
    }
    if (!error->isEmpty() || !writeFile(root + QStringLiteral("/etc/fstab"), fstab, error)) return false;

    QByteArray unlockKey = "none";
    if (!rootLuks.isEmpty() || !lvmLuks.isEmpty()) {
        QTemporaryFile key(root + QStringLiteral("/crypto_keyfile.XXXXXX"));
        QFile entropy(QStringLiteral("/dev/urandom"));
        if (!key.open() || !entropy.open(QIODevice::ReadOnly)) {
            *error = QObject::tr("Could not create the encrypted boot key.");
            return false;
        }
        const QByteArray bytes = entropy.read(64);
        if (bytes.size() != 64 || key.write(bytes) != bytes.size() || !key.flush()) {
            *error = QObject::tr("Could not write the encrypted boot key.");
            return false;
        }
        for (const QString& device : {rootLuks, homeLuks, varLuks, swapLuks, lvmLuks}) {
            if (!device.isEmpty() && !runPath(QStringLiteral("cryptsetup"),
                    {QStringLiteral("luksAddKey"), QStringLiteral("--pbkdf"), QStringLiteral("argon2id"),
                     QStringLiteral("--key-file"), QStringLiteral("-"), device, key.fileName()},
                    plan.encryptionPassphrase.toUtf8(), nullptr, error))
                return false;
        }
        unlockKey = '/' + QFileInfo(key.fileName()).fileName().toUtf8();
        const QString hook = root + QStringLiteral("/etc/cryptsetup-initramfs/conf-hook");
        QFile settings(hook);
        if (!settings.open(QIODevice::ReadOnly)) {
            *error = QObject::tr("The encrypted boot initramfs configuration is missing.");
            return false;
        }
        const QByteArray config = settings.readAll();
        settings.close();
        if (!writeFile(hook, config + "\nKEYFILE_PATTERN=" + unlockKey + "\n", error))
            return false;
        key.setAutoRemove(false);
    }
    QByteArray crypttab;
    if (!rootLuks.isEmpty())
        crypttab += "nx_root UUID=" + rootLuksUuid.toLatin1() + " " + unlockKey + " luks,initramfs\n";
    if (!lvmLuks.isEmpty())
        crypttab += "nx_lvm UUID=" + lvmLuksUuid.toLatin1() + " " + unlockKey + " luks,initramfs\n";
    QSet<QString> configuredLvmPvs;
    if (plan.partitioningMode == PartitioningMode::Lvm) {
        for (const QVariant& value : plan.storageLayout) {
            const QVariantMap volume = value.toMap().value(QStringLiteral("logicalVolume")).toMap();
            for (const QVariant& physicalVolume : volume.value(QStringLiteral("physicalVolumes")).toList()) {
                const QString partition = LvmStorage::unlockedLuksPhysicalVolumePartition(
                    physicalVolume.toMap().value(QStringLiteral("device")).toString());
                if (partition.isEmpty() || configuredLvmPvs.contains(partition)) continue;
                const QString luksUuid = uuidFor(partition, error);
                if (luksUuid.isEmpty()) return false;
                QString mapperSuffix = luksUuid;
                mapperSuffix.remove(QLatin1Char('-'));
                crypttab += "nx_lvm_" + mapperSuffix.toLatin1() + " UUID=" + luksUuid.toLatin1()
                    + " none luks,initramfs\n";
                configuredLvmPvs.insert(partition);
            }
        }
    }
    if (!homeLuks.isEmpty()) crypttab += "nx_home UUID=" + homeUuid.toLatin1() + " " + unlockKey + " luks\n";
    if (!varLuks.isEmpty()) crypttab += "nx_var_lib UUID=" + varUuid.toLatin1() + " " + unlockKey + " luks\n";
    if (!swapLuks.isEmpty())
        crypttab += "nx_swap UUID=" + swapLuksUuid.toLatin1() + " " + unlockKey + " luks,initramfs\n";
    if (!writeFile(root + QStringLiteral("/etc/crypttab"), crypttab, error)) return false;

    QByteArray dmcrypt;
    if (!homeLuks.isEmpty())
        dmcrypt += "target=nx_home\nsource=/dev/disk/by-uuid/" + homeUuid.toLatin1() + "\n\n";
    if (!varLuks.isEmpty())
        dmcrypt += "target=nx_var_lib\nsource=/dev/disk/by-uuid/" + varUuid.toLatin1() + "\n\n";
    if (!swapLuks.isEmpty())
        dmcrypt += "target=nx_swap\nsource=/dev/disk/by-uuid/" + swapLuksUuid.toLatin1() + "\n\n";
    if (!dmcrypt.isEmpty()) {
        const QString dmcryptPath = root + QStringLiteral("/etc/conf.d/dmcrypt");
        QFile currentDmcrypt(dmcryptPath);
        QByteArray existing;
        if (currentDmcrypt.open(QIODevice::ReadOnly | QIODevice::Text))
            existing = currentDmcrypt.readAll();
        if (!writeFile(dmcryptPath, existing + dmcrypt, error)) return false;
    }

    if (plan.swapChoice == SwapChoice::Suspend) {
        QByteArray resume;
        if (!swapLuks.isEmpty())
            resume = "RESUME=/dev/mapper/nx_swap\n";
        else if (!swapUuid.isEmpty())
            resume = "RESUME=UUID=" + swapUuid.toLatin1() + "\n";
        else
            resume = "RESUME=none\n";
        if (!writeFile(root + QStringLiteral("/etc/initramfs-tools/conf.d/resume"), resume, error))
            return false;
    }

    const QString localeGen = root + QStringLiteral("/etc/locale.gen");
    QFile localeFile(localeGen);
    if (!localeFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        *error = QObject::tr("Could not read the target locale configuration.");
        return false;
    }
    QByteArray lines = localeFile.readAll();
    const QByteArray selectedLocale = plan.locale.toUtf8();
    QByteArray selectedLocalePrefix = selectedLocale;
    selectedLocalePrefix.append(' ');
    if (!lines.contains(selectedLocalePrefix))
        lines += selectedLocale + " UTF-8\n";
    else {
        const QList<QByteArray> sourceLines = lines.split('\n');
        QByteArray updated;
        for (QByteArray line : sourceLines) {
            if (line.trimmed().startsWith('#') && line.contains(selectedLocale))
                line = line.mid(1).trimmed();
            updated += line + '\n';
        }
        lines = updated;
    }
    const QByteArray localeConfiguration = "LANG=" + selectedLocale + "\n";
    if (!writeFile(localeGen, lines, error)
        || !writeFile(root + QStringLiteral("/etc/locale.conf"), localeConfiguration, error)) return false;
    const QString defaultLocale = root + QStringLiteral("/etc/default");
    if (QFileInfo(defaultLocale).isDir()
        && !writeFile(defaultLocale + QStringLiteral("/locale"), localeConfiguration, error)) return false;
    if (!chrootRun(root, {QStringLiteral("/usr/sbin/locale-gen")}, {}, error)) return false;

    const QString zoneTarget = root + QStringLiteral("/usr/share/zoneinfo/") + plan.timeZone;
    if (!QFileInfo(zoneTarget).isFile()) {
        *error = QObject::tr("The selected time zone is not present in the installed image.");
        return false;
    }
    const QString localtime = root + QStringLiteral("/etc/localtime");
    QFile::remove(localtime);
    const QByteArray zoneLink = (QStringLiteral("/usr/share/zoneinfo/") + plan.timeZone).toLocal8Bit();
    if (::symlink(zoneLink.constData(), QFile::encodeName(localtime).constData()) != 0) {
        *error = QObject::tr("Could not set the selected time zone.");
        return false;
    }
    if (!copyNetworkProfiles(plan, root, error)) return false;
    const QString resolver = QStringLiteral("/etc/resolv.conf");
    if (QFileInfo::exists(resolver)
        && !runPath(QStringLiteral("cp"), {QStringLiteral("-P"), QStringLiteral("--remove-destination"),
                    resolver, root + resolver}, {}, nullptr, error))
        return false;
    if (!writeFile(root + QStringLiteral("/etc/hostname"), plan.hostname.toUtf8() + '\n', error)
        || !writeFile(root + QStringLiteral("/etc/adjtime"), "0.0 0 0.0\n0\nUTC\n", error)
        || !writeFile(root + QStringLiteral("/etc/hosts"),
            "127.0.0.1 localhost\n127.0.1.1 " + plan.hostname.toUtf8() + "\n::1 localhost ip6-localhost ip6-loopback\n", error)) return false;

    QByteArray xorg = "Section \"InputClass\"\n    Identifier \"system-keyboard\"\n    MatchIsKeyboard \"on\"\n    Option \"XkbLayout\" \"" + plan.keyboardLayout.toUtf8() + "\"\n";
    if (!plan.keyboardVariant.isEmpty()) xorg += "    Option \"XkbVariant\" \"" + plan.keyboardVariant.toUtf8() + "\"\n";
    if (!plan.keyboardModel.isEmpty()) xorg += "    Option \"XkbModel\" \"" + plan.keyboardModel.toUtf8() + "\"\n";
    if (!plan.keyboardOptions.isEmpty()) xorg += "    Option \"XkbOptions\" \"" + plan.keyboardOptions.toUtf8() + "\"\n";
    xorg += "EndSection\n";
    if (!QDir().mkpath(root + QStringLiteral("/etc/X11/xorg.conf.d"))
        || !writeFile(root + QStringLiteral("/etc/X11/xorg.conf.d/00-keyboard.conf"), xorg, error)) return false;

    QStringList groups = plan.userGroups;
    groups.removeDuplicates();
    if (!chrootRun(root, {QStringLiteral("/usr/sbin/useradd"), QStringLiteral("--create-home"),
            QStringLiteral("--shell"), plan.userShell, QStringLiteral("--groups"), groups.join(QLatin1Char(',')),
            QStringLiteral("--comment"), plan.fullName, plan.username}, {}, error)) return false;
    QString passwordHash;
    if (!runPath(QStringLiteral("openssl"), {QStringLiteral("passwd"), QStringLiteral("-6"),
            QStringLiteral("-stdin")}, plan.userPassword.toUtf8() + '\n', &passwordHash, error)) return false;
    if (!chrootRun(root, {QStringLiteral("/usr/sbin/chpasswd"), QStringLiteral("--encrypted")},
                   plan.username.toUtf8() + ':' + passwordHash.toLatin1() + '\n', error)) return false;

    const QString greetd = root + QStringLiteral("/etc/greetd/config.toml");
    QFile greetdFile(greetd);
    if (!greetdFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        *error = QObject::tr("Could not read greetd configuration.");
        return false;
    }
    QString config = QString::fromUtf8(greetdFile.readAll());
    const auto setTomlValue = [&config](const QString& section, const QString& key, const QString& value) {
        const QString expression = QStringLiteral("(?ms)(^\\[%1\\]\\s*.*?^\\s*%2\\s*=\\s*)[^\\n]*(?=\\n|$)")
            .arg(QRegularExpression::escape(section), QRegularExpression::escape(key));
        const QRegularExpression re(expression);
        if (re.match(config).hasMatch())
            config.replace(re, QStringLiteral("\\1%1").arg(value));
    };
    setTomlValue(QStringLiteral("terminal"), QStringLiteral("vt"), QStringLiteral("7"));
    setTomlValue(QStringLiteral("default_session"), QStringLiteral("command"),
        QStringLiteral("\"greetd-hyprland --config /var/lib/greetd/.config/hypr/hyprland.lua\""));
    const QRegularExpression initialSession(QStringLiteral("(?ms)^\\[initial_session\\]\\s*.*?(?=^\\[|\\z)"));
    config.remove(initialSession);
    if (plan.automaticLogin) {
        config += QStringLiteral("\n[initial_session]\ncommand = \"/usr/bin/env NWSM_REQUIRED_VARS=HYPRLAND_INSTANCE_SIGNATURE /usr/bin/nwsm -- /usr/bin/start-hyprland > /dev/null 2>&1\"\nuser = \"%1\"\n").arg(plan.username);
    }
    if (!writeFile(greetd, config.toUtf8(), error)) return false;

    return true;
}

} // namespace

bool InstallationExecutor::execute(const InstallationPlan& plan, const ProgressCallback& progress,
                                   QString* error, const std::function<bool()>& stopRequested,
                                   const LogCallback& log)
{
    const auto previousLog = commandLog;
    const auto restoreLog = qScopeGuard([previousLog] { commandLog = previousLog; });
    commandLog = log;
    const auto stopped = [&] {
        if (!stopRequested || !stopRequested()) return false;
        *error = QObject::tr("Installation stopped. The target may be incomplete and may not boot.");
        return true;
    };
    const auto report = [&progress](int percent, const QString& phase, const QString& detail) {
        if (progress) progress({percent, phase, detail});
    };
    if (!plan.acknowledgeDiskErasure || plan.debugOnly || plan.partitions.size() != 3) {
        *error = QObject::tr("The plan is not eligible for real installation.");
        return false;
    }
    const QString disk = QFileInfo(plan.targetDevice).canonicalFilePath();
    if (disk.isEmpty() || disk != plan.targetDevice) {
        *error = QObject::tr("The target disk path changed after authorization.");
        return false;
    }
    if (plan.encryptLvm && QFileInfo::exists(QStringLiteral("/dev/mapper/nx_lvm"))) {
        *error = QObject::tr("The LUKS mapping name nx_lvm became unavailable after authorization.");
        return false;
    }

    const QVariantMap originalDiskInfo = plan.partitioningMode == PartitioningMode::Shared
        ? SystemDiscovery::inspectTargetDisk(disk, plan.imagePath) : QVariantMap{};
    if (plan.partitioningMode == PartitioningMode::Shared
        && !originalDiskInfo.value(QStringLiteral("gpt")).toBool()) {
        *error = QObject::tr("The existing GPT partition table could not be verified.");
        return false;
    }
    const QVariantList originalPartitions = originalDiskInfo.value(QStringLiteral("partitions")).toList();
    if (stopped()) return false;
    report(2, QObject::tr("Preparing storage"), QObject::tr("Applying the approved storage plan…"));
    const bool lvmMode = plan.partitioningMode == PartitioningMode::Lvm;
    if (!lvmMode && !runPath(QStringLiteral("swapoff"), {QStringLiteral("--all")}, {}, nullptr, error))
        return false;
    if (!createPartitions(plan, error)) return false;
    CryptMapperGuard mapperGuard;
    LvmActivationGuard lvmGuard;
    if (lvmMode) {
        for (const auto& value : plan.storageLayout) {
            const auto volume = value.toMap().value(QStringLiteral("logicalVolume")).toMap();
            if (volume.isEmpty()) continue;
            if (!LvmStorage::validateVolume(volume, false, error)) return false;
            if (!QFileInfo::exists(volume.value(QStringLiteral("device")).toString())) {
                const QString uuid = volume.value(QStringLiteral("lvUuid")).toString();
                if (!runPath(QStringLiteral("lvm"), {QStringLiteral("lvchange"), QStringLiteral("--activate"),
                        QStringLiteral("y"), QStringLiteral("--activationmode"), QStringLiteral("complete"),
                        QStringLiteral("--select"), QStringLiteral("lv_uuid=") + uuid}, {}, nullptr, error))
                    return false;
                lvmGuard.activated.append(uuid);
            }
        }
        if (!runPath(QStringLiteral("udevadm"), {QStringLiteral("settle")}, {}, nullptr, error)) return false;
        const auto discovery = LvmStorage::discover();
        if (!discovery.value(QStringLiteral("error")).toString().isEmpty()) {
            *error = discovery.value(QStringLiteral("error")).toString();
            return false;
        }
        for (const auto& value : plan.storageLayout) {
            const auto row = value.toMap();
            const auto expected = row.value(QStringLiteral("logicalVolume")).toMap();
            if (expected.isEmpty()) {
                QVariantMap actualEsp;
                QString tableId;
                for (const auto& diskValue : discovery.value(QStringLiteral("bootDisks")).toList()) {
                    const auto observedDisk = diskValue.toMap();
                    if (observedDisk.value(QStringLiteral("device")).toString() != disk) continue;
                    tableId = observedDisk.value(QStringLiteral("tableId")).toString();
                    for (const auto& partition : observedDisk.value(QStringLiteral("partitions")).toList()) {
                        if (partition.toMap().value(QStringLiteral("device")) == row.value(QStringLiteral("device")))
                            actualEsp = partition.toMap();
                    }
                }
                if (actualEsp.isEmpty() || tableId != row.value(QStringLiteral("tableId")).toString()
                    || actualEsp.value(QStringLiteral("uuid")) != row.value(QStringLiteral("partitionUuid"))
                    || actualEsp.value(QStringLiteral("startSector")) != row.value(QStringLiteral("startSector"))
                    || actualEsp.value(QStringLiteral("sizeBytes")) != row.value(QStringLiteral("sizeBytes"))
                    || actualEsp.value(QStringLiteral("filesystem")).toString() != QStringLiteral("vfat")) {
                    *error = QObject::tr("The selected EFI System Partition changed after authorization.");
                    return false;
                }
                if (!LvmStorage::unusedBlockDevice(row.value(QStringLiteral("device")).toString(), error)) return false;
                continue;
            }
            QVariantMap current;
            for (const auto& candidate : discovery.value(QStringLiteral("volumes")).toList()) {
                if (candidate.toMap().value(QStringLiteral("lvUuid")) == expected.value(QStringLiteral("lvUuid")))
                    current = candidate.toMap();
            }
            if (current != expected) {
                *error = QObject::tr("A selected logical volume or its backing devices changed after authorization.");
                return false;
            }
            if (!LvmStorage::validateVolume(current, true, error)) return false;
        }
    }
    if (plan.partitioningMode != PartitioningMode::Manual && !lvmMode) {
        if (plan.partitioningMode == PartitioningMode::AutomatedLvm
            && !runPath(QStringLiteral("udevadm"), {QStringLiteral("settle")}, {}, nullptr, error)) return false;
        if (!runPath(QStringLiteral("blockdev"), {QStringLiteral("--rereadpt"), disk}, {}, nullptr, error)
            || !runPath(QStringLiteral("udevadm"), {QStringLiteral("settle")}, {}, nullptr, error)) return false;
    }

    if (plan.partitioningMode == PartitioningMode::AutomatedLvm
        && !createLvmVolumes(plan, &lvmGuard, &mapperGuard, error))
        return false;

    const QString esp = deviceForRole(plan, QStringLiteral("/boot/efi"));
    const QString rootPartition = deviceForRole(plan, QStringLiteral("/"));
    const bool encryptRoot = rowForRole(plan, QStringLiteral("/"))
        .value(QStringLiteral("encrypted")).toBool();
    const QString rootDevice = encryptRoot ? QStringLiteral("/dev/mapper/nx_root") : rootPartition;
    const QString homePartition = deviceForRole(plan, QStringLiteral("/home"));
    const QString varPartition = deviceForRole(plan, QStringLiteral("/var/lib"));
    const QString swapPartition = deviceForRole(plan, QStringLiteral("swap"));
    if (esp.isEmpty() || rootDevice.isEmpty()
        || (plan.partitioningMode != PartitioningMode::Manual && !lvmMode
            && (homePartition.isEmpty() || varPartition.isEmpty()))) {
        *error = QObject::tr("The approved storage plan is missing a required partition.");
        return false;
    }
    if (plan.partitioningMode == PartitioningMode::Shared) {
        const QVariantMap diskInfo = SystemDiscovery::inspectTargetDisk(disk, plan.imagePath);
        if (!diskInfo.value(QStringLiteral("gpt")).toBool()
            || diskInfo.value(QStringLiteral("tableId")) != originalDiskInfo.value(QStringLiteral("tableId"))) {
            *error = QObject::tr("The existing GPT partition table changed while adding Nitrux partitions.");
            return false;
        }
        const QVariantList actual = diskInfo.value(QStringLiteral("partitions")).toList();
        QVariantMap resizeRow;
        int createdPartitionCount = 0;
        for (const QVariant& value : plan.storageLayout) {
            const QVariantMap row = value.toMap();
            if (row.value(QStringLiteral("action")).toString() == QStringLiteral("resize"))
                resizeRow = row;
            else if (row.value(QStringLiteral("action")).toString() == QStringLiteral("create"))
                ++createdPartitionCount;
        }
        if (actual.size() != originalPartitions.size() + createdPartitionCount) {
            *error = QObject::tr("The target partition table has unexpected changes.");
            return false;
        }
        for (const QVariant& originalValue : originalPartitions) {
            const QVariantMap original = originalValue.toMap();
            const QString originalDevice = original.value(QStringLiteral("device")).toString();
            QVariantMap observed;
            for (const QVariant& actualValue : actual) {
                const QVariantMap candidate = actualValue.toMap();
                if (candidate.value(QStringLiteral("device")).toString() == originalDevice) {
                    observed = candidate;
                    break;
                }
            }
            bool preserved = !observed.isEmpty()
                && observed.value(QStringLiteral("startSector")) == original.value(QStringLiteral("startSector"))
                && observed.value(QStringLiteral("sectorCount")) == original.value(QStringLiteral("sectorCount"))
                && observed.value(QStringLiteral("typeGuid")).toString().compare(
                    original.value(QStringLiteral("typeGuid")).toString(), Qt::CaseInsensitive) == 0
                && observed.value(QStringLiteral("uuid")) == original.value(QStringLiteral("uuid"))
                && observed.value(QStringLiteral("attributes")) == original.value(QStringLiteral("attributes"))
                && observed.value(QStringLiteral("label")) == original.value(QStringLiteral("label"))
                && observed.value(QStringLiteral("filesystem")) == original.value(QStringLiteral("filesystem"));
            if (!resizeRow.isEmpty() && originalDevice == resizeRow.value(QStringLiteral("device")).toString()) {
                preserved = !observed.isEmpty()
                    && observed.value(QStringLiteral("startSector")) == resizeRow.value(QStringLiteral("startSector"))
                    && observed.value(QStringLiteral("sectorCount")) == resizeRow.value(QStringLiteral("sectorCount"))
                    && observed.value(QStringLiteral("typeGuid")).toString().compare(
                        resizeRow.value(QStringLiteral("typeGuid")).toString(), Qt::CaseInsensitive) == 0
                    && observed.value(QStringLiteral("uuid")) == original.value(QStringLiteral("uuid"))
                    && observed.value(QStringLiteral("attributes")) == original.value(QStringLiteral("attributes"))
                    && observed.value(QStringLiteral("label")) == original.value(QStringLiteral("label"))
                    && observed.value(QStringLiteral("filesystem")) == original.value(QStringLiteral("filesystem"));
            }
            if (!preserved) {
                *error = QObject::tr("An existing partition changed beyond the approved resize operation.");
                return false;
            }
        }
        for (const QVariant& value : plan.storageLayout) {
            const QVariantMap row = value.toMap();
            if (row.value(QStringLiteral("action")).toString() != QStringLiteral("create"))
                continue;
            bool found = false;
            for (const QVariant& entry : actual) {
                const QVariantMap observed = entry.toMap();
                if (observed.value(QStringLiteral("device")) == row.value(QStringLiteral("device"))
                    && observed.value(QStringLiteral("startSector")) == row.value(QStringLiteral("startSector"))
                    && observed.value(QStringLiteral("sectorCount")) == row.value(QStringLiteral("sectorCount"))
                    && observed.value(QStringLiteral("typeGuid")).toString().compare(
                        row.value(QStringLiteral("typeGuid")).toString(), Qt::CaseInsensitive) == 0
                    && observed.value(QStringLiteral("label")) == row.value(QStringLiteral("label"))) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                *error = QObject::tr("The created partitions do not match the approved layout.");
                return false;
            }
        }
    } else if (plan.partitioningMode == PartitioningMode::Manual) {
        const QVariantMap diskInfo = SystemDiscovery::inspectTargetDisk(disk, plan.imagePath);
        const QVariantList actual = diskInfo.value(QStringLiteral("partitions")).toList();
        int expectedCount = 0;
        for (const QVariant& value : plan.manualPartitionLayout) {
            const QVariantMap row = value.toMap();
            if (row.value(QStringLiteral("action")).toString() == QStringLiteral("delete"))
                continue;
            ++expectedCount;
            const QString device = row.value(QStringLiteral("device")).toString();
            QVariantMap observed;
            for (const QVariant& actualValue : actual) {
                const QVariantMap candidate = actualValue.toMap();
                if (candidate.value(QStringLiteral("device")).toString() == device) {
                    observed = candidate;
                    break;
                }
            }
            const QString expectedType = row.value(QStringLiteral("plannedTypeGuid"),
                row.value(QStringLiteral("typeGuid")).toString()).toString();
            if (observed.isEmpty()
                || observed.value(QStringLiteral("startSector")).toULongLong()
                    != row.value(QStringLiteral("startSector")).toULongLong()
                || observed.value(QStringLiteral("sectorCount")).toULongLong()
                    != row.value(QStringLiteral("sectorCount")).toULongLong()
                || observed.value(QStringLiteral("typeGuid")).toString().compare(expectedType, Qt::CaseInsensitive) != 0
                || observed.value(QStringLiteral("label")).toString() != row.value(QStringLiteral("label")).toString()
                || (!row.value(QStringLiteral("uuid")).toString().isEmpty()
                    && observed.value(QStringLiteral("uuid")).toString() != row.value(QStringLiteral("uuid")).toString())
                || (!row.value(QStringLiteral("uuid")).toString().isEmpty()
                    && observed.value(QStringLiteral("attributes")) != row.value(QStringLiteral("attributes")))) {
                *error = QObject::tr("The applied partition table does not match the reviewed manual layout.");
                return false;
            }
        }
        if (actual.size() != expectedCount) {
            *error = QObject::tr("The applied partition count does not match the reviewed manual layout.");
            return false;
        }
    }
    const bool encryptHome = rowForRole(plan, QStringLiteral("/home"))
        .value(QStringLiteral("encrypted")).toBool();
    const bool encryptVarLib = rowForRole(plan, QStringLiteral("/var/lib"))
        .value(QStringLiteral("encrypted")).toBool();
    const bool encryptSwap = plan.encryptSwap && !swapPartition.isEmpty();
    const QString homeDevice = encryptHome ? QStringLiteral("/dev/mapper/nx_home") : homePartition;
    const QString varDevice = encryptVarLib ? QStringLiteral("/dev/mapper/nx_var_lib") : varPartition;
    const QString swapDevice = encryptSwap ? QStringLiteral("/dev/mapper/nx_swap") : swapPartition;

    if (stopped()) return false;
    report(8, QObject::tr("Formatting filesystems"), QObject::tr("Creating the EFI and encrypted filesystems…"));
    const QString fatFormatter = QStandardPaths::findExecutable(QStringLiteral("mkfs.fat"));
    const QString vfatFormatter = fatFormatter.isEmpty()
        ? QStandardPaths::findExecutable(QStringLiteral("mkfs.vfat")) : fatFormatter;
    if (!lvmMode && formatsRole(plan, QStringLiteral("/boot/efi")) && (vfatFormatter.isEmpty()
        || !run(vfatFormatter, {QStringLiteral("-F"), QStringLiteral("32"),
            QStringLiteral("-n"), labelForRole(plan, QStringLiteral("/boot/efi")), esp}, {}, nullptr, error)))
        return false;

    const QString passphrase = plan.encryptionPassphrase;
    const auto openEncrypted = [&](bool encrypted, const QString& partition, const QString& mapper) -> bool {
        if (!encrypted)
            return true;
        const QString pbkdf = partition == rootPartition
            ? QStringLiteral("pbkdf2") : QStringLiteral("argon2id");
        if (!runPath(QStringLiteral("cryptsetup"), {QStringLiteral("luksFormat"), QStringLiteral("--type"),
                QStringLiteral("luks2"), QStringLiteral("--pbkdf"), pbkdf,
                QStringLiteral("--batch-mode"), QStringLiteral("--key-file"), QStringLiteral("-"), partition},
                passphrase.toUtf8(), nullptr, error)) return false;
        if (!runPath(QStringLiteral("cryptsetup"), {QStringLiteral("open"), QStringLiteral("--key-file"),
                QStringLiteral("-"), partition, QFileInfo(mapper).fileName()},
                passphrase.toUtf8(), nullptr, error)) return false;
        mapperGuard.opened.append(QFileInfo(mapper).fileName());
        return true;
    };
    if (formatsRole(plan, QStringLiteral("/"))
        && (!openEncrypted(encryptRoot, rootPartition, rootDevice)
            || !runPath(QStringLiteral("mkfs.xfs"), {QStringLiteral("-f"), QStringLiteral("-L"),
                labelForRole(plan, QStringLiteral("/")), rootDevice}, {}, nullptr, error)))
        return false;

    const auto setupF2fs = [&](bool encrypted, const QString& partition, const QString& mapper,
                               const QString& role) -> bool {
        if (!formatsRole(plan, role))
            return true;
        const QString label = labelForRole(plan, role);
        return openEncrypted(encrypted, partition, mapper)
            && runPath(QStringLiteral("mkfs.f2fs"), {QStringLiteral("-f"), QStringLiteral("-O"),
                QStringLiteral("compression"), QStringLiteral("-l"), label,
                encrypted ? mapper : partition}, {}, nullptr, error);
    };
    if ((!homePartition.isEmpty()
            && !setupF2fs(encryptHome, homePartition, homeDevice, QStringLiteral("/home")))
        || (!varPartition.isEmpty()
            && !setupF2fs(encryptVarLib, varPartition, varDevice, QStringLiteral("/var/lib")))
        || (encryptSwap && formatsRole(plan, QStringLiteral("swap"))
            && !openEncrypted(true, swapPartition, swapDevice)))
        return false;
    if (!swapPartition.isEmpty()
        && formatsRole(plan, QStringLiteral("swap"))
        && !runPath(QStringLiteral("mkswap"), {QStringLiteral("-L"),
            labelForRole(plan, QStringLiteral("swap")), swapDevice}, {}, nullptr, error))
        return false;

    QTemporaryDir target(QStringLiteral("/run/squiddy-target-XXXXXX"));
    target.setAutoRemove(false);
    if (!target.isValid()) {
        *error = QObject::tr("Could not create a temporary installation mount directory.");
        return false;
    }
    const QString root = target.path();
    QList<MountRecord> mounts;
    bool success = false;
    do {
        if (stopped()) break;
        report(15, QObject::tr("Mounting target"), QObject::tr("Mounting the new filesystems…"));
        if (!mountDevice(rootDevice, root, {QStringLiteral("defaults,inode64")}, &mounts, error)) break;
        if (!QDir().mkpath(root + QStringLiteral("/home")) || !QDir().mkpath(root + QStringLiteral("/var/lib"))) {
            *error = QObject::tr("Could not create filesystem mount points."); break;
        }
        if ((!homeDevice.isEmpty() && !mountDevice(homeDevice, root + QStringLiteral("/home"),
                {dataMountOptions(plan, QStringLiteral("/home"))}, &mounts, error))
            || (!varDevice.isEmpty() && !mountDevice(varDevice, root + QStringLiteral("/var/lib"),
                {dataMountOptions(plan, QStringLiteral("/var/lib"))}, &mounts, error))
            || !mountDevice(esp, root + QStringLiteral("/boot/efi"), {QStringLiteral("umask=0077")}, &mounts, error)) break;

        if (stopped()) break;
        report(22, QObject::tr("Installing base system"), QObject::tr("Extracting the Nitrux image…"));
        bool extracted = false;
        if (plan.imageFormat == ImageFormat::SquashFS)
            extracted = runPath(QStringLiteral("unsquashfs"), {QStringLiteral("-f"), QStringLiteral("-d"), root, plan.imagePath}, {}, nullptr, error);
        else
            extracted = runPath(QStringLiteral("dwarfsextract"), {QStringLiteral("-i"), plan.imagePath,
                        QStringLiteral("-o"), root}, {}, nullptr, error);
        if (!extracted) break;
        const bool encryptedExistingLvm = lvmMode && std::any_of(plan.storageLayout.cbegin(), plan.storageLayout.cend(),
            [](const QVariant& value) {
                return value.toMap().value(QStringLiteral("logicalVolume")).toMap()
                    .value(QStringLiteral("encrypted")).toBool();
            });
        if (((lvmMode || plan.partitioningMode == PartitioningMode::AutomatedLvm)
                && (!QFileInfo(root + QStringLiteral("/usr/sbin/lvm")).isExecutable()
                    || !QFileInfo(root + QStringLiteral("/usr/share/initramfs-tools/hooks/lvm2")).isExecutable()))
            || (encryptedExistingLvm
                && !QFileInfo(root + QStringLiteral("/usr/share/initramfs-tools/hooks/cryptroot")).isExecutable())) {
            *error = QObject::tr("The installation image is missing LVM or encrypted-volume initramfs support.");
            break;
        }
        if (plan.swapChoice == SwapChoice::File) {
            if (QFileInfo::exists(root + QStringLiteral("/swapfile"))) {
                *error = QObject::tr("The image already contains /swapfile; refusing to overwrite it.");
                break;
            }
            if (!runPath(QStringLiteral("fallocate"), {QStringLiteral("-l"), QStringLiteral("512M"), root + QStringLiteral("/swapfile")}, {}, nullptr, error)
                || !runPath(QStringLiteral("chmod"), {QStringLiteral("600"), root + QStringLiteral("/swapfile")}, {}, nullptr, error)
                || !runPath(QStringLiteral("mkswap"), {root + QStringLiteral("/swapfile")}, {}, nullptr, error)) break;
        }

        if (!mountBind(QStringLiteral("/dev"), root + QStringLiteral("/dev"), &mounts, error)
            || !mountBind(QStringLiteral("/dev/pts"), root + QStringLiteral("/dev/pts"), &mounts, error)
            || !mountBind(QStringLiteral("/proc"), root + QStringLiteral("/proc"), &mounts, error)
            || !mountBind(QStringLiteral("/sys"), root + QStringLiteral("/sys"), &mounts, error)
            || !mountTmpfs(root + QStringLiteral("/run"), &mounts, error)
            || !mountBind(QStringLiteral("/run/udev"), root + QStringLiteral("/run/udev"), &mounts, error)) break;
        if (QFileInfo::exists(QStringLiteral("/sys/firmware/efi/efivars"))) {
            QDir().mkpath(root + QStringLiteral("/sys/firmware/efi/efivars"));
            if (!runPath(QStringLiteral("mount"), {QStringLiteral("-t"), QStringLiteral("efivarfs"),
                    QStringLiteral("efivarfs"), root + QStringLiteral("/sys/firmware/efi/efivars")}, {}, nullptr, error)) break;
            mounts.append({root + QStringLiteral("/sys/firmware/efi/efivars")});
        }

        if (stopped()) break;
        report(42, QObject::tr("Configuring installed system"), QObject::tr("Writing locale, keyboard, storage, and account settings…"));
        if (!applyConfig(plan, root, esp, rootDevice,
                encryptRoot ? rootPartition : QString(),
                encryptHome ? homePartition : QString(),
                encryptVarLib ? varPartition : QString(),
                encryptSwap ? swapPartition : QString(),
                plan.encryptLvm ? rowForRole(plan, QStringLiteral("lvm-pv")).value(QStringLiteral("device")).toString() : QString(),
                error)) break;
        QString hwclockError;
        if (!chrootRun(root, {QStringLiteral("/usr/sbin/hwclock"), QStringLiteral("--systohc"),
                QStringLiteral("--utc")}, {}, &hwclockError))
            chrootRun(root, {QStringLiteral("/usr/sbin/hwclock"), QStringLiteral("--systohc"),
                QStringLiteral("--utc"), QStringLiteral("--directisa")}, {}, &hwclockError);
        if (stopped()) break;
        report(61, QObject::tr("Configuring Nitrux"), QObject::tr("Selecting the kernel and generating initramfs images…"));
        if (!chrootRun(root, {QStringLiteral("/usr/bin/linker")}, {}, error)
            || !runPath(QStringLiteral("rm"), {root + QStringLiteral("/usr/bin/linker")}, {}, nullptr, error)
            || !selectKernel(root, error)
            || !chrootRun(root, {QStringLiteral("/usr/sbin/plymouth-set-default-theme"),
                QStringLiteral("bgrt")}, {}, error)
            || !writeFile(root + QStringLiteral("/etc/initramfs-tools/conf.d/nitrux-initramfs.conf"),
                          (encryptRoot || plan.encryptLvm) ? "MODULES=dep\nUMASK=0077\n" : "MODULES=dep\n", error)
            || !chrootRun(root, {QStringLiteral("/usr/sbin/update-initramfs"), QStringLiteral("-u"), QStringLiteral("-k"), QStringLiteral("all")}, {}, error)) break;
        if (QFileInfo::exists(root + QStringLiteral("/etc/init.d/gpu-vendor-check"))
            && QFileInfo::exists(root + QStringLiteral("/etc/runlevels/default/gpu-vendor-check"))) {
            QString serviceError;
            chrootRun(root, {QStringLiteral("/sbin/rc-update"), QStringLiteral("del"),
                QStringLiteral("gpu-vendor-check"), QStringLiteral("default")}, {}, &serviceError);
        }

        if (stopped()) break;
        report(72, QObject::tr("Configuring UEFI boot"), QObject::tr("Installing Nitrux signed boot files…"));
        const QString grubDefaults = root + QStringLiteral("/etc/default/grub");
        QFile grubFile(grubDefaults);
        if (!grubFile.open(QIODevice::ReadOnly | QIODevice::Text)) { *error = QObject::tr("Could not read GRUB defaults."); break; }
        QString grub = QString::fromUtf8(grubFile.readAll());
        const auto setGrubValue = [&grub](const QString& key, const QString& value) {
            const QRegularExpression re(QStringLiteral("(?m)^#?\\s*") + QRegularExpression::escape(key) + QStringLiteral("=.*$"));
            if (re.match(grub).hasMatch())
                grub.replace(re, key + QLatin1Char('=') + value);
            else
                grub += key + QLatin1Char('=') + value + QLatin1Char('\n');
        };
        setGrubValue(QStringLiteral("GRUB_DEFAULT"), QStringLiteral("\"saved\""));
        setGrubValue(QStringLiteral("GRUB_DISABLE_OS_PROBER"), QStringLiteral("false"));
        setGrubValue(QStringLiteral("GRUB_DISABLE_RECOVERY"), QStringLiteral("true"));
        setGrubValue(QStringLiteral("GRUB_DISABLE_SUBMENU"), QStringLiteral("true"));
        setGrubValue(QStringLiteral("GRUB_ENABLE_CRYPTODISK"), QStringLiteral("y"));
        setGrubValue(QStringLiteral("GRUB_RECORDFAIL_TIMEOUT"), QStringLiteral("0"));
        setGrubValue(QStringLiteral("GRUB_TERMINAL_OUTPUT"), QStringLiteral("\"gfxterm\""));
        setGrubValue(QStringLiteral("GRUB_THEME"), QStringLiteral("\"/usr/share/grub/themes/nitrux/theme.txt\""));
        setGrubValue(QStringLiteral("GRUB_TIMEOUT"), QStringLiteral("0"));
        setGrubValue(QStringLiteral("GRUB_TIMEOUT_STYLE"), QStringLiteral("\"countdown\""));
        setGrubValue(QStringLiteral("GRUB_CMDLINE_LINUX_DEFAULT"), QStringLiteral("\"amd_prefcore=enabled amd_pstate=active amdgpu.cik_support=1 amdgpu.ppfeaturemask=0xffffffff amdgpu.si_support=1 apparmor=1 audit=0 fsck.mode=skip hardened_usercopy=1 init_on_free=1 intel_iommu=on intel_pstate=enable kfence=off libahci.ignore_sss=1 lsm=capability,yama,bpf,apparmor,landlock modprobe.blacklist=iTCO_wdt,sp5100_tco nosgx nvidia_drm.modeset=1 nvme_core.default_ps_max_latency_us=0 nvme_core.multipath=Y overlayroot=tmpfs:swap=1,recurse=0 page_alloc.shuffle=1 pti=on quiet radeon.cik_support=0 radeon.si_support=0 randomize_kstack_offset=1 rcu_nocbs=all rcupdate.rcu_expedited=1 slab_nomerge splash usbcore.autosuspend=-1 vdso32=1 vsyscall=none vt.global_cursor_default=0 xhci_hcd.quirks=270336 zswap.compressor=zstd zswap.enabled=1 zswap.max_pool_percent=20 zswap.zpool=zsmalloc\""));
        const QString securityTestPath = root + QStringLiteral("/etc/grub.d/11_nitrux_security_test");
        const QByteArray securityTestGenerator = R"GRUB(#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>
set -ef

options=
lsms=landlock,lockdown,yama,integrity,apparmor,bpf
for option in ${GRUB_CMDLINE_LINUX:-} ${GRUB_CMDLINE_LINUX_DEFAULT:-}; do
    case "$option" in
        lsm=*) lsms=${option#lsm=} ;;
        lockdown=*|module.sig_enforce=*|iommu.passthrough=*|intel_iommu=*|sysctl.kernel.kexec_load_disabled=*) ;;
        *) options="$options $option" ;;
    esac
done
for lsm in lockdown integrity bpf apparmor; do
    case ",$lsms," in
        *,$lsm,*) ;;
        *) lsms="${lsms:+$lsms,}$lsm" ;;
    esac
done
export GRUB_CMDLINE_LINUX="$options lsm=$lsms lockdown=integrity module.sig_enforce=1 iommu.passthrough=0 intel_iommu=on sysctl.kernel.kexec_load_disabled=1"
export GRUB_CMDLINE_LINUX_DEFAULT=
export GRUB_DISTRIBUTOR="Nitrux (EACv2)"
export GRUB_DISABLE_SUBMENU=true
export GRUB_DISABLE_RECOVERY=true
entries=$("$(dirname "$0")/10_linux")
printf '%s\n' "$entries" | sed "/^[[:space:]]*menuentry /s/'gnulinux-/'nitrux-security-test-/"
)GRUB";
        if (!writeFile(securityTestPath, securityTestGenerator, error)) break;
        if (!QFile::setPermissions(securityTestPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                | QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                | QFileDevice::ReadOther | QFileDevice::ExeOther)) {
            *error = QObject::tr("Could not make the security test boot entry generator executable.");
            break;
        }
        if (!writeFile(grubDefaults, grub.toUtf8(), error)
            || !chrootRun(root, {QStringLiteral("/usr/sbin/grub-install"), QStringLiteral("--target=x86_64-efi"),
                QStringLiteral("--efi-directory=/boot/efi"), QStringLiteral("--bootloader-id=Nitrux"),
                QStringLiteral("--uefi-secure-boot"), QStringLiteral("--no-nvram")}, {}, error)
            || !chrootRun(root, {QStringLiteral("/usr/sbin/grub-mkconfig"), QStringLiteral("-o"),
                QStringLiteral("/boot/grub/grub.cfg")}, {}, error)) break;

        const QString vendor = root + QStringLiteral("/boot/efi/EFI/Nitrux/");
        if (!QFileInfo(vendor + QStringLiteral("shimx64.efi")).isFile()
            || !QFileInfo(vendor + QStringLiteral("mmx64.efi")).isFile()) {
            *error = QObject::tr("The EFI partition is missing shim or MokManager.");
            break;
        }
        const QString grubCert = root + QStringLiteral("/usr/share/grub/nitrux-secure-boot.cer");
        const QString kernelCert = root + QStringLiteral("/usr/share/nitrux/secure-boot/kernel.cer");
        QTemporaryDir verification;
        auto verifySignature = [&](const QString& certificate, const QString& image) {
            const QString pem = verification.filePath(QStringLiteral("certificate.pem"));
            return runPath(QStringLiteral("openssl"), {QStringLiteral("x509"), QStringLiteral("-inform"),
                QStringLiteral("DER"), QStringLiteral("-in"), certificate, QStringLiteral("-out"), pem}, {}, nullptr, error)
                && runPath(QStringLiteral("sbverify"), {QStringLiteral("--cert"), pem, image}, {}, nullptr, error);
        };
        if (!verification.isValid()) {
            *error = QObject::tr("Could not prepare Secure Boot verification.");
            break;
        }
        if (!verifySignature(grubCert, vendor + QStringLiteral("grubx64.efi"))) break;
        const QDir boot(root + QStringLiteral("/boot"));
        const QStringList kernels = boot.entryList({QStringLiteral("vmlinuz-*")}, QDir::Files);
        if (kernels.isEmpty()) {
            *error = QObject::tr("The installed kernel is missing.");
            break;
        }
        if (!std::all_of(kernels.cbegin(), kernels.cend(), [&](const QString& kernel) {
                return verifySignature(kernelCert, boot.filePath(kernel));
            })) break;

        QFile secureBoot(QStringLiteral("/sys/firmware/efi/efivars/SecureBoot-8be4df61-93ca-11d2-aa0d-00e098032b8c"));
        if (!secureBoot.open(QIODevice::ReadOnly)) {
            *error = QObject::tr("Could not read the firmware Secure Boot state.");
            break;
        }
        const QByteArray state = secureBoot.readAll();
        if (state.size() != 5 || (state.at(4) != 0 && state.at(4) != 1)) {
            *error = QObject::tr("Invalid firmware Secure Boot state.");
            break;
        }
        if (state.at(4) == 1) {
            QStringList missing;
            if (!findMissingMokCertificates({grubCert, kernelCert}, &missing, error)) break;
            if (!missing.isEmpty()) {
                QString hash;
                if (!runPath(QStringLiteral("openssl"), {QStringLiteral("passwd"), QStringLiteral("-6"),
                        QStringLiteral("-stdin")}, plan.userPassword.toUtf8() + '\n', &hash, error)) break;
                const QString hashFile = verification.filePath(QStringLiteral("approval.hash"));
                if (!writeFile(hashFile, hash.toLatin1(), error)) break;
                QStringList args{QStringLiteral("--ignore-keyring"), QStringLiteral("--hash-file"),
                    hashFile, QStringLiteral("--import")};
                args.append(missing);
                if (!runPath(QStringLiteral("mokutil"), args, {}, nullptr, error)) break;
                report(74, QObject::tr("Secure Boot"), QObject::tr("Approve the Nitrux certificates in MokManager at reboot using your account password."));
            }
        }
        if (!runPath(QStringLiteral("efibootmgr"), {QStringLiteral("--create"), QStringLiteral("--write-signature"),
                QStringLiteral("--disk"), disk, QStringLiteral("--part"),
                QString::number(rowForRole(plan, QStringLiteral("/boot/efi"))
                    .value(QStringLiteral("partitionNumber")).toInt()),
                QStringLiteral("--label"), QStringLiteral("Nitrux"), QStringLiteral("--loader"),
                QStringLiteral("\\EFI\\Nitrux\\shimx64.efi")}, {}, nullptr, error)) break;

        if (stopped()) break;
        report(85, QObject::tr("Finalizing"), QObject::tr("Removing live installer packages…"));
        const QStringList livePackages{
            QStringLiteral("calamares"),
            QStringLiteral("calamares-settings-nitrux"),
            QStringLiteral("squiddy"),
            QStringLiteral("nx-casper"),
            QStringLiteral("nitrux-live-user"),
            QStringLiteral("rsync"),
            QStringLiteral("python3-toml")};
        QString packageStatus;
        QStringList packageQuery{QStringLiteral("/usr/bin/dpkg-query"), QStringLiteral("-W"),
            QStringLiteral("-f=${binary:Package}\\t${db:Status-Status}\\n")};
        packageQuery.append(livePackages);
        // dpkg-query returns 1 when any requested package is absent from the image.
        if (!chrootRun(root, packageQuery, {}, error, &packageStatus, 1)) break;
        QStringList installedLivePackages;
        for (const QString& line : packageStatus.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            const QStringList fields = line.split(QLatin1Char('\t'));
            if (fields.size() != 2 || (fields.at(1) != QLatin1String("installed")
                    && fields.at(1) != QLatin1String("config-files")))
                continue;
            const QString packageName = fields.at(0).section(QLatin1Char(':'), 0, 0);
            if (livePackages.contains(packageName) && !installedLivePackages.contains(packageName))
                installedLivePackages.append(packageName);
        }
        if (!installedLivePackages.isEmpty()) {
            QStringList purgeCommand{QStringLiteral("/usr/bin/apt-get"), QStringLiteral("purge"), QStringLiteral("-y")};
            purgeCommand.append(installedLivePackages);
            if (!chrootRun(root, purgeCommand, {}, error)) break;
        }
        if (!chrootRun(root, {QStringLiteral("/usr/bin/undebianize")}, {}, error)
            || !runPath(QStringLiteral("rm"), {root + QStringLiteral("/usr/bin/undebianize")}, {}, nullptr, error)) break;
        if (stopped()) break;
        success = true;
    } while (false);

    report(success ? 96 : 0, success ? QObject::tr("Finishing") : QObject::tr("Installation stopped"),
           success ? QObject::tr("Unmounting the target filesystems…") : *error);
    const bool unmounted = unmountAll(&mounts, error);
    const bool volumesClosed = unmounted && lvmGuard.close(error);
    const bool mappingsClosed = volumesClosed && mapperGuard.close(error);
    if (!success || !unmounted || !volumesClosed || !mappingsClosed) {
        if (unmounted)
            QDir(root).removeRecursively();
        return false;
    }
    QDir(root).removeRecursively();
    report(100, QObject::tr("Complete"), QObject::tr("Nitrux was installed successfully."));
    return true;
}
