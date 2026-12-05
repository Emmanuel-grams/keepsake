// The window's newer features (mainwindow.h lists them): Windows Hello, editing, tags, snippets and templates, narrowing
// the list, pasting one after another or together, the numbers for Ctrl+1 to 9, the text in pictures and on the screen,
// and updates.
#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDateTime>
#include <QFileInfo>
#include <QGuiApplication>
#include <QFontMetrics>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QScreen>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QToolButton>
#include <algorithm>

#include "access.h"
#include "crypto.h"
#include "detailpanel.h"
#include "dialogs.h"
#include "history.h"
#include "historymodel.h"
#include "i18n.h"
#include "keymap.h"
#include "mainwindow.h"
#include "rowdelegate.h"
#include "sensitive.h"
#include "settings.h"
#include "screentext.h"
#include "settingsdialog.h"
#include "snippets.h"
#include "theme.h"
#include "update.h"
#include "watcher.h"
#include "widgets.h"
#include "winrt.h"
#include "winsys.h"

// text made here, not copied: a new item (History::add), or only for the clipboard (id 0)
EntryPtr MainWindow::textEntry(const QString& text) {
    auto e = std::make_shared<Entry>();
    e->kind = entry::kindOfText(text);
    e->text = text;
    e->source = QStringLiteral("Keepsake");
    e->hash = entry::hashText(text);
    if (settings().secrets != u"keep") {
        e->why = sensitive::check(text);
        if (!e->why.isEmpty()) e->flags |= flag::Sensitive;
    }
    return e;
}

// in the order they were copied
QList<EntryPtr> MainWindow::oldestFirst(QList<EntryPtr> items) {
    items.removeIf([](const EntryPtr& e) { return !e; });
    std::stable_sort(items.begin(), items.end(), [](const EntryPtr& a, const EntryPtr& b) { return a->time < b->time; });
    return items;
}

namespace {
QAction* choice(QMenu* m, const QString& text, bool on, const std::function<void()>& f) {
    QAction* a = m->addAction(text);
    a->setCheckable(true);
    a->setChecked(on);
    QObject::connect(a, &QAction::triggered, m, f);
    return a;
}

QString daysText(int days) { return days == 0 ? tx("Today") : days == 1 ? tx("Since yesterday") : tx("Last %1 days").arg(days); }
}  // namespace

// ---------------------------------------------------------------- Windows Hello
void MainWindow::updateHello() {
    if (!hello_) return;
    hello_->setVisible(!settings().helloKey.isEmpty() && history_->hasPassword());
    hello_->setEnabled(!helloAsking_ && !unlocking_);
}

void MainWindow::helloUnlock() {
    if (helloAsking_ || unlocking_ || history_->state() != History::State::Locked) return;
    const QByteArray sealed = settings().helloKey, challenge = settings().helloChallenge;
    if (sealed.isEmpty() || challenge.isEmpty()) return;
    // Windows Hello isn't held up by the wait after wrong passwords: it can't be guessed, and Windows counts its own tries
    helloAsking_ = true;
    helloAsked_ = true;
    lockError_->hide();
    updateHello();
    QPointer<MainWindow> self(this);
    hello::sign(challenge, false, this, [self, sealed, challenge](hello::Result r, const QByteArray& signature) {
        if (!self) return;
        self->helloAsking_ = false;
        self->updateHello();
        auto problem = [self](const QString& text) {
            self->lockError_->setText(text);
            self->lockError_->show();
            self->lockField_->setFocus();
            access::announce(text, self->lockField_, true);
        };
        if (r == hello::Result::Canceled) {
            self->lockField_->setFocus();
            return;
        }
        if (r == hello::Result::Unavailable) {
            // set up anew (a new PIN takes Windows Hello's keys with it), or not here now (a remote session)
            hello::available(self, [self, problem](bool there) {
                if (!self) return;
                if (there) {
                    SettingsPage::forgetHello();
                    self->updateHello();
                    self->settings_->refresh();
                    problem(tx("Windows Hello was set up anew, so it no longer opens Keepsake. Enter your password, then turn it on again in Settings › "
                               "Privacy and security."));
                } else {
                    problem(tx("Windows Hello isn't available right now. Enter your password."));
                }
            });
            return;
        }
        QByteArray key;
        if (r != hello::Result::Ok || !crypto::openWithSignature(signature, challenge, sealed, &key)) {
            problem(tx("Windows Hello couldn't open Keepsake. Enter your password."));
            return;
        }
        self->unlocking_ = true;
        self->byHello_ = true;
        self->unlock_->setEnabled(false);
        self->unlock_->setText(tx("Unlocking…"));
        self->updateHello();
        self->setBusy(true);
        self->history_->unlockWithKey(key);
        crypto::wipe(key);
    });
}

