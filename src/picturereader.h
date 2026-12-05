// The text in the pictures of the history, read by Windows on this PC (winrt.h) and kept with each picture, encrypted
// like the rest, so that search finds a screenshot by what's written in it. A picture at a time, newest first, with a
// pause after each: new pictures a moment after they're copied, older ones once Keepsake has started. When all are
// read nothing runs. Pictures from private windows aren't read, and text that looks like a password isn't kept.
// Settings › What is kept turns it off; what was read is forgotten then.
#pragma once
#include <QObject>
#include <QString>
#include <QTimer>

class History;

class PictureReader : public QObject {
    Q_OBJECT
public:
    explicit PictureReader(History* history, QObject* parent = nullptr);
    void apply();  // after the setting changed
    bool reading() const { return reading_ != 0; }
    void readNow() { next(); }  // the next picture without waiting (tests)

private:
    void soon(int ms);
    void next();
    void done(quint64 id, QString text);
    History* h_;
    QTimer later_;
    quint64 reading_ = 0;      // the picture being read now
    bool unreadable_ = false;  // Windows reads no text on this PC: not tried again until Keepsake starts again
    bool on_;                  // the setting, as it was
};
