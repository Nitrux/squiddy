// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#include "PrivilegedInstallerClient.h"

#include "InstallationPlan.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusUnixFileDescriptor>

namespace {

const QString serviceName = QStringLiteral("org.nitrux.Squiddy");
const QString objectPath = QStringLiteral("/org/nitrux/Squiddy");
const QString interfaceName = QStringLiteral("org.nitrux.Squiddy1");

bool openUserInstallerLog(QFile* log, QString* error)
{
    const QString path = QDir::home().filePath(QStringLiteral(".squiddy/installer.log"));
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        *error = QObject::tr("Could not create the log directory %1.").arg(info.absolutePath());
        return false;
    }
    log->setFileName(path);
    if (!log->open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)
        || (!info.exists() && !log->setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner))) {
        *error = QObject::tr("Could not open the installer log %1: %2").arg(path, log->errorString());
        return false;
    }
    return true;
}

} // namespace

PrivilegedInstallerClient::PrivilegedInstallerClient(InstallationPlanController* plan, QObject* parent)
    : QObject(parent)
    , m_plan(plan)
{
    QDBusConnection::systemBus().connect(serviceName, objectPath, interfaceName,
        QStringLiteral("InstallationProgressChanged"), this,
        SLOT(receiveProgress(int,QString,QString,bool,bool)));
    QDBusConnection::systemBus().connect(serviceName, objectPath, interfaceName,
        QStringLiteral("InstallerLogMessage"), this,
        SLOT(receiveInstallerLog(QString,bool)));
    if (!m_plan->debugMode()) {
        QDBusInterface helper(serviceName, objectPath, interfaceName, QDBusConnection::systemBus());
        auto* watcher = new QDBusPendingCallWatcher(helper.asyncCall(QStringLiteral("PreviousInterruption")), this);
        connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
            const QDBusPendingReply<QString> reply = *watcher;
            if (!reply.isError()) { m_previousInterruption = reply.value(); Q_EMIT statusChanged(); }
            watcher->deleteLater();
        });
    }
}

bool PrivilegedInstallerClient::busy() const
{
    return m_busy;
}

QString PrivilegedInstallerClient::statusMessage() const { return m_statusMessage; }
int PrivilegedInstallerClient::progressPercent() const { return m_progressPercent; }
QString PrivilegedInstallerClient::progressPhase() const { return m_progressPhase; }
QString PrivilegedInstallerClient::progressDetail() const { return m_progressDetail; }
QStringList PrivilegedInstallerClient::progressLog() const { return m_progressLog; }
bool PrivilegedInstallerClient::installationFinished() const { return m_installationFinished; }
bool PrivilegedInstallerClient::installationSucceeded() const { return m_installationSucceeded; }

void PrivilegedInstallerClient::restartAfterInstallation()
{
    if (!m_installationFinished || !m_installationSucceeded || m_busy)
        return;
    QDBusInterface helper(serviceName, objectPath, interfaceName, QDBusConnection::systemBus());
    auto* watcher = new QDBusPendingCallWatcher(helper.asyncCall(QStringLiteral("RestartAfterInstallation")), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        const QDBusPendingReply<> reply = *watcher;
        if (reply.isError())
            setStatusMessage(tr("The restart request did not complete: %1").arg(reply.error().message()));
        watcher->deleteLater();
    });
}

void PrivilegedInstallerClient::requestStop()
{
    if (!m_busy) return;
    QDBusInterface helper(serviceName, objectPath, interfaceName, QDBusConnection::systemBus());
    auto* watcher = new QDBusPendingCallWatcher(helper.asyncCall(QStringLiteral("StopInstallation")), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        const QDBusPendingReply<> reply = *watcher;
        setStatusMessage(reply.isError() ? tr("Could not request a stop: %1").arg(reply.error().message())
            : tr("Stopping after the current phase finishes…"));
        watcher->deleteLater();
    });
}

void PrivilegedInstallerClient::beginInstall()
{
    if (m_busy)
        return;

    if (!m_plan || !m_plan->validateAndBuildPlan()) {
        setStatusMessage(tr("The installation plan is incomplete or invalid."));
        return;
    }

    const QVariantMap payload = m_plan->validatedPlanMap();
    if (payload.isEmpty()) {
        setStatusMessage(tr("The validated installation plan is unavailable."));
        return;
    }

    m_installerLogPath = SquiddyLog::path();
    m_busy = true;
    m_installationFinished = false;
    m_installationSucceeded = false;
    m_progressPercent = 0;
    m_progressPhase.clear();
    m_progressDetail.clear();
    m_progressLog.clear();
    setStatusMessage(tr("Requesting authorization…"));
    Q_EMIT statusChanged();

    auto* interface = new QDBusInterface(serviceName, objectPath, interfaceName,
                                          QDBusConnection::systemBus(), this);
    if (!interface->isValid()) {
        m_busy = false;
        setStatusMessage(tr("The privileged installer service is unavailable."));
        interface->deleteLater();
        return;
    }

    auto* watcher = new QDBusPendingCallWatcher(interface->asyncCall(QStringLiteral("AuthorizeInstall")), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, interface, payload] {
        const QDBusPendingReply<QString> reply = *watcher;
        watcher->deleteLater();
        interface->deleteLater();

        if (reply.isError()) {
            m_busy = false;
            setStatusMessage(tr("Authorization failed: %1").arg(reply.error().message()));
            return;
        }

        const QString token = reply.value();
        if (token.isEmpty()) {
            m_busy = false;
            setStatusMessage(tr("Authorization was denied or cancelled."));
            return;
        }

        prepareInstallerLog(token, payload);
    });
}