// ---------------------------------------------------------------- editing and tags
void MainWindow::editChosen() {
    if (!ready() || pages_->currentWidget() != historyPage_) return;
    const EntryPtr e = current();
    if (!e) return;
    if (e->snippet()) {
        QString name = e->title, text = e->text;
        QStringList tags = e->tags;
        if (!editSnippet(this, tx("Edit snippet"), &name, &text, &tags)) return;
        history_->editSnippet(e->id, name, text);
        history_->setTags({e->id}, tags);
        updateFilterButton();
        say(tx("Snippet saved"), "check");
        return;
    }
    if (!e->editable()) {
        say(tx("Only text, links and colours can be edited."), "info");
        return;
    }
    if (e->sensitive()) {
        say(tx("Hidden items can't be edited. If it's harmless, choose “It isn't secret” first."), "shield");
        return;
    }
    QString text = e->text;
    const EditResult r = editText(this, &text);
    if (r == EditResult::Cancel || text.isEmpty()) return;
    if (r == EditResult::Save) {
        if (text == e->text) return;
        history_->edit(e->id, text);
        say(tx("Saved. Enter pastes it."), "check");
        return;
    }
    const EntryPtr n = textEntry(text);
    n->tags = e->tags;
    const EntryPtr added = history_->add(n);
    keep_ = added->id;
    select(model_->rowOf(added->id));
    say(tx("Saved as a new item. Enter pastes it."), "check");
}

void MainWindow::nameChosen() {
    if (!ready() || pages_->currentWidget() != historyPage_) return;
    const EntryPtr e = current();
    if (!e) return;
    if (e->snippet()) {  // its name is part of the snippet
        editChosen();
        return;
    }
    QString name = e->title;
    if (!askName(this, &name) || name == e->title) return;
    history_->setTitle(e->id, name);
    say(name.isEmpty() ? tx("The name is taken away") : tx("Named. Search finds it by its name."), "rename");
}

void MainWindow::eraseLater(const QList<EntryPtr>& items, qint64 in, bool once) {
    if (!ready() || items.isEmpty()) return;
    QList<quint64> ids;
    for (const EntryPtr& e : items) ids << e->id;
    history_->setForget(ids, in > 0 ? QDateTime::currentMSecsSinceEpoch() + in : 0, once);
    if (once) say(items.size() == 1 ? tx("It's erased once it's pasted or copied") : tx("Each is erased once it's pasted or copied"), "timer");
    else if (in > 0) say(entry::forgetText(*items.first()), "timer");
    else say(items.size() == 1 ? tx("It won't be erased later") : tx("They won't be erased later"), "timer");
}

void MainWindow::tagChosen() {
    if (!ready() || pages_->currentWidget() != historyPage_) return;
    const QList<EntryPtr> items = chosen();
    if (items.isEmpty()) return;
    QStringList common = items.first()->tags;  // the tags they all have
    for (const EntryPtr& e : items) common.removeIf([&](const QString& t) { return !e->tags.contains(t, Qt::CaseInsensitive); });
    QStringList out;
    if (!askTags(this, common, history_->allTags(), &out)) return;
    QList<quint64> ids;
    for (const EntryPtr& e : items) ids << e->id;
    if (items.size() == 1) {
        history_->setTags(ids, out);
    } else {  // tags only some of them have stay
        for (const QString& t : std::as_const(common))
            if (!out.contains(t, Qt::CaseInsensitive)) history_->addTag(ids, t, false);
        for (const QString& t : std::as_const(out)) history_->addTag(ids, t, true);
    }
    updateFilterButton();
}

// ---------------------------------------------------------------- snippets and templates
void MainWindow::newSnippet(const QString& text) {
    if (!ready()) return;
    closeSettings();
    QString name = text.section(u'\n', 0, 0).simplified().left(40), body = text;
    QStringList tags;
    if (!editSnippet(this, tx("New snippet"), &name, &body, &tags)) return;
    const EntryPtr e = history_->addSnippet(name, body, tags);
    if (!e) return;
    keep_ = e->id;
    if (model_->filter() != HistoryModel::Snippets) chips_[HistoryModel::Snippets]->click();
    search_->clear();
    select(model_->rowOf(e->id));
    say(snippets::isTemplate(body) ? tx("Snippet saved. Its blanks are filled in each time you use it.") : tx("Snippet saved"), "snippet");
}

