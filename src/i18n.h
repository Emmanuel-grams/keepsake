// What the app says, in other languages. English is the key: tx("Open file") gives the chosen language's words for it.
// The shared controls (labels, buttons, menus, tooltips) translate what they are given; tx() is for text that is put
// together from parts.
#pragma once
#include <QLocale>
#include <QString>
#include <QStringList>
#include <QVector>

QString tx(const QString& english);
inline QString tx(const char* english) { return tx(QString::fromUtf8(english)); }

namespace i18n {
struct Language {
    QString id, name;  // "es", "Español"
};
const QVector<Language>& languages();  // English first
void setFolder(const QString& dir);    // where other people's translations may be: <id>.tsv
void set(const QString& id);           // "" follows Windows
QString current();
QString english(const QString& shown);  // the English of what tx() gave; the same if it has none
QLocale locale();  // for dates and names of days
}  // namespace i18n
