// Small things done to text in Keepsake: its case, its spaces and lines; links without the parts that only track who
// clicked them; and, word by word, what two texts differ in.
#pragma once
#include <QList>
#include <QLocale>
#include <QString>

namespace textops {
enum class Change {
    Upper, Lower, Title, Sentence,                         // its case
    Tidy, Join, Sort, Unique,                              // its spaces and lines
    FormatJson, CompactJson, Dedent,                       // code: JSON indented with two spaces (its keys in their order), on one line; less indent
    UrlEncode, UrlDecode, Base64Encode, Base64Decode,      // the encodings of the web
    Calculate, AddResult, Units, Group, Ungroup,           // numbers: a sum worked out (alone, or after it), metric and US units, 1,234,567
};
struct ChangeInfo {
    Change change;
    const char* what;  // in English: tx() it to show it
    int group;         // the menu has a line between groups
    bool onlyFitting;  // in the menu only for text it changes (JSON for JSON); the others are there, greyed out
};
const QList<ChangeInfo>& changes();  // in the order the menu has them
QString apply(Change c, const QString& text);  // the same text, where it doesn't fit (Base64 decode of what isn't Base64)
bool looksLikeCode(const QString& text);  // braces, semicolons, indented lines: shown in a fixed-width font
// formatted text (HTML, as it was copied) in Markdown: bold, italics, links, headings, lists, tables, code
QString markdownOf(const QString& html);
// the numbers are read and written as Keepsake's language does (i18n::locale()); the tests choose their own
void setNumberLocale(const QLocale* l);

// A link, as it would be without utm_source, fbclid and the like. The same text if it isn't one link, or has
// nothing to take out. removed: how many parts went
QString cleanLink(const QString& text, int* removed = nullptr);

// the two texts, word by word: what both have, what only the first has, what only the second has
struct Piece {
    enum Kind { Same, Removed, Added } kind;
    QString text;
};
QList<Piece> compare(const QString& a, const QString& b);

// several texts as one: on lines of their own, with a blank line between them, side by side with spaces, or with commas
enum class Join { Lines, Paragraphs, Spaces, Commas };
QString join(const QStringList& parts, Join how);
}  // namespace textops