void MainWindow::useTemplate(const EntryPtr& s, bool plain, bool paste) {
    const QStringList fields = snippets::fields(s->text);
    const bool into = paste && summoned_ && settings().pasteAfterPick && target_;
    if (!fields.isEmpty() && !fillTemplate(this, s->title, fields, &blanks_, into ? tx("Paste") : tx("Copy"))) return;
    const EntryPtr filled = textEntry(snippets::fill(s->text, blanks_, QGuiApplication::clipboard()->text()));
    s->uses += 1;
    history_->used(s);
    pick(filled, plain, paste);
}

// ---------------------------------------------------------------- narrowing the list: an app, a tag, a time
void MainWindow::setNarrow(const QString& app, const QString& tag, int days) {
    HistoryModel::Narrow n;
    n.app = app;
    n.tag = tag;
    n.days = days;
    if (n == model_->narrow()) return;
    model_->setNarrow(n);
    updateFilterButton();
    select(0);
    updateEmpty();
    updateStatus();
}

void MainWindow::updateFilterButton() {
    if (!filterBtn_) return;
    const HistoryModel::Narrow& n = model_->narrow();
    QStringList parts;
    if (!n.app.isEmpty()) parts << n.app;
    if (!n.tag.isEmpty()) parts << u'#' + n.tag;
    if (n.days >= 0) parts << daysText(n.days);
    const QString all = parts.join(QStringLiteral(" · "));
    filterBtn_->setText(parts.isEmpty() ? tx("Filter") : filterBtn_->fontMetrics().elidedText(all, Qt::ElideRight, 200));
    filterBtn_->setToolTip(parts.isEmpty() ? tx("Show only what came from one app, has a tag, or was copied lately") : tx("Showing only: %1").arg(all));
    filterBtn_->setAccessibleName(parts.isEmpty() ? tx("Filter") : tx("Filter: %1").arg(all));
    filterBtn_->setChecked(n.any());
    fitChips();
}

void MainWindow::fitChips() {
    if (!chipsRow_ || !moreChips_ || !filterBtn_) return;
    const int gap = chipsRow_->layout()->spacing();
    const QMargins m = chipsRow_->layout()->contentsMargins();
    const int width = chipsRow_->width() - m.left() - m.right();
    int all = 0;
    for (QToolButton* b : std::as_const(chips_)) all += b->sizeHint().width() + gap;
    // the filter keeps its words while it's narrowing the list, or while there's room for them
    filterBtn_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    if (!model_->narrow().any() && all + filterBtn_->sizeHint().width() > width) filterBtn_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    int room = width - filterBtn_->sizeHint().width() - gap;
    QList<QToolButton*> hidden;
    if (all > room) {
        room -= moreChips_->width() + gap;
        QToolButton* on = nullptr;
        for (QToolButton* b : std::as_const(chips_))
            if (b->isChecked()) on = b;
        if (on) room -= on->sizeHint().width() + gap;
        for (QToolButton* b : std::as_const(chips_)) {
            if (b == on) continue;
            const int w = b->sizeHint().width() + gap;
            if (hidden.isEmpty() && w <= room) room -= w;  // in their order: after the first that doesn't fit, the rest go too
            else hidden << b;
        }
    }
    for (QToolButton* b : std::as_const(chips_)) b->setVisible(!hidden.contains(b));
    moreChips_->setVisible(!hidden.isEmpty());
    hiddenChips_ = hidden;
}

