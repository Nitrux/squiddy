// SPDX-License-Identifier: BSD-3-Clause
// Copyright 2026 Nitrux Latinoamericana S.C. <hello@nxos.org>

#pragma once

#include <QCoreApplication>
#include <QHash>
#include <QTranslator>

inline void setInstallerLanguage(QTranslator& translator, const QString& language)
{
    auto& app = *QCoreApplication::instance();
    // Replace only the installer catalog loaded at startup by TolkTolk.
    const QString catalogPath = QStringLiteral(":/tolktolk/1c37b2e1779ee7bb/messages_");
    for (auto *startupTranslator : app.findChildren<QTranslator*>(QString(), Qt::FindDirectChildrenOnly)) {
        if (startupTranslator->filePath().startsWith(catalogPath))
            app.removeTranslator(startupTranslator);
    }

    static const QHash<QString, QString> catalogs {
        {QStringLiteral("Spanish"), QStringLiteral("es")},
        {QStringLiteral("German"), QStringLiteral("de")},
        {QStringLiteral("French"), QStringLiteral("fr")},
        {QStringLiteral("Italian"), QStringLiteral("it")},
        {QStringLiteral("Portuguese"), QStringLiteral("pt_BR")},
        {QStringLiteral("Chinese"), QStringLiteral("zh_CN")}
    };
    app.removeTranslator(&translator);
    const QString catalog = catalogs.value(language.section(QStringLiteral(" ("), 0, 0));
    if (!catalog.isEmpty() && translator.load(catalogPath + catalog + QStringLiteral(".qm")))
        app.installTranslator(&translator);
}
