// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#pragma once

#include "InstallerLogPaths.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

class InstallationPlanController;

class PrivilegedInstallerClient final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString installerLogPath READ installerLogPath NOTIFY statusChanged)
    Q_PROPERTY(QString previousInterruption READ previousInterruption NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusChanged)
    Q_PROPERTY(int progressPercent READ progressPercent NOTIFY statusChanged)
    Q_PROPERTY(QString progressPhase READ progressPhase NOTIFY statusChanged)
    Q_PROPERTY(QString progressDetail READ progressDetail NOTIFY statusChanged)
    Q_PROPERTY(QStringList progressLog READ progressLog NOTIFY statusChanged)
    Q_PROPERTY(bool installationFinished READ installationFinished NOTIFY statusChanged)
    Q_PROPERTY(bool installationSucceeded READ installationSucceeded NOTIFY statusChanged)

public:
    explicit PrivilegedInstallerClient(InstallationPlanController* plan, QObject* parent = nullptr);

    QString installerLogPath() const { return m_installerLogPath; }
    QString previousInterruption() const { return m_previousInterruption; }
    bool busy() const;
    QString statusMessage() const;
    int progressPercent() const;
    QString progressPhase() const;
    QString progressDetail() const;
    QStringList progressLog() const;
    bool installationFinished() const;
    bool installationSucceeded() const;

    Q_INVOKABLE void testInstallerLogFallback();
    Q_INVOKABLE void beginInstall();
    Q_INVOKABLE void requestStop();
    Q_INVOKABLE void restartAfterInstallation();

Q_SIGNALS:
    void statusChanged();

private Q_SLOTS:
    void receiveInstallerLog(const QString& line, bool userLogWritten);
    void receiveProgress(int percent, const QString& phase, const QString& detail,
                         bool finished, bool success);

private:
    void setStatusMessage(const QString& message);
    void prepareInstallerLog(const QString& authorizationToken, const QVariantMap& payload);
    void appendUserInstallerLog(const QString& line);
    void submitPlan(const QString& authorizationToken, const QVariantMap& payload);

    InstallationPlanController* m_plan = nullptr;
    bool m_busy = false;
    QString m_installerLogPath = SquiddyLog::path();
    QString m_previousInterruption;
    QString m_statusMessage;
    int m_progressPercent = 0;
    QString m_progressPhase;
    QString m_progressDetail;
    QStringList m_progressLog;
    bool m_installationFinished = false;
    bool m_installationSucceeded = false;
};
