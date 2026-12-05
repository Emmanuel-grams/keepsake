// The person's own rules for what they copy (Settings › What is kept › Rules): when a copy comes from an app or a
// website, or its text has some words or matches a pattern, it gets a tag, loses its formatting, is hidden like a
// password, is pinned, or isn't kept at all. Used by the watcher on every copy, top rule first.
#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

struct Rule {
    // when: "app" (match: its program file, "Code.exe"), "site" (a host, "docs.google.com"; its pages and subdomains
    // too), "words" (the text has them, any case), "pattern" (a regular expression the text matches)
    QString when = QStringLiteral("app");
    QString match;
    // then: "tag" (with tag), "plain" (kept without formatting), "hide" (like a password), "pin", "skip" (not kept)
    QString then = QStringLiteral("tag");
    QString tag;
    bool operator==(const Rule&) const = default;
};

namespace rules {
// what is known about a copy, as far as the rules ask
struct Copy {
    QString exe;   // the app's program file
    QString site;  // the host of the page it was copied from, or of the link that was copied
    QString text;  // its text; empty for a picture
};
struct Outcome {
    bool skip = false, plain = false, hide = false, pin = false;
    QStringList tags;
    int skippedBy = -1;  // the rule that left it out
};
bool slowPattern(const QString& pattern);  // a repeat inside a repeat, like (a+)+: too slow on some text to be used
bool valid(const Rule& r);  // a rule that can match something: a pattern that is a regular expression, a tag for "tag"
bool matches(const Rule& r, const Copy& c);
Outcome apply(const QList<Rule>& list, const Copy& c);

// the website a copy came from: browsers write its address into the HTML they put on the clipboard (CF_HTML's
// SourceURL); a copied link is its own. Lower case, without "www."
QString siteOf(const QByteArray& cfHtml, const QString& text);
bool sameSite(const QString& host, const QString& want);  // "docs.google.com" is "google.com"'s, not the other way

// in words, for the list of rules: "Copied in Visual Studio Code", "Add the tag #code"
QString whenText(const Rule& r, const QString& appName = {});
QString thenText(const Rule& r);
const char* icon(const Rule& r);

QList<Rule> load(const QStringList& stored);  // in settings.ini: one line per rule
QStringList store(const QList<Rule>& list);
}  // namespace rules
