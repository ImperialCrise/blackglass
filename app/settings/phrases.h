#pragma once

#include <QCoreApplication>
#include <QHash>
#include <QTranslator>

// Text shown to the user, written in English and translated in app/languages/blackglass_*.json
inline QString phrase(const char* english)
{
    return QCoreApplication::translate("Blackglass", english);
}

// Blackglass's own texts. Moonlight's stay in its .qm files.
class PhraseBook : public QTranslator
{
public:
    // Language as "fr" or "pt_BR". False if it does not exist yet: English stays displayed.
    bool open(const QString& language);

    bool isEmpty() const override { return m_Phrases.isEmpty(); }
    QString translate(const char* context, const char* source, const char* note = nullptr, int count = -1) const override;

private:
    QHash<QByteArray, QString> m_Phrases;
};
