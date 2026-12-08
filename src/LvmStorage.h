// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#pragma once

#include <QByteArray>
#include <QVariantList>
#include <QVariantMap>

class LvmStorage final
{
public:
    // cryptsetup --offset uses 512-byte sectors regardless of disk sector size.
    static constexpr quint64 luksPayloadOffsetBytes = 16ULL * 1024 * 1024;
    static constexpr quint64 guidedOverheadBytes(bool encrypted)
    {
        return 4ULL * 1024 * 1024 + (encrypted ? luksPayloadOffsetBytes : 0);
    }

    // Unprivileged callers use the helper's read-only discovery method.
    static QVariantMap discover();
    static QVariantList parseReports(const QByteArray& logicalVolumes,
                                     const QByteArray& volumeGroups,
                                     const QByteArray& physicalVolumes, QString* error);
    static bool unusedBlockDevice(const QString& device, QString* error);
    static bool validateVolume(const QVariantMap& volume, bool requireActive, QString* error,
                               bool allowEncryptedPhysicalVolume = true);
    static QString unlockedLuksPhysicalVolumePartition(const QString& device);
};
