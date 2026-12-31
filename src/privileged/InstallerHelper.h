// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#pragma once

#include <atomic>
#include <QDBusContext>
#include <QDBusUnixFileDescriptor>
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <QVariantMap>

class InstallerHelper final : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.nitrux.Squiddy1")

public:
    explicit InstallerHelper(QObject* parent = nullptr);

public Q_SLOTS:
    QDBusUnixFileDescriptor OpenLiveImage();
    QDBusUnixFileDescriptor OpenLiveImage(const QString& path);
    QString AuthorizeInstall();
    QVariantMap InspectLvm();
    QVariantMap InspectTargetDisk(const QString& devicePath);
    void StopInstallation();
    void RestartAfterInstallation();
    QString PreviousInterruption();
    void SetInstallerLog(const QString& token, const QDBusUnixFileDescriptor& descriptor);
    QString SubmitPlan(const QString& token, const QVariantMap& payload);

Q_SIGNALS:
    void InstallerLogMessage(const QString& line, bool userLogWritten);
    void InstallationProgressChanged(int percent, const QString& phase, const QString& detail,
                                    bool finished, bool success);

private:
    void logInstallerMessage(const QString& message);

    struct AuthorizationGrant {
        QString caller;
        QDateTime expiresAt;
        QDBusUnixFileDescriptor userLog;
    };

    QTranslator m_installerTranslator;
    QHash<QString, AuthorizationGrant> m_authorizationGrants;
    QDBusUnixFileDescriptor m_userLog;
    QStringList m_logSecrets;
    bool m_useUserLog = false;
    bool m_installationActive = false;
    QString m_installationCaller;
    QString m_restartCaller;
    std::atomic_bool m_stopRequested{false};
};
