// What's new: what VERSION brought (and the version before it, on the page), in two places.
//   WhatsNew      a small card above the history, once, after Keepsake was updated to a version that brings something
//                 worth saying: its biggest few things, with "See all" and "Got it".
//   WhatsNewPage  all of it, as a page like Settings', grouped by what people do; some things can be tried from there.
// A new install shows neither: the welcome says what there is. Settings › About opens the page.
#pragma once
#include <QWidget>

class QLabel;
class QPushButton;
class QScrollArea;

namespace whatsnew {
enum class Try { Nothing, Rules, Colour, Windows, FindSetting, DesktopIcon };  // what a row's button does: the window does it (MainWindow)
int count();  // how many new things VERSION has
}  // namespace whatsnew

class WhatsNew : public QWidget {
    Q_OBJECT
public:
    static constexpr const char* VERSION = "1.3.0";  // the version these notes are about
    explicit WhatsNew(QWidget* parent = nullptr);
    static bool due();   // updated from an older version, and not put away since
    static void seen();  // put away; also after a new install's welcome
    void refresh();      // with the keys as they are now (they can be changed in Settings)

signals:
    void done();  // "Got it"
    void more();  // "See all"

protected:
    void changeEvent(QEvent* e) override;

private:
    QLabel* title_;
    QPushButton* more_;
    QList<QLabel*> rows_, icons_;
};

class WhatsNewPage : public QWidget {
    Q_OBJECT
public:
    explicit WhatsNewPage(QWidget* parent = nullptr);
    void refresh();  // made anew: the keys as they are now

signals:
    void tryIt(whatsnew::Try what);

private:
    QScrollArea* scroll_;
};
