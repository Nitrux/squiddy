// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#include "../src/LvmStorage.h"
#include "../src/SystemDiscovery.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryFile>

#include <cassert>
#include <cstdio>

// Discovery's disk-table entry points are not exercised by this parser test.
bool SystemDiscovery::isSuitableLvmBootDisk(const QString&) { return false; }
QVariantMap SystemDiscovery::inspectTargetDisk(const QString&, const QString&, bool) { return {}; }

namespace {
const QString vgUuid = QStringLiteral("aaaaaa-aaaa-aaaa-aaaa-aaaa-aaaa-aaaaaa");
const QString lvUuid = QStringLiteral("bbbbbb-bbbb-bbbb-bbbb-bbbb-bbbb-bbbbbb");
const QString firstPvUuid = QStringLiteral("cccccc-cccc-cccc-cccc-cccc-cccc-cccccc");
const QString secondPvUuid = QStringLiteral("dddddd-dddd-dddd-dddd-dddd-dddd-dddddd");

QByteArray report(const QString& key, const QJsonArray& rows)
{
    return QJsonDocument(QJsonObject{{QStringLiteral("report"), QJsonArray{
        QJsonObject{{key, rows}}}}}).toJson();
}

QJsonObject volume()
{
    return {{QStringLiteral("lv_name"), QStringLiteral("root")},
        {QStringLiteral("lv_uuid"), lvUuid}, {QStringLiteral("lv_path"), QStringLiteral("/dev/nitrux/root")},
        {QStringLiteral("lv_size"), QStringLiteral("34359738368.00")},
        {QStringLiteral("lv_attr"), QStringLiteral("-wi-------")},
        {QStringLiteral("lv_autoactivation"), QStringLiteral("1")},
        {QStringLiteral("lv_layout"), QStringLiteral("linear")},
        {QStringLiteral("vg_name"), QStringLiteral("nitrux")}, {QStringLiteral("vg_uuid"), vgUuid},
        {QStringLiteral("origin"), QString()}, {QStringLiteral("pool_lv"), QString()}};
}
QJsonObject group(int count = 1)
{
    return {{QStringLiteral("vg_name"), QStringLiteral("nitrux")}, {QStringLiteral("vg_uuid"), vgUuid},
        {QStringLiteral("vg_attr"), QStringLiteral("wz--n-")},
        {QStringLiteral("pv_count"), QString::number(count)},
        {QStringLiteral("vg_autoactivation"), QStringLiteral("1")},
        {QStringLiteral("vg_missing_pv_count"), QStringLiteral("0")}};
}
QJsonObject physicalVolume(const QString& device, const QString& uuid)
{
    return {{QStringLiteral("pv_name"), device}, {QStringLiteral("pv_uuid"), uuid},
        {QStringLiteral("vg_uuid"), vgUuid}, {QStringLiteral("pv_size"), QStringLiteral("68719476736.00")}};
}
}

