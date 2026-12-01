// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#pragma once

#include <QDir>
#include <QString>

namespace SquiddyLog {

inline QString directory()
{
    return QDir(QStringLiteral("/System/Variable")).exists()
        ? QStringLiteral("/System/Variable/log/squiddy")
        : QStringLiteral("/var/log/squiddy");
}

inline QString path()
{
    return directory() + QStringLiteral("/installer.log");
}

} // namespace SquiddyLog
