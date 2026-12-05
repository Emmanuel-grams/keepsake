// Snippets: text kept on purpose, with a name, to be pasted again and again. A snippet can be a template: its fields
// are words in braces, "Dear {name}," filled in when it's used. A few fill themselves in:
//   {date}  today's date      {time}  the time now      {clipboard}  what's on the clipboard
// "{{" and "}}" are braces themselves.
#pragma once
#include <QHash>
#include <QString>
#include <QStringList>

namespace snippets {
// the fields the person fills in, in the order they first appear; the ones that fill themselves in aren't among them
QStringList fields(const QString& text);
bool isTemplate(const QString& text);  // it has fields, or ones that fill themselves in
// the text with its fields filled in: values for the person's fields, the clipboard's text for {clipboard}
QString fill(const QString& text, const QHash<QString, QString>& values, const QString& clipboard = {});
}  // namespace snippets