void MainWindow::filterMenu() {
    if (!ready()) return;
    const HistoryModel::Narrow n = model_->narrow();
    QMenu m(this);
    QMenu* apps = m.addMenu(theme::icon("monitor"), n.app.isEmpty() ? tx("From any app") : tx("From %1").arg(n.app));
    choice(apps, tx("Any app"), n.app.isEmpty(), [this, n] { setNarrow({}, n.tag, n.days); });
    apps->addSeparator();
    const QStringList appList = history_->allApps();
    for (const QString& a : appList.mid(0, 25)) choice(apps, a, a == n.app, [this, n, a] { setNarrow(a, n.tag, n.days); });
    if (appList.isEmpty()) apps->addAction(tx("Nothing copied yet"))->setEnabled(false);

    QMenu* tags = m.addMenu(theme::icon("tag"), n.tag.isEmpty() ? tx("With any tag or none") : tx("Tagged #%1").arg(n.tag));
    choice(tags, tx("Any tag or none"), n.tag.isEmpty(), [this, n] { setNarrow(n.app, {}, n.days); });
    tags->addSeparator();
    const QStringList tagList = history_->allTags();
    for (const QString& t : tagList.mid(0, 40)) choice(tags, u'#' + t, t.compare(n.tag, Qt::CaseInsensitive) == 0, [this, n, t] { setNarrow(n.app, t, n.days); });
    if (tagList.isEmpty()) {
        const QString k = keymap::text(QStringLiteral("tags"));
        tags->addAction(k.isEmpty() ? tx("No tags yet. “Tags…” in an item's menu gives it some.") : tx("No tags yet. %1 gives the chosen items some.").arg(k))
            ->setEnabled(false);
    }

    QMenu* when = m.addMenu(theme::icon("clock"), n.days < 0 ? tx("Copied any time") : daysText(n.days));
    choice(when, tx("Any time"), n.days < 0, [this, n] { setNarrow(n.app, n.tag, -1); });
    when->addSeparator();
    for (int d : {0, 1, 7, 30}) choice(when, daysText(d), n.days == d, [this, n, d] { setNarrow(n.app, n.tag, d); });

    m.addSeparator();
    m.addAction(theme::icon("clear"), tx("Clear filters"), this, [this] { setNarrow({}, {}, -1); })->setEnabled(n.any());
    const QSize s = m.sizeHint();
    m.exec(filterBtn_->mapToGlobal(QPoint(filterBtn_->width() - s.width(), filterBtn_->height() + 4)));
    updateFilterButton();  // the button checks itself when clicked
}

// ---------------------------------------------------------------- pasting several
void MainWindow::pasteInOrder(QList<EntryPtr> items) {
    items = oldestFirst(items);
    if (items.size() < 2) {
        if (!items.isEmpty()) pick(items.first());
        return;
    }
    stopQueue();
    const QKeySequence keys(settings().nextHotkey);
    if (!host_->setNextHotkey(keys)) {
        say(tx("%1 is taken by another app. Choose another shortcut to paste the next one in Settings › General.").arg(winsys::keysText(keys)), "warning");
        return;
    }
    queue_ = items;
    queueAt_ = 0;
    const QString k = winsys::keysText(keys);
    const QString how = tx("Pasting %1 items one after another, in the order they were copied. Press %2 in any app for each next one.").arg(items.size()).arg(k);
    const bool into = summoned_ && settings().pasteAfterPick && target_;
    if (into) {
        // the window goes, so the news goes to the notification area
        if (tray_) tray_->showMessage(QStringLiteral("Keepsake"), how, QSystemTrayIcon::Information, 6000);
        const quintptr target = target_;
        summoned_ = false;
        hide();
        queueAt_ = 1;
        QPointer<MainWindow> self(this);
        const EntryPtr first = items.first();
        watcher_->put(first, false, [self, first, target](bool ok) {
            if (!self) return;
            if (!ok) {
                self->stopQueue(tx("That couldn't be put on the clipboard. Another app may be using it; try again."));
                return;
            }
            first->uses += 1;
            self->history_->used(first);
            winsys::pasteInto(target);
        });
    } else {
        // the first one goes on the clipboard, for Ctrl+V; the shortcut pastes each next one
        queueAt_ = 1;
        watcher_->put(items.first(), false, {});
        say(tx("The first of %1 is on the clipboard. Paste it, then press %2 for each next one.").arg(items.size()).arg(k), "queue", tx("Stop"),
            [this] { stopQueue(tx("Pasting one after another stopped")); });
    }
    updateStatus();
}

void MainWindow::pasteNext() {
    if (!form_.isEmpty()) {  // the shortcut was pressed in the form's first field
        const QList<EntryPtr> items = form_;
        form_.clear();
        host_->setNextHotkey({});
        const quintptr fg = winsys::foreground();
        if (fg && fg != quintptr(winId())) fillNext(items, 0, fg);
        return;
    }
    if (queue_.isEmpty()) {
        host_->setNextHotkey({});
        return;
    }
    if (queueAt_ >= queue_.size()) {
        stopQueue();
        return;
    }
    const EntryPtr e = queue_[queueAt_++];
    const int at = queueAt_, all = int(queue_.size());
    const quintptr fg = winsys::foreground();
    const quintptr target = fg && fg != quintptr(winId()) ? fg : 0;
    QPointer<MainWindow> self(this);
    watcher_->put(e, false, [self, e, target, at, all](bool ok) {
        if (!self) return;
        if (!ok) {
            self->queueAt_ = at - 1;  // the same one again with the next press
            return;
        }
        e->uses += 1;
        self->history_->used(e);
        if (target) winsys::pasteInto(target);
        if (at >= all) self->stopQueue(tx("All %1 pasted").arg(all));
        else self->updateStatus();
    });
}

