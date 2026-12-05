// Making the app usable for everyone: contrast, sizes, motion, reading, speech, screen readers.
#pragma once
#include <QString>
#include <QStringList>

class QSettings;
class QWidget;

namespace access {
struct Options {
    int scale = 0;                  // percent; 0: as Windows' text size
    QString contrast = "auto";      // "auto": with Windows; "on"; "off"
    QString contrastTheme = "contrast";  // or "contrast_light"
    QString colors;                 // "" | "redgreen" | "blueyellow": colours that can be told apart
    bool reduceMotion = false;      // Windows' own setting counts as well
    int pace = 100;                 // how long animations take, percent
    bool glide = true;              // the text cursor glides
    bool strongFocus = false;       // a thick frame around what has the keyboard
    bool tabButtons = true;         // Tab reaches the buttons
    bool bigTargets = false;        // scroll bars, splitters, small buttons
    int caret = 2;                  // pixels
    bool blink = true;
    QString readingFont;            // for notes
    bool uiFont = false;            // and for the interface
    int lineSpacing = 100, letterSpacing = 100, wordSpacing = 0;  // percent, percent, pixels
    QString mark = "soft";          // the line with the cursor: "none", "soft", "strong"
    bool dimOthers = false;         // only the paragraph with the cursor stands out
    int messages = 1;               // how long they stay: 1, 2 (longer), 3 (until closed)
    bool sounds = false;
    bool announce = true;           // to screen readers
    QString voice;
    int rate = 0, volume = 100;     // -10 to 10
    bool follow = true;             // marks the word being read
};
Options& opt();
void load(QSettings* qs);
void save(QSettings* qs);
void apply();                        // after changes; everything that shows it repaints
int scaleAtStart();                  // percent, before there is a QApplication
int windowsTextScale();
bool windowsContrast();
bool motion();
int toastTime(int usual);            // 0: until closed
void announce(const QString& text, QWidget* where = nullptr, bool important = false);
void failed();                       // a sound, where they are on
QStringList readingFonts();          // those that are installed
void installInterfaces();            // what screen readers see of the parts that are drawn
double lineExtra(double height);     // added to each line
}  // namespace access
