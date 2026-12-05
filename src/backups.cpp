// The window's part of backups (backup.h), of the welcome (welcome.h), of crash reports (crashreport.h) and of
// "Report a problem".
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QUrl>
#include <QVBoxLayout>

#include "backup.h"
#include "crashreport.h"
#include "dialogs.h"
#include "history.h"
#include "i18n.h"
#include "mainwindow.h"
#include "motion.h"
#include "settings.h"
#include "settingsdialog.h"
#include "theme.h"
#include "version.h"
#include "welcome.h"
#include "whatsnew.h"
#include "widgets.h"

namespace {
bool g_restart = false;
bool g_crashTold = false;
}  // namespace

bool MainWindow::restarting() { return g_restart; }

void MainWindow::restart() {
    g_restart = true;
    quit();
}

// ---------------------------------------------------------------- backups
void MainWindow::backupIfDue() {
    const Settings& s = settings();
    if (!s.backup || backingUp_ || history_->state() != History::State::Ready) return;
    if (backup::due(s.lastBackup, s.backupDays, QDateTime::currentMSecsSinceEpoch())) backUp(false);
}

void MainWindow::backUp(bool asked) {
    if (backingUp_) return;
    if (history_->state() != History::State::Ready) {
        if (asked) say(tx("Unlock Keepsake first, then back it up."), "lock");
        return;
    }
    const Settings& s = settings();
    if (s.backupFolder.isEmpty()) return;
    const vault::PasswordKey key = backup::openKey(s.backupKey);
    if (!key.valid()) {
        // a copy of the settings from another PC (a portable Keepsake), or another Windows account: it can't be opened here
        backupFailed(tx("The backup password has to be set again on this PC, in Settings › Backups."), asked);
        return;
    }
    const QString folder = s.backupFolder;
    if (!QDir(folder).exists()) {
        backupFailed(tx("The folder %1 isn't there. Is its drive connected?").arg(QDir::toNativeSeparators(folder)), asked);
        return;
    }
    // what's about to be forgotten anyway (hidden items, a private window's copies) stays out
    QList<EntryPtr> items;
    for (const EntryPtr& e : history_->items())
        if (!e->passing()) items << e;
    const QDateTime now = QDateTime::currentDateTime();
    QString path = QDir(folder).filePath(backup::fileName(now));
    for (int n = 2; QFileInfo::exists(path); ++n) path = QDir(folder).filePath(backup::fileName(now).replace(QStringLiteral(".keepsake"), QStringLiteral(" (%1).keepsake").arg(n)));
    backingUp_ = true;
    if (asked) setBusy(true);
    const int count = int(items.size());
    history_->exportTo(path, key, items, true, this, [this, asked, count, folder, path](vault::Status st) {
        backingUp_ = false;
        if (asked) setBusy(false);
        if (st != vault::Status::Ok) {
            QFile::remove(path);
            backupFailed(vault::describe(st), asked);
            return;
        }
        settings().lastBackup = QDateTime::currentMSecsSinceEpoch();
        settings().save();
        backupToldOnce_ = false;
        // the newest stay; older ones go (only Keepsake's own, by their names)
        for (const QString& old : backup::beyond(backup::existing(folder), settings().backupKeep)) QFile::remove(old);
        settings_->setBackupProblem({});
        if (asked) say(count == 1 ? tx("Backed up: 1 item") : tx("Backed up: %1 items").arg(count), "cloud");
    });
}

void MainWindow::backupFailed(const QString& why, bool asked) {
    settings_->setBackupProblem(why);
    if (asked) {
        say(why, "error");
        return;
    }
    if (backupToldOnce_) return;
    backupToldOnce_ = true;
    if (isVisible()) say(tx("The backup couldn't be made. %1").arg(why), "error", tx("Settings"), [this] { openSettings(SettingsPage::Backups); });
    else if (tray_ && QSystemTrayIcon::supportsMessages())
        tray_->showMessage(tx("Keepsake couldn't make its backup"), why, QSystemTrayIcon::Warning, 8000);
}

void MainWindow::restoreBackup() {
    if (!ready()) {
        say(tx("Unlock Keepsake first."), "lock");
        return;
    }
    const QString start = settings().backupFolder.isEmpty() ? folder_ : settings().backupFolder;
    const QString file = QFileDialog::getOpenFileName(this, tx("Restore from a backup"), start,
                                                      tx("Keepsake backups (*.keepsake)") + QStringLiteral(";;") + tx("All files (*)"));
    if (file.isEmpty()) return;
    closeSettings();
    importFiles({file});
}

// ---------------------------------------------------------------- the welcome
bool MainWindow::welcoming() const { return welcome_ && !settings().welcomed && history_->state() == History::State::Ready; }

void MainWindow::welcomeDone() {
    settings().welcomed = true;
    WhatsNew::seen();  // a new install: what's new is all of it, and the welcome said so
    settings().save();
    stateChanged();
}

// ---------------------------------------------------------------- crash reports
void MainWindow::tellAboutCrash() {
    if (g_crashTold) return;
    const QStringList reports = crash::unseen();
    if (reports.isEmpty()) return;
    g_crashTold = true;
    const QString text = crash::read(reports.first());
    Dialog d(this, tx("Keepsake stopped unexpectedly"),
             tx("Sorry about that. Nothing you copied was lost, apart from what was copied in the last moment. Keepsake kept a short report of where it "
                "was; it has nothing you copied in it."));
    auto* view = new QPlainTextEdit(text);
    view->setReadOnly(true);
    QFont mono(theme::monoFamily());
    mono.setPointSizeF(theme::font(theme::Type::Caption).pointSizeF());
    view->setFont(mono);
    view->setMinimumSize(520, 220);
    view->setAccessibleName(tx("The report"));
    d.body()->addWidget(view, 1);
    if (reports.size() > 1) {
        auto* more = theme::label(tx("It happened %1 times since Keepsake last said so. This is the newest report.").arg(reports.size()), theme::Type::Caption, "dim");
        d.body()->addWidget(more);
    }
    auto* folder = d.addButton(tx("Open folder"));
    connect(folder, &QPushButton::clicked, &d, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(crash::folder())); });
    QPushButton* send = nullptr;
    if (crash::canReport()) {
        send = d.addButton(tx("Report the problem…"));
        connect(send, &QPushButton::clicked, &d, [this, &d, text] {
            reportProblem(text);
            d.accept();
        });
    }
    d.addButton(tx("Close"), !send);
    crash::markSeen();
    d.exec();
}

void MainWindow::reportProblem(const QString& report) {
    QString body = tx("What happened, and what were you doing just before?") + QStringLiteral("\n\n\n\n---\n") +
                   QStringLiteral("Keepsake %1, Windows %2%3\n").arg(QStringLiteral(EGCLIP_VERSION), crash::windowsVersion(), portable() ? QStringLiteral(", portable") : QString());
    if (!report.isEmpty()) body += QStringLiteral("\n```\n") + report.left(5000) + QStringLiteral("\n```\n");
    const QString url = crash::reportUrl(report.isEmpty() ? QString() : tx("Keepsake stopped unexpectedly"), body);
    if (url.isEmpty() || !QDesktopServices::openUrl(QUrl(url, QUrl::StrictMode)))
        say(tx("The page for reporting problems couldn't be opened."), "error");
}