void MainWindow::stopQueue(const QString& why) {
    const bool was = !queue_.isEmpty() || !form_.isEmpty();
    form_.clear();
    queue_.clear();
    queueAt_ = 0;
    host_->setNextHotkey({});
    if (!was) return;
    updateStatus();
    if (!why.isEmpty() && isVisible()) say(why, "queue");
}

// ---------------------------------------------------------------- filling in a form
void MainWindow::fillForm(QList<EntryPtr> items) {
    items = oldestFirst(items);
    if (items.isEmpty()) return;
    stopQueue();
    const bool into = summoned_ && settings().pasteAfterPick && target_;
    if (into) {  // opened from the form: the text cursor is in the first field already
        const quintptr target = target_;
        summoned_ = false;
        hide();
        fillNext(items, 0, target);
        return;
    }
    const QKeySequence keys(settings().nextHotkey);
    if (!host_->setNextHotkey(keys)) {
        say(tx("%1 is taken by another app. Choose another shortcut to paste the next one in Settings › General.").arg(winsys::keysText(keys)), "warning");
        return;
    }
    form_ = items;
    say(tx("Click the first field, then press %1 to fill in %2 items.").arg(winsys::keysText(keys)).arg(items.size()), "form", tx("Stop"),
        [this] { stopQueue(tx("Filling in stopped")); });
    updateStatus();
}

// one item into the field that has the text cursor, Tab, and the next; it stops when another window comes forward
void MainWindow::fillNext(QList<EntryPtr> items, int at, quintptr target) {
    if (at >= items.size()) return;
    const int all = int(items.size());
    if (at > 0 && winsys::foreground() != target) {
        tellAside(tx("Filling in stopped after %1 of %2: another window came forward.").arg(at).arg(all), "warning", target);
        return;
    }
    const EntryPtr e = items[at];
    QPointer<MainWindow> self(this);
    watcher_->put(e, true, [self, e, items, at, all, target](bool ok) {
        if (!self) return;
        if (!ok) {
            self->tellAside(tx("Filling in stopped: the clipboard was busy. Try again."), "warning", target);
            return;
        }
        e->uses += 1;
        self->history_->used(e);
        winsys::pasteInto(target);
        // the app reads the clipboard as Ctrl+V comes; only then Tab, and the next one
        QTimer::singleShot(380, self, [self, items, at, all, target] {
            if (!self) return;
            if (at + 1 >= all) {
                self->tellAside(all == 1 ? tx("Filled in") : tx("%1 items filled in").arg(all), "check", target);
                return;
            }
            if (winsys::foreground() != target) {
                self->tellAside(tx("Filling in stopped after %1 of %2: another window came forward.").arg(at + 1).arg(all), "warning", target);
                return;
            }
            winsys::pressTab(target);
            QTimer::singleShot(160, self, [self, items, at, target] {
                if (self) self->fillNext(items, at + 1, target);
            });
        });
    });
}

void MainWindow::tellAside(const QString& text, const QString& icon, quintptr target) {
    if (!note_) return;
    QRect at = target ? winsys::caretRect(target, true) : QRect();
    if (at.isEmpty()) {
        const QPoint p = QCursor::pos();
        at = QRect(p.x() - 1, p.y() - 2, 2, 24);
    }
    const theme::Tokens& k = theme::t();
    note_->say(text, icon, icon == u"check" ? k.good : icon == u"warning" ? k.warn : k.info, at, icon == u"warning" ? 6000 : 2600);
}

void MainWindow::pasteTogether(QList<EntryPtr> items, bool paste) {
    items = oldestFirst(items);
    QStringList parts;
    bool secret = false;
    for (const EntryPtr& e : std::as_const(items)) {
        if (e->kind == Kind::Picture) continue;
        parts << e->text;
        secret = secret || e->sensitive();
    }
    if (parts.isEmpty()) {
        say(tx("Pictures can't be joined. Choose text, links or files."), "info");
        return;
    }
    const EntryPtr joined = textEntry(parts.join(u'\n'));
    if (secret) joined->flags |= flag::Sensitive;  // treated like the secret it holds: kept from Windows' clipboard history, cleared after a while
    pick(joined, true, paste);
}

