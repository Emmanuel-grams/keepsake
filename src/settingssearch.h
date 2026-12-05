// How the settings are searched: what fits a few typed words, and how well.
#pragma once
#include <QString>
#include <QStringList>
#include <QVector>

namespace settingssearch {
// lower case, without accents, one spelling; *at tells where each character came from
QString plain(const QString& s, QVector<int>* at = nullptr);
QStringList words(const QString& query);

// what can be said about a setting, all of it plain
struct Words {
    QString title, group, page, text, options, also;
};
// other words people use for it
QString synonyms(const QString& englishTitle);

enum Mode {
    All,    // every word is there
    Typos,  // every word is there, give or take a letter
    Any     // the more words the better
};
int score(const Words& w, const QStringList& query, Mode mode);  // 0: doesn't fit

// the text with the words marked, as HTML; empty if none is in it
QString marked(const QString& text, const QStringList& query, const QString& style);
}  // namespace settingssearch
