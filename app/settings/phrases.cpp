#include "phrases.h"

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

bool PhraseBook::open(const QString& language)
{
    // European Portuguese makes do with Brazilian, "fr_CA" with "fr"
    const QString base = language.section('_', 0, 0);
    for (const QString& name : {language, base, base == "pt" ? QStringLiteral("pt_BR") : base}) {
        QFile file(QString(":/languages/blackglass_%1.json").arg(name));
        if (!file.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QJsonObject phrases = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it = phrases.begin(); it != phrases.end(); ++it) {
            m_Phrases.insert(it.key().toUtf8(), it.value().toString());
        }
        return !m_Phrases.isEmpty();
    }
    return false;
}

QString PhraseBook::translate(const char*, const char* source, const char*, int) const
{
    return m_Phrases.value(QByteArray(source));
}