// ---------------------------------------------------------------- the numbers for Ctrl+1 to 9
void MainWindow::showNumbers(bool on) {
    on = on && ready() && pages_->currentWidget() == historyPage_ && isActiveWindow() && model_->rowCount() > 0;
    if (delegate_->numbers() == on) return;
    delegate_->setNumbers(on);
    list_->viewport()->update();
}

// ---------------------------------------------------------------- the text in a picture
void MainWindow::readText(const EntryPtr& e) {
    if (!e || e->kind != Kind::Picture || !ready()) return;
    QPointer<MainWindow> self(this);
    auto keep = [self](const QString& t) {
        const EntryPtr added = self->history_->add(textEntry(t));
        self->keep_ = added->id;
        if (const int row = self->model_->rowOf(added->id); row >= 0) self->select(row);
        self->watcher_->put(added, false, [self, added](bool done) {
            if (!self) return;
            self->say(done ? tx("The text in the picture is copied, and kept as a new item") : tx("The text is kept as a new item, but couldn't be copied."),
                      done ? "check" : "warning");
        });
    };
    if (!e->seen.isEmpty()) return keep(e->seen);  // read already (picturereader.h)
    setBusy(true);
    say(tx("Reading the text in the picture…"), "scan");
    history_->picture(e->id, this, [self, keep](const QByteArray& png) {
        if (!self) return;
        QImage img;
        if (png.isEmpty() || !img.loadFromData(png, "PNG")) {
            self->setBusy(false);
            self->say(tx("The picture can't be read from the disk."), "error");
            return;
        }
        ocr::read(img, self, [self, keep](bool ok, const QString& text) {
            if (!self) return;
            self->setBusy(false);
            if (!ok) {
                self->say(tx("Windows can't read text yet. Add a language in Settings › General › Languages it reads."), "warning");
                return;
            }
            const QString t = text.trimmed();
            if (t.isEmpty()) {
                self->say(tx("No text was found in this picture. In another language? Add it in Settings › General."), "info");
                return;
            }
            keep(t);
        });
    });
}

// ---------------------------------------------------------------- text from the screen
void MainWindow::copyFromScreen(From from) {
    if (picker_->active()) return;
    if (note_) note_->hide();  // the last note isn't part of what's read
    // Keepsake's own window steps aside, and comes back after; not when it's only somewhere behind
    const bool back = isVisible() && !isMinimized() && isActiveWindow();
    if (back) hide();
    // a menu or the window fades away first; the shortcut stops the screen at once, so an open menu or tooltip can be
    // read as well
    const int wait = back ? 250 : from == From::Tray ? 200 : 0;
    QPointer<MainWindow> self(this);
    QTimer::singleShot(wait, this, [self, back] {
        if (!self) return;
        const bool started = self->picker_->start(
            [self, back](QImage part, const QRect& where, quintptr window) {
                if (self) self->readScreen(std::move(part), where, window, back);
            },
            [self, back] {
                if (self && back) self->showFromTray();
            });
        if (started) return;
        if (back) {
            self->showFromTray();
            self->say(tx("The screen couldn't be read. Try again."), "warning");
        } else if (const QScreen* s = QGuiApplication::screenAt(QCursor::pos())) {
            self->note_->say(tx("The screen couldn't be read. Try again."), "warning", theme::t().warn, QRect(s->geometry().center(), QSize(1, 1)), 4000);
        }
    });
}

// ---------------------------------------------------------------- a colour from the screen
void MainWindow::pickColor(From from) {
    if (picker_->active()) return;
    if (note_) note_->hide();
    const bool back = isVisible() && !isMinimized() && isActiveWindow();
    if (back) hide();
    const int wait = back ? 250 : from == From::Tray ? 200 : 0;
    QPointer<MainWindow> self(this);
    QTimer::singleShot(wait, this, [self, back] {
        if (!self) return;
        const bool started = self->picker_->start(
            [self, back](QImage part, const QRect& where, quintptr window) {
                if (self && !part.isNull()) self->colorPicked(part.pixelColor(0, 0), where, window, back);
            },
            [self, back] {
                if (self && back) self->showFromTray();
            },
            ScreenPicker::Mode::Color);
        if (started) return;
        if (back) {
            self->showFromTray();
            self->say(tx("The screen couldn't be read. Try again."), "warning");
        }
    });
}