int main(int argc, char** argv)
{
    QCoreApplication application(argc, argv);
    const auto first = physicalVolume(QStringLiteral("/dev/sda2"), firstPvUuid);
    const auto second = physicalVolume(QStringLiteral("/dev/sdb1"), secondPvUuid);
    QString error;
    const auto parse = [&](const QJsonArray& lvs, const QJsonArray& vgs, const QJsonArray& pvs) {
        return LvmStorage::parseReports(report(QStringLiteral("lv"), lvs),
            report(QStringLiteral("vg"), vgs), report(QStringLiteral("pv"), pvs), &error);
    };
    const auto volumes = parse({volume()}, {group(2)}, {second, first});
    assert(error.isEmpty() && volumes.size() == 1);
    const auto root = volumes.first().toMap();
    assert(root.value(QStringLiteral("device")).toString() == QStringLiteral("/dev/nitrux/root"));
    assert(root.value(QStringLiteral("sizeBytes")).toULongLong() == 34359738368ULL);
    assert(root.value(QStringLiteral("reason")).toString().isEmpty());
    const auto pvs = root.value(QStringLiteral("physicalVolumes")).toList();
    assert(pvs.size() == 2 && pvs.first().toMap().value(QStringLiteral("uuid")).toString() == firstPvUuid);
    // Ordering and activation do not change the reviewed volume identity.
    auto active = volume();
    active.insert(QStringLiteral("lv_attr"), QStringLiteral("-wi-a-----"));
    assert(parse({active}, {group(2)}, {first, second}) == volumes);
    // Names containing hyphens retain the /dev/VG/LV path; no mapper-name reconstruction.
    auto hyphenated = volume();
    hyphenated.insert(QStringLiteral("lv_name"), QStringLiteral("root-volume"));
    hyphenated.insert(QStringLiteral("lv_path"), QStringLiteral("/dev/nitrux/root-volume"));
    assert(!parse({hyphenated}, {group()}, {first}).isEmpty() && error.isEmpty());
    // Metadata substitutions and capacity changes must change the reviewed snapshot.
    auto resized = volume();
    resized.insert(QStringLiteral("lv_size"), QStringLiteral("17179869184"));
    assert(parse({resized}, {group(2)}, {first, second}) != volumes);
    const auto incomplete = parse({volume()}, {group(2)}, {first});
    assert(incomplete != volumes && !incomplete.first().toMap().value(QStringLiteral("reason")).toString().isEmpty());
    auto striped = volume();
    striped.insert(QStringLiteral("lv_layout"), QStringLiteral("striped"));
    assert(parse({striped}, {group(2)}, {first, second}).first().toMap().value(QStringLiteral("reason")).toString().isEmpty());
    // Reject ambiguity, malformed data, invalid paths, and nonintegral/overflowing sizes.
    assert(parse({volume(), volume()}, {group()}, {first}).isEmpty() && !error.isEmpty());
    assert(parse({volume()}, {group(), group()}, {first}).isEmpty() && !error.isEmpty());
    assert(parse({volume()}, {group()}, {first, first}).isEmpty() && !error.isEmpty());
    for (const auto& size : {QStringLiteral("<123"), QStringLiteral("512.50"), QStringLiteral("-512"),
                             QStringLiteral("18446744073709551616"), QStringLiteral("0")}) {
        auto invalid = volume();
        invalid.insert(QStringLiteral("lv_size"), size);
        assert(parse({invalid}, {group()}, {first}).isEmpty() && !error.isEmpty());
    }
    auto invalidPath = volume();
    invalidPath.insert(QStringLiteral("lv_path"), QStringLiteral("/dev/sda"));
    assert(parse({invalidPath}, {group()}, {first}).isEmpty() && !error.isEmpty());
    auto invalidUuid = volume();
    invalidUuid.insert(QStringLiteral("lv_uuid"), QStringLiteral("invalid;command"));
    assert(parse({invalidUuid}, {group()}, {first}).isEmpty() && !error.isEmpty());
    // Unsupported LVs remain visible with a reason, rather than being accepted as format targets.
    for (const auto& layout : {QStringLiteral("thin,sparse"), QStringLiteral("snapshot"), QStringLiteral("raid,raid1")}) {
        auto unsupported = volume();
        unsupported.insert(QStringLiteral("lv_layout"), layout);
        const auto result = parse({unsupported}, {group()}, {first});
        assert(error.isEmpty() && result.size() == 1);
        assert(!result.first().toMap().value(QStringLiteral("reason")).toString().isEmpty());
    }
    auto missing = group();
    missing.insert(QStringLiteral("vg_missing_pv_count"), QStringLiteral("1"));
    assert(!parse({volume()}, {missing}, {first}).first().toMap().value(QStringLiteral("reason")).toString().isEmpty());
    auto readOnly = volume();
    readOnly.insert(QStringLiteral("lv_attr"), QStringLiteral("-ri-------"));
    assert(!parse({readOnly}, {group()}, {first}).first().toMap().value(QStringLiteral("reason")).toString().isEmpty());
    auto noActivation = volume();
    noActivation.insert(QStringLiteral("lv_autoactivation"), QStringLiteral("0"));
    assert(!parse({noActivation}, {group()}, {first}).first().toMap().value(QStringLiteral("reason")).toString().isEmpty());
    assert(parse({}, {}, {}).isEmpty() && error.isEmpty());
    assert(LvmStorage::parseReports("invalid", report(QStringLiteral("vg"), {}),
        report(QStringLiteral("pv"), {}), &error).isEmpty() && !error.isEmpty());
    assert(!LvmStorage::validateVolume({}, false, &error));
    QTemporaryFile file;
    assert(file.open());
    assert(!LvmStorage::unusedBlockDevice(file.fileName(), &error));
    std::puts("LVM report tests passed: identities, multiple PVs, activation, sizes, unsupported layouts, and invalid devices.");
}
