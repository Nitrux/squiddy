// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#pragma once

#include "../InstallationPlan.h"

#include <QString>
#include <functional>

struct InstallationProgressUpdate {
    int percent = 0;
    QString phase;
    QString detail;
};

class InstallationExecutor final
{
public:
    using ProgressCallback = std::function<void(const InstallationProgressUpdate&)>;
    using LogCallback = std::function<void(const QString&)>;

    static bool execute(const InstallationPlan& plan, const ProgressCallback& progress,
                        QString* error, const std::function<bool()>& stopRequested = {},
                        const LogCallback& log = {});
};
