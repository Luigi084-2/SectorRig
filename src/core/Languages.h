// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QList>
#include <QString>
#include <QStringList>

namespace rt::core {

// Languages of the user interface. English is the language of the source code; every other language
// is a file translations/sectorrig_<code>.ts, embedded in the application (resource :/i18n/).
// To add a language: see docs/TRANSLATING.md (one .ts file and one line below).
struct Language {
    QString code;         // "fr", "pt_BR", "zh_CN"
    QString nativeName;   // the name of the language in itself: "Français"
};

// In the order shown in the Language menu.
const QList<Language>& languages();

// The language to use for these system preferences (QLocale::uiLanguages(), "fr-FR", "zh-Hans-CN"...):
// the first one SectorRig has, else "en".
QString bestLanguage(const QStringList& uiLanguages);

// The setting ("" = follow the system) resolved to a language SectorRig has.
QString resolveLanguage(const QString& setting);

// Resource of a language's translation (":/i18n/sectorrig_fr.ts"); empty for English.
QString translationResource(const QString& code);

} // namespace rt::core
