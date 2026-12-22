// SPDX-License-Identifier: GPL-3.0-or-later
#include "TsTranslator.h"

#include <QFile>
#include <QXmlStreamReader>

namespace rt::core {

QString TsTranslator::key(const QString& context, const QString& source, const QString& disambiguation) {
    return context + QChar(0x1F) + source + QChar(0x1F) + disambiguation;
}

bool TsTranslator::loadTs(const QString& fileName, QString* error) {
    QFile f(fileName);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    return loadTs(&f, error);
}

bool TsTranslator::loadTs(QIODevice* device, QString* error) {
    QHash<QString, QString> map;
    QString language;
    QXmlStreamReader xml(device);
    QString context, source, comment, translation;
    bool usable = false;
    bool inMessage = false;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            const auto name = xml.name();
            if (name == QLatin1String("TS")) {
                language = xml.attributes().value(QLatin1String("language")).toString();
            } else if (name == QLatin1String("context")) {
                context.clear();
            } else if (name == QLatin1String("name") && !inMessage) {
                context = xml.readElementText();
            } else if (name == QLatin1String("message")) {
                inMessage = true;
                source.clear();
                comment.clear();
                translation.clear();
                usable = false;
            } else if (inMessage && name == QLatin1String("source")) {
                source = xml.readElementText();
            } else if (inMessage && name == QLatin1String("comment")) {
                comment = xml.readElementText();
            } else if (inMessage && name == QLatin1String("translation")) {
                const QString type = xml.attributes().value(QLatin1String("type")).toString();
                usable = type.isEmpty();
                // Plural forms: the first one is taken (no message of SectorRig uses plurals yet).
                QString text;
                bool numerus = false;
                while (!(xml.isEndElement() && xml.name() == QLatin1String("translation")) && !xml.atEnd()) {
                    xml.readNext();
                    if (xml.isStartElement() && xml.name() == QLatin1String("numerusform")) {
                        if (!numerus) text = xml.readElementText();
                        numerus = true;
                    } else if (xml.isCharacters() && !numerus) {
                        text += xml.text();
                    }
                }
                translation = text;
            }
        } else if (xml.isEndElement() && xml.name() == QLatin1String("message")) {
            inMessage = false;
            if (usable && !source.isEmpty() && !translation.isEmpty())
                map.insert(key(context, source, comment), translation);
        }
    }
    if (xml.hasError()) {
        if (error) *error = QStringLiteral("line %1: %2").arg(xml.lineNumber()).arg(xml.errorString());
        return false;
    }
    m_map = std::move(map);
    m_language = language;
    return true;
}

QString TsTranslator::translate(const char* context, const char* sourceText, const char* disambiguation, int) const {
    if (!context || !sourceText) return {};
    const auto it = m_map.constFind(key(QString::fromUtf8(context), QString::fromUtf8(sourceText),
                                        disambiguation ? QString::fromUtf8(disambiguation) : QString()));
    return it == m_map.constEnd() ? QString() : it.value();
}

} // namespace rt::core
