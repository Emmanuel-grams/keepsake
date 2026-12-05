// When Keepsake fails: a short report in the crashes folder of its data, and the next start says so and offers to
// send it. A report says only where the program was: the error's code, the call stack as module+offset, Keepsake's
// version and Windows'. Never anything from memory, so never anything that was copied. tools\crash-lines.ps1 turns the
// offsets into lines of the source, with the build's unstripped program.
#pragma once
#include <QString>
#include <QStringList>

namespace crash {
void install(const QString& folder);  // first thing in main; the folder is made when there's something to write
QString folder();
QStringList unseen();                 // reports the person wasn't told about yet, newest first
void markSeen();                      // told: they stay (the newest 20) for "Report a problem"
QString read(const QString& path);
QString windowsVersion();             // "10.0.26200"

bool canReport();                     // this build knows where problems are reported (build.ps1 -ReportUrl)
// that page, with the title and the text filled in: the person reads them there before they send anything
QString reportUrl(const QString& title, const QString& body);
void crashForTesting();               // EGCLIP_CRASH_TEST: an access violation, to see the report
}  // namespace crash
