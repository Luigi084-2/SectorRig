// SPDX-License-Identifier: GPL-3.0-or-later
#include "Languages.h"

#include <QLocale>

namespace rt::core {

const QList<Language>& languages() {
    static const QList<Language> list = {
        {QStringLiteral("en"), QStringLiteral("English")},
        {QStringLiteral("fr"), QStringLiteral("Français")},
        {QStringLiteral("de"), QStringLiteral("Deutsch")},
        {QStringLiteral("es"), QStringLiteral("Español")},
        {QStringLiteral("it"), QStringLiteral("Italiano")},
        {QStringLiteral("pt_BR"), QStringLiteral("Português (Brasil)")},
        {QStringLiteral("ru"), QStringLiteral("Русский")},
        {QStringLiteral("zh_CN"), QStringLiteral("简体中文")},
        {QStringLiteral("ja"), QStringLiteral("日本語")},
    };
    return list;
}

namespace {
bool known(const QString& code) {
    for (const Language& l : languages())
        if (l.code == code) return true;
    return false;
}
} // namespace

QString bestLanguage(const QStringList& uiLanguages) {
    for (QString ui : uiLanguages) {
        ui = ui.toLower().replace(QLatin1Char('_'), QLatin1Char('-'));
        const QString base = ui.section(QLatin1Char('-'), 0, 0);
        if (base == QLatin1String("zh")) {
            // Simplified Chinese only: Traditional (zh-Hant, zh-TW, zh-HK) is not translated yet.
            if (ui == QLatin1String("zh") || ui.contains(QLatin1String("hans")) || ui.endsWith(QLatin1String("-cn")) ||
                ui.endsWith(QLatin1String("-sg")))
                return QStringLiteral("zh_CN");
            continue;
        }
        if (base == QLatin1String("pt")) return QStringLiteral("pt_BR");
        if (known(base)) return base;
    }
    return QStringLiteral("en");
}

QString resolveLanguage(const QString& setting) {
    if (!setting.isEmpty() && known(setting)) return setting;
    return bestLanguage(QLocale::system().uiLanguages());
}

QString translationResource(const QString& code) {
    if (code.isEmpty() || code == QLatin1String("en")) return {};
    return QStringLiteral(":/i18n/sectorrig_%1.ts").arg(code);
}

} // namespace rt::core