void MainWindow::colorPicked(const QColor& c, const QRect& where, quintptr window, bool back) {
    const winsys::App app = winsys::appOf(window);
    const QString hex = c.name(QColor::HexRgb).toUpper();
    EntryPtr e = textEntry(hex);
    if (!app.exe.isEmpty()) {
        e->source = app.name;
        e->sourceExe = app.exe;
    }
    const bool paused = watcher_->paused();
    if (!paused && ready()) {
        e = history_->add(e);
        keep_ = e->id;
        if (const int row = model_->rowOf(e->id); row >= 0) select(row);
    }
    QString said = tx("Copied %1").arg(hex);
    if (paused) said += QLatin1Char(' ') + tx("Recording is paused, so it isn't kept.");
    QPointer<MainWindow> self(this);
    watcher_->put(e, false, [self, said, c, where, back](bool ok) {
        if (!self) return;
        const QString text = ok ? said : tx("The colour couldn't be copied. Try again.");
        if (back) {
            self->showFromTray();
            self->say(text, ok ? "color" : "warning");
            return;
        }
        // the note's icon in the colour itself
        self->note_->say(text, ok ? "color" : "warning", ok ? c : theme::t().warn, where.adjusted(-12, -12, 12, 12), ok ? 2600 : 5000);
    });
}

// Something was copied somewhere and kept: the note that text read from the screen gets, by the text cursor where an app
// has the classic one, else just under the mouse pointer
void MainWindow::noteCopy(const EntryPtr& e) {
    if (!e || !copyNote_ || !settings().copyNote) return;
    if (QApplication::activeWindow()) return;  // Keepsake is in front: its list shows the new item
    const winsys::Front front = winsys::front();
    if (front == winsys::Front::DoNotDisturb) return;
    // over an app that fills the screen (a game, say), only what was copied in that app: not what something behind it copied
    if (front == winsys::Front::FullScreen && e->sourceExe.compare(winsys::appOf(winsys::foreground()).exe, Qt::CaseInsensitive) != 0) return;
    QString said;
    if (e->sensitive()) {
        said = tx("Copied. It looks like %1, so it stays hidden.").arg(e->why);
    } else if (e->passing()) {
        said = tx("Copied");  // from a private window: nothing of it on the screen
    } else if (e->kind == Kind::Picture) {
        said = tx("Copied a picture");
    } else if (e->kind == Kind::Files) {
        const QStringList files = e->text.split(u'\n', Qt::SkipEmptyParts);
        said = files.size() == 1 ? tx("Copied “%1”").arg(ScreenNote::shorten(QFileInfo(files.first()).fileName()))
                                 : tx("Copied %1 files").arg(files.size());
    } else {
        const QString t = e->text.trimmed();
        const QString first = ScreenNote::shorten(t.section(u'\n', 0, 0));
        const int lines = int(t.count(u'\n')) + 1;
        said = lines == 1 ? tx("Copied “%1”").arg(first) : tx("Copied %1 lines, starting with “%2”").arg(lines).arg(first);
    }
    QRect at = winsys::caretRect(winsys::foreground(), true);
    if (at.isEmpty()) {
        const QPoint p = QCursor::pos();
        at = QRect(p.x() - 1, p.y() - 2, 2, 24);  // below the pointer's arrow
    }
    copyNote_->say(said, "check", theme::t().good, at, 2200);
}

void MainWindow::readScreen(QImage part, const QRect& where, quintptr window, bool back) {
    const winsys::App app = winsys::appOf(window);
    if (!back) note_->say(tx("Reading the text…"), "screen_text", theme::t().accentText, where, 0);
    QPointer<MainWindow> self(this);
    // what's said, and where: in the window when it comes back, else next to what was read
    auto tell = [self, where, back](const QString& text, const QString& icon) {
        if (!self) return;
        if (back) {
            self->showFromTray();
            self->say(text, icon);
            return;
        }
        const theme::Tokens& k = theme::t();
        self->note_->say(text, icon, icon == u"check" ? k.good : icon == u"warning" ? k.warn : k.info, where, icon == u"warning" ? 7000 : 3200);
    };
    ocr::read(std::move(part), this, [self, app, tell](bool ok, const QString& text) {
        if (!self) return;
        if (!ok) {
            tell(tx("Windows can't read text yet. Add a language in Settings › General › Languages it reads."), "warning");
            return;
        }
        const QString t = text.trimmed();
        if (t.isEmpty()) {
            tell(tx("No text was found there. In another language? Add it in Settings › General."), "info");
            return;
        }
        EntryPtr e = textEntry(t);
        if (!app.exe.isEmpty()) {
            e->source = app.name;
            e->sourceExe = app.exe;
        }
        // kept as if it had been copied there: not while recording is paused, nor what looks secret when that's left out
        const bool paused = self->watcher_->paused(), keep = !paused && !(e->sensitive() && settings().secrets == u"skip");
        if (keep) {
            e = self->history_->add(e);
            self->keep_ = e->id;
            if (const int row = self->model_->rowOf(e->id); row >= 0) self->select(row);
        }
        QString said;
        if (e->sensitive()) {
            said = tx("Copied. It looks like %1, so it stays hidden.").arg(e->why);
        } else {
            const QString first = ScreenNote::shorten(t.section(u'\n', 0, 0));
            const int lines = int(t.count(u'\n')) + 1;
            said = lines == 1 ? tx("Copied “%1”").arg(first) : tx("Copied %1 lines, starting with “%2”").arg(lines).arg(first);
        }
        if (paused) said += QLatin1Char(' ') + tx("Recording is paused, so it isn't kept.");
        self->watcher_->put(e, false, [tell, said](bool done) { tell(done ? said : tx("The text couldn't be copied. Try again."), done ? "check" : "warning"); });
    });
}

