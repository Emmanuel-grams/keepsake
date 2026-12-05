// The welcome, the first time Keepsake opens for someone: what it does, the two keys to remember, and the few choices
// worth making at once (start with Windows, a password, backups). Everything here can be changed later in Settings.
// A portable Keepsake needs its password before it starts: only the password goes with it from PC to PC.
#pragma once
#include <QWidget>

class QLabel;
class QPushButton;
class ToggleSwitch;

class Welcome : public QWidget {
    Q_OBJECT
public:
    explicit Welcome(QWidget* parent = nullptr);
    void refresh(bool hasPassword);  // after the password was set, and when it's shown
    // how many items Windows' own clipboard history (Win+V) has: with some, a row offers to bring them in
    void setWindowsHistory(int n);
    void windowsHistoryDone(bool ok);  // brought in; or not, and it can be tried again


signals:
    void passwordRequested();
    void backupRequested();  // backups set up, after the welcome
    void windowsHistoryRequested();
    void done();

private:
    QLabel *openKeys_ = nullptr, *quickKeys_ = nullptr, *passwordText_ = nullptr;
    QPushButton *password_ = nullptr, *start_ = nullptr, *bringIn_ = nullptr;
    QWidget* windows_ = nullptr;  // the row for Windows' clipboard history, with the line above it
    QLabel* windowsText_ = nullptr;
    ToggleSwitch* startWithWindows_ = nullptr;
};
