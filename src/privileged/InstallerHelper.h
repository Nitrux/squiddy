// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux

#pragma once

#include <atomic>
#include <QDBusContext>
#include <QDBusUnixFileDescriptor>
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>
#include <QVariantMap>

class InstallerHelper final : public QObject, protected QDBusContext
{
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.nitrux.Squiddy1")

public:
    explicit InstallerHelper(QObject* parent = nullptr);

public Q_SLOTS:
    QDBusUnixFileDescriptor OpenLiveImage();
    QString AuthorizeInstall();
    void StopInstallation();
    QString PreviousInterruption();
    QString SubmitPlan(const QString& token, const QVariantMap& payload);

Q_SIGNALS:
    void InstallationProgressChanged(int percent, const QString& phase, const QString& detail,
                                    bool finished, bool success);

private:
    struct AuthorizationGrant {
        QString caller;
        QDateTime expiresAt;
    };

    QHash<QString, AuthorizationGrant> m_authorizationGrants;
    bool m_installationActive = false;
    QString m_installationCaller;
    std::atomic_bool m_stopRequested{false};
};
