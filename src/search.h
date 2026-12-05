// What a search finds. Every word somewhere, case and accents aside ("resume" finds "Résumé"); and, after those,
// close matches: a word with a letter or two wrong, missing, extra or swapped ("recieve" finds "received"). How many
// letters may be off depends on the word's length: none up to 4, one up to 8, two after that; none in Chinese,
// Japanese and Korean, where one sign more or less is another word.
#pragma once
#include <QList>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <memory>
#include <vector>

namespace search {
class Close;
QString fold(QStringView s);  // lower case, without accents: what's compared

struct Query {
    QStringList words;  // folded
    QList<int> slack;   // for each word, how many letters may be off in a close match
    std::shared_ptr<const Close> close;  // made ready for those words
    bool empty() const { return words.isEmpty(); }
    bool forgiving() const;  // a word that can have close matches
};
Query parse(const QString& typed);
int slackFor(const QString& foldedWord);

// the word anywhere in the text, case and accents aside
bool contains(QStringView text, const QString& foldedWord);
// a word of the text starts as foldedWord does, give or take slack letters
bool close(QStringView text, const QString& foldedWord, int slack);
// the fewest letters to change, add, drop or swap to make the start of word into query
int prefixDistance(QStringView query, QStringView word, int limit);

// close matches of a query's words, looked for in a text read once for all of them (bit i: words[i])
class Close {
public:
    explicit Close(const Query& q);
    ~Close();
    quint64 forgiving() const { return all_; }  // the words that can have close matches
    // found, with the words that a word of text is close to added
    quint64 in(QStringView text, quint64 found) const;

private:
    struct One;
    std::vector<One> words_;
    quint64 all_ = 0;
};

// where the words, or their close matches, are in text: to show them
struct Span {
    int start = 0, length = 0;
};
QList<Span> spans(const QString& text, const Query& q);
}  // namespace search