// ---------------------------------------------------------------- updates
void MainWindow::checkUpdates(bool asked) {
    if (!update::enabled()) return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!asked && (!settings().checkUpdates || now - settings().lastUpdateCheck < 20 * 3600 * 1000LL)) return;
    if (asked) settings_->setUpdateText(tx("Looking for a new version…"));
    QPointer<MainWindow> self(this);
    update::check(this, [self, asked, now](update::Found f, const update::Release& r, const QString& error) {
        if (!self) return;
        if (f != update::Found::Failed) {
            settings().lastUpdateCheck = now;
            settings().save();
        }
        switch (f) {
        case update::Found::Newer:
            self->settings_->setUpdateText(tx("Version %1 is ready to install.").arg(r.version));
            self->offerUpdate(r);
            break;
        case update::Found::Nothing:
            self->offer_ = {};
            self->settings_->setUpdateOffer({});
            self->settings_->setUpdateText({});
            if (asked) self->say(tx("You have the newest version"), "check");
            break;
        case update::Found::Failed:
            self->settings_->setUpdateText(tx("Couldn't look for a new version: %1.").arg(error));
            if (asked) self->say(tx("Couldn't look for a new version: %1.").arg(error), "warning");
            break;
        }
    });
}

void MainWindow::offerUpdate(const update::Release& r) {
    offer_ = r;
    settings_->setUpdateOffer(r.version);  // its button in Settings › About stays, after the message is gone
    settings_->setUpdateText(tx("Version %1 is ready to install.").arg(r.version));
    if (!isVisible()) {
        if (tray_) tray_->showMessage(QStringLiteral("Keepsake"), tx("Version %1 is ready to install. Open Keepsake to install it.").arg(r.version),
                                      QSystemTrayIcon::Information, 6000);
        return;  // said again when the window shows
    }
    say(tx("Version %1 is ready to install").arg(r.version), "download", tx("Install…"), [this] { installUpdate(); });
}

void MainWindow::installUpdate() {
    const update::Release rel = offer_;
    if (rel.version.isEmpty()) return;
    QString text = tx("Keepsake closes while it's installed, and starts again after. Your history and settings stay as they are.");
    if (!rel.notes.isEmpty()) text = rel.notes + "\n\n" + text;
    if (!confirm(this, tx("Install version %1?").arg(rel.version), text, tx("Install"))) return;
    setBusy(true);
    settings_->setUpdateText(tx("Downloading version %1…").arg(rel.version));
    QPointer<MainWindow> self(this);
    update::download(
        rel, this,
        [self, rel](int pc) {
            if (!self) return;
            self->settings_->setUpdateText(tx("Downloading version %1… %2%").arg(rel.version).arg(pc));
            if (pc % 10 == 0) self->say(tx("Downloading the new version… %1%").arg(pc), "download");
        },
        [self, rel](const QString& path, const QString& error) {
            if (!self) return;
            self->setBusy(false);
            if (path.isEmpty()) {
                self->settings_->setUpdateText(tx("Version %1 couldn't be downloaded: %2.").arg(rel.version, error));
                self->say(tx("The new version couldn't be downloaded: %1.").arg(error), "error");
                return;
            }
            if (!update::install(path)) {
                self->settings_->setUpdateText(tx("The installer couldn't be started."));
                self->say(tx("The installer couldn't be started."), "error");
                return;
            }
            self->offer_ = {};
            self->settings_->setUpdateOffer({});
            self->settings_->setUpdateText(tx("Installing version %1…").arg(rel.version));
            self->say(tx("Installing version %1…").arg(rel.version), "download");  // the installer closes Keepsake and starts it again
        });
}