void PrivilegedInstallerClient::prepareInstallerLog(const QString& authorizationToken, const QVariantMap& payload)
{
    QFile log;
    QString error;
    if (!openUserInstallerLog(&log, &error)) {
        m_progressLog.append(error);
        Q_EMIT statusChanged();
        submitPlan(authorizationToken, payload);
        return;
    }
    const QDBusUnixFileDescriptor descriptor(log.handle());
    auto* interface = new QDBusInterface(serviceName, objectPath, interfaceName,
                                       QDBusConnection::systemBus(), this);
    auto* watcher = new QDBusPendingCallWatcher(interface->asyncCall(QStringLiteral("SetInstallerLog"),
        authorizationToken, QVariant::fromValue(descriptor)), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, watcher, interface, authorizationToken, payload] {
        const QDBusPendingReply<> reply = *watcher;
        watcher->deleteLater();
        interface->deleteLater();
        if (reply.isError()) {
            m_busy = false;
            setStatusMessage(tr("Could not prepare the helper's fallback log: %1").arg(reply.error().message()));
            return;
        }
        submitPlan(authorizationToken, payload);
    });
}

void PrivilegedInstallerClient::submitPlan(const QString& authorizationToken, const QVariantMap& payload)
{
    auto* interface = new QDBusInterface(serviceName, objectPath, interfaceName,
                                          QDBusConnection::systemBus(), this);
    auto* watcher = new QDBusPendingCallWatcher(
        interface->asyncCall(QStringLiteral("SubmitPlan"), authorizationToken, payload), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, interface] {
        const QDBusPendingReply<QString> reply = *watcher;
        watcher->deleteLater();
        interface->deleteLater();
        if (reply.isError()) {
            m_busy = false;
            setStatusMessage(tr("The privileged helper rejected the plan: %1").arg(reply.error().message()));
            return;
        }

        setStatusMessage(reply.value());
    });
}

void PrivilegedInstallerClient::testInstallerLogFallback()
{
    if (!m_plan || !m_plan->debugMode())
        return;

    const QString message = tr("Mock log fallback test: simulating an unavailable system log path.");
    m_progressLog.append(message);
    appendUserInstallerLog(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)
        + QLatin1Char(' ') + message + QLatin1Char('\n'));
}

void PrivilegedInstallerClient::appendUserInstallerLog(const QString& line)
{
    QFile log;
    QString error;
    const QByteArray bytes = line.toUtf8();
    if (!openUserInstallerLog(&log, &error)) {
        m_progressLog.append(error);
    } else if (log.write(bytes) != bytes.size() || !log.flush()) {
        m_progressLog.append(tr("Could not write the installer log to %1: %2").arg(log.fileName(), log.errorString()));
    } else {
        m_installerLogPath = log.fileName();
    }
    Q_EMIT statusChanged();
}

void PrivilegedInstallerClient::receiveInstallerLog(const QString& line, bool userLogWritten)
{
    m_installerLogPath = userLogWritten
        ? QDir::home().filePath(QStringLiteral(".squiddy/installer.log"))
        : SquiddyLog::path();
    m_progressLog.append(line);
    // Keep a user-owned copy even when the system log succeeds. If the helper
    // already appended through our descriptor, avoid writing the same line twice.
    if (!userLogWritten)
        appendUserInstallerLog(line + QLatin1Char('\n'));
    Q_EMIT statusChanged();
}

void PrivilegedInstallerClient::receiveProgress(int percent, const QString& phase,
                                                const QString& detail, bool finished, bool success)
{
    m_progressPercent = qBound(0, percent, 100);
    m_progressPhase = phase;
    m_progressDetail = detail;
    if (finished) {
        m_busy = false;
        m_installationFinished = true;
        m_installationSucceeded = success;
        setStatusMessage(success ? tr("Installation completed.") : tr("Installation stopped: %1").arg(detail));
    }
    Q_EMIT statusChanged();
}

void PrivilegedInstallerClient::setStatusMessage(const QString& message)
{
    if (m_statusMessage == message && !m_busy)
        return;
    m_statusMessage = message;
    m_progressLog.append(message);
    appendUserInstallerLog(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)
        + QLatin1Char(' ') + message + QLatin1Char('\n'));
    Q_EMIT statusChanged();
}
