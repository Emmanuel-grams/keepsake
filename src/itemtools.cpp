// What else can be done with items (mainwindow.h lists them): their text changed, links cleaned, items merged and
// compared, saved as files, shown as a QR code for a phone; and recording paused for a while.
#include <QApplication>
#include <QBoxLayout>
#include <QClipboard>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QLayout>
#include <QListView>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QUrl>

#include "detailpanel.h"
#include "dialogs.h"
#include "history.h"
#include "historymodel.h"
#include "pinkeys.h"
#include "i18n.h"
#include "keymap.h"
#include "mainwindow.h"
#include "qrcode.h"
#include "quicklist.h"
#include "settings.h"
#include "snippets.h"
#include "textops.h"
#include "theme.h"
#include "watcher.h"
#include "widgets.h"
#include "winsys.h"

namespace {
QString when(qint64 ms) { return QLocale().toString(QDateTime::fromMSecsSinceEpoch(ms), QLocale::ShortFormat); }

int wordCount(const QString& s) {
    int n = 0;
    bool in = false;
    for (const QChar c : s) {
        const bool w = c.isLetterOrNumber();
        if (w && !in) ++n;
        in = w;
    }
    return n;
}

// a name for the file, from what it holds: its first words, a link's site
QString fileNameFor(const EntryPtr& e) {
    QString name;
    if (e->kind == Kind::Link) name = QUrl(e->text.trimmed()).host();
    if (name.isEmpty()) name = e->text.section(u'\n', 0, 0, QString::SectionSkipEmpty).simplified().left(48);
    const QString r = entry::fileName(name);
    return r.isEmpty() ? tx("Text") : r;
}

QString escaped(const QString& s) {
    QString r = s.toHtmlEscaped();
    r.replace(u'\n', QStringLiteral("<br>"));
    r.replace(QStringLiteral("  "), QStringLiteral("&nbsp; "));
    return r;
}

// the two items side by side in one text: what went struck through, what came underlined, each in its colour
void showComparison(QWidget* parent, const EntryPtr& before, const EntryPtr& after) {
    Dialog d(parent, tx("Compare"),
             tx("From the older item to the newer one. What was taken out is struck through; what was added is underlined."));
    const theme::Tokens& k = theme::t();
    const QList<textops::Piece> pieces = textops::compare(before->text, after->text);
    int gone = 0, came = 0;
    QString html = QStringLiteral("<div style='white-space: pre-wrap;'>");
    const QString goneStyle = QStringLiteral("background:%1; color:%2; text-decoration: line-through;")
                                  .arg(theme::alpha(k.bad, theme::highContrast() ? 0.0 : 0.22).name(QColor::HexArgb), k.text.name());
    const QString cameStyle = QStringLiteral("background:%1; color:%2; text-decoration: underline;")
                                  .arg(theme::alpha(k.good, theme::highContrast() ? 0.0 : 0.22).name(QColor::HexArgb), k.text.name());
    for (const textops::Piece& p : pieces) {
        switch (p.kind) {
        case textops::Piece::Same: html += escaped(p.text); break;
        case textops::Piece::Removed:
            gone += wordCount(p.text);
            html += QStringLiteral("<span style='%1'>%2</span>").arg(goneStyle, escaped(p.text));
            break;
        case textops::Piece::Added:
            came += wordCount(p.text);
            html += QStringLiteral("<span style='%1'>%2</span>").arg(cameStyle, escaped(p.text));
            break;
        }
    }
    html += QStringLiteral("</div>");

    auto* heads = new QLabel(tx("Older: %1, from %2").arg(when(before->time), before->source.isEmpty() ? tx("an app") : before->source) + u'\n' +
                             tx("Newer: %1, from %2").arg(when(after->time), after->source.isEmpty() ? tx("an app") : after->source));
    heads->setTextFormat(Qt::PlainText);  // app names come from outside: never read as HTML
    heads->setProperty("role", "dim");
    d.body()->addWidget(heads);
    auto* view = new QTextBrowser;
    view->setOpenLinks(false);
    view->setMinimumSize(560, 300);
    view->setAccessibleName(tx("The differences"));
    view->setHtml(html);
    d.body()->addWidget(view, 1);
    QString summary;
    if (before->text == after->text) summary = tx("They're the same.");
    else if (!gone && !came) summary = tx("Only spaces, line breaks or punctuation differ.");
    else if (!gone) summary = came == 1 ? tx("1 word added.") : tx("%1 words added.").arg(came);
    else if (!came) summary = gone == 1 ? tx("1 word taken out.") : tx("%1 words taken out.").arg(gone);
    else summary = tx("%1 taken out, %2 added.").arg(gone == 1 ? tx("1 word") : tx("%1 words").arg(gone), came == 1 ? tx("1 word") : tx("%1 words").arg(came));
    auto* sum = new QLabel(summary);
    sum->setFont(theme::font(theme::Type::Strong));
    d.body()->addWidget(sum);
    d.addButton(tx("Close"), true);
    d.resize(680, 520);
    d.exec();
}

// the code, big enough for a phone to read from the screen; black on white whatever the theme, as readers expect
void showCode(QWidget* parent, const EntryPtr& e, const qr::Code& code, QString* folder) {
    Dialog d(parent, tx("Send to your phone"), tx("Point your phone's camera at the code. A link opens in its browser; text can be copied there."));
    const double dpr = parent->devicePixelRatioF();
    const int target = 300;
    const int scale = std::max(2, int(target * dpr) / (code.size + 8));
    QImage img = qr::image(code, scale);
    QPixmap pix = QPixmap::fromImage(img);
    pix.setDevicePixelRatio(dpr);
    auto* pic = new QLabel;
    pic->setPixmap(pix);
    pic->setAlignment(Qt::AlignCenter);
    pic->setAccessibleName(tx("QR code"));
    pic->setStyleSheet(QStringLiteral("background: white; border-radius: %1px; padding: 0;").arg(theme::R_CARD));
    pic->setFixedSize(pix.size() / dpr);
    auto* row = new QHBoxLayout;
    row->addStretch(1);
    row->addWidget(pic);
    row->addStretch(1);
    d.body()->addLayout(row);
    const QString shown = e->sensitive() ? tx("Hidden: it looks like %1.").arg(e->why) : e->text.simplified();
    auto* what = new QLabel(QFontMetrics(QApplication::font()).elidedText(shown, Qt::ElideRight, 420));
    what->setProperty("role", "dim");
    what->setAlignment(Qt::AlignCenter);
    d.body()->addWidget(what);
    if (e->sensitive()) d.setError(tx("Anyone who can see your screen, or a photo of it, can read this code."));
    auto* save = d.addButton(tx("Save picture…"));
    QObject::disconnect(save, &QPushButton::clicked, &d, &QDialog::reject);
    auto* copy = d.addButton(tx("Copy picture"));
    QObject::disconnect(copy, &QPushButton::clicked, &d, &QDialog::reject);
    d.addButton(tx("Done"), true);
    const QImage big = qr::image(code, std::max(8, 1024 / (code.size + 8)));
    QObject::connect(copy, &QPushButton::clicked, &d, [big, copy] {
        QGuiApplication::clipboard()->setImage(big);
        copy->setText(tx("Copied"));
    });
    QObject::connect(save, &QPushButton::clicked, &d, [&d, big, folder, e] {
        const QString dir = folder->isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) : *folder;
        const QString path = QFileDialog::getSaveFileName(&d, tx("Save the QR code"), dir + u'/' + tx("QR code") + QStringLiteral(".png"), tx("PNG picture (*.png)"));
        if (path.isEmpty()) return;
        *folder = QFileInfo(path).absolutePath();
        if (!big.save(path, "PNG")) d.setError(tx("It couldn't be saved there. Choose another folder."));
    });
    d.exec();
}
}  // namespace

// ---------------------------------------------------------------- text made from items
void MainWindow::useMade(const EntryPtr& made, const QString& said) {
    if (!made || !ready()) return;
    const EntryPtr added = history_->add(made);
    keep_ = added->id;
    if (const int row = model_->rowOf(added->id); row >= 0) select(row);
    const bool into = summoned_ && settings().pasteAfterPick && target_;
    if (into) {
        pick(added);
        return;
    }
    QPointer<MainWindow> self(this);
    watcher_->put(added, false, [self, said](bool ok) {
        if (self) self->say(ok ? said : tx("It's kept as a new item, but couldn't be copied. Try again."), ok ? "check" : "warning");
    });
}

void MainWindow::changeText(const EntryPtr& e, textops::Change c) {
    if (!e || !e->editable() || e->sensitive()) return;
    const QString t = textops::apply(c, e->text);
    if (t.isEmpty() || t == e->text) {
        say(tx("Nothing to change: it's like that already."), "info");
        return;
    }
    useMade(textEntry(t), tx("Changed, kept as a new item, and copied"));
}

void MainWindow::copyAsMarkdown(const EntryPtr& e) {
    if (!e || e->html.isEmpty() || e->sensitive()) return;
    const QString md = textops::markdownOf(e->html);
    if (md.trimmed().isEmpty()) {
        say(tx("This formatting can't be made into Markdown."), "info");
        return;
    }
    useMade(textEntry(md), tx("Copied as Markdown, and kept as a new item"));
}

void MainWindow::cleanLinkOf(const EntryPtr& e) {
    if (!e) return;
    int gone = 0;
    const QString t = textops::cleanLink(e->text, &gone);
    if (!gone) {
        say(tx("Nothing to take out of this link."), "info");
        return;
    }
    useMade(textEntry(t), gone == 1 ? tx("1 tracking part taken out. The clean link is copied.") : tx("%1 tracking parts taken out. The clean link is copied.").arg(gone));
}

void MainWindow::mergeChosen(QList<EntryPtr> items, textops::Join how) {
    items = oldestFirst(items);
    QStringList parts;
    bool secret = false;
    for (const EntryPtr& e : std::as_const(items)) {
        if (e->kind == Kind::Picture) continue;
        parts << e->text;
        secret = secret || e->sensitive();
    }
    if (parts.size() < 2) {
        say(tx("Choose two or more texts, links or files to merge. Pictures can't be merged."), "info");
        return;
    }
    const EntryPtr joined = textEntry(textops::join(parts, how));
    if (secret) joined->flags |= flag::Sensitive;
    const EntryPtr added = history_->add(joined);
    keep_ = added->id;
    if (const int row = model_->rowOf(added->id); row >= 0) select(row);
    say(tx("%1 items merged into a new one, at the top").arg(parts.size()), "check");
}

void MainWindow::compareChosen(const QList<EntryPtr>& items) {
    if (items.size() != 2) return;
    QList<EntryPtr> two = oldestFirst(items);
    for (const EntryPtr& e : two)
        if (e->kind == Kind::Picture || e->sensitive()) return;
    showComparison(this, two[0], two[1]);
}

// ---------------------------------------------------------------- files and phones
void MainWindow::saveToFile(const EntryPtr& e) {
    if (!e || !ready()) return;
    if (e->sensitive() && !confirm(this, tx("Save it as a file?"),
                                   tx("It looks like %1. In a file it isn't encrypted: anyone who can open the file can read it.").arg(e->why), tx("Save anyway")))
        return;
    const QString dir = !folder_.isEmpty() ? folder_ : QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QPointer<MainWindow> self(this);
    if (e->kind == Kind::Picture) {
        const QString name = tx("Picture %1").arg(QDateTime::fromMSecsSinceEpoch(e->time).toString(QStringLiteral("yyyy-MM-dd HHmmss")));
        const QString path = QFileDialog::getSaveFileName(this, tx("Save as file"), dir + u'/' + name + QStringLiteral(".png"),
                                                          tx("PNG picture (*.png)") + QStringLiteral(";;") + tx("JPEG picture (*.jpg *.jpeg)"));
        if (path.isEmpty()) return;
        folder_ = QFileInfo(path).absolutePath();
        setBusy(true);
        history_->picture(e->id, this, [self, path](const QByteArray& png) {
            if (!self) return;
            self->setBusy(false);
            bool ok = false;
            if (!png.isEmpty()) {
                if (path.endsWith(QLatin1String(".png"), Qt::CaseInsensitive)) {
                    QSaveFile f(path);
                    ok = f.open(QIODevice::WriteOnly) && f.write(png) == png.size() && f.commit();
                } else {
                    QImage img;
                    ok = img.loadFromData(png, "PNG") && img.convertToFormat(QImage::Format_RGB32).save(path, nullptr, 92);
                }
            }
            self->say(ok ? tx("Saved as %1").arg(QFileInfo(path).fileName()) : tx("It couldn't be saved there. Choose another folder."), ok ? "check" : "error");
        });
        return;
    }
    QString filters = tx("Text (*.txt)");
    if (!e->html.isEmpty()) filters += QStringLiteral(";;") + tx("Web page, with its formatting (*.html)");
    const QString path = QFileDialog::getSaveFileName(this, tx("Save as file"), dir + u'/' + fileNameFor(e) + QStringLiteral(".txt"), filters);
    if (path.isEmpty()) return;
    folder_ = QFileInfo(path).absolutePath();
    const bool html = path.endsWith(QLatin1String(".html"), Qt::CaseInsensitive) || path.endsWith(QLatin1String(".htm"), Qt::CaseInsensitive);
    QSaveFile f(path);
    QByteArray bytes = (html && !e->html.isEmpty() ? e->html : e->text).toUtf8();
    const bool ok = f.open(QIODevice::WriteOnly | QIODevice::Text) && f.write(bytes) == bytes.size() && f.commit();
    say(ok ? tx("Saved as %1").arg(QFileInfo(path).fileName()) : tx("It couldn't be saved there. Choose another folder."), ok ? "check" : "error");
}

namespace {
QString copiedFilesDir() { return QDir::tempPath() + QStringLiteral("/Keepsake files"); }

// a name for it there that isn't taken: "Name.png", "Name (2).png"
QString freePath(const QString& dir, const QString& name, const QString& ext) {
    QString p = dir + u'/' + name + ext;
    for (int i = 2; QFileInfo::exists(p) && i < 1000; ++i) p = dir + u'/' + name + QStringLiteral(" (%1)").arg(i) + ext;
    return p;
}
}  // namespace

void MainWindow::clearCopiedFiles() {
    QDir d(copiedFilesDir());
    if (d.exists()) d.removeRecursively();
}

void MainWindow::copyAsFile(const EntryPtr& e) {
    if (!e || e->sensitive() || !ready()) return;
    const QString dir = copiedFilesDir();
    if (!QDir().mkpath(dir)) {
        say(tx("The file couldn't be made. Try again."), "error");
        return;
    }
    winsys::protectFolder(dir);  // this account's alone, as Keepsake's own folder is
    const bool picture = e->kind == Kind::Picture;
    QString name;
    if (!e->title.isEmpty()) {  // its name, made fit for a file's
        auto named = std::make_shared<Entry>();
        named->text = e->title;
        name = fileNameFor(named);
    }
    if (name.isEmpty())
        name = picture ? tx("Picture %1").arg(QDateTime::fromMSecsSinceEpoch(e->time).toString(QStringLiteral("yyyy-MM-dd HHmm"))) : fileNameFor(e);
    const QString path = freePath(dir, name, picture ? QStringLiteral(".png") : QStringLiteral(".txt"));
    QPointer<MainWindow> self(this);
    auto done = [self, path](bool ok) {
        if (!self) return;
        if (ok) ok = self->watcher_->putFiles({path});
        self->say(ok ? tx("Copied as “%1”. Paste it where a file can go.").arg(QFileInfo(path).fileName()) : tx("The file couldn't be made. Try again."),
                  ok ? "check" : "error");
    };
    if (!picture) {
        QSaveFile f(path);
        const QByteArray bytes = e->text.toUtf8();
        done(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit());
        return;
    }
    setBusy(true);
    history_->picture(e->id, this, [self, path, done](const QByteArray& png) {
        if (!self) return;
        self->setBusy(false);
        QSaveFile f(path);
        done(!png.isEmpty() && f.open(QIODevice::WriteOnly) && f.write(png) == png.size() && f.commit());
    });
}

void MainWindow::showQr(const EntryPtr& e) {
    if (!e || e->kind == Kind::Picture) return;
    const QByteArray bytes = e->text.toUtf8();
    const qr::Code code = qr::encode(bytes);
    if (code.isNull()) {
        say(tx("It's too long for a QR code: at most %1 letters fit, fewer in other alphabets.").arg(QLocale().toString(qr::maxBytes())), "info");
        return;
    }
    showCode(this, e, code, &folder_);
}

// ---------------------------------------------------------------- pausing for a while
void MainWindow::addPauseMenu(QMenu* m) {
    if (watcher_->paused()) {
        m->addAction(theme::icon("record"), tx("Resume recording"), this, [this] { watcher_->setPaused(false); });
        return;
    }
    QMenu* sub = m->addMenu(theme::icon("pause"), tx("Pause recording"));
    for (int min : {5, 15, 60})
        sub->addAction(min == 60 ? tx("For 1 hour") : tx("For %1 minutes").arg(min), this, [this, min] { watcher_->pauseFor(min); });
    sub->addSeparator();
    sub->addAction(tx("Until I turn it back on"), this, [this] { watcher_->pauseFor(0); });
}

void MainWindow::pauseMenuAt(const QPoint& above) {
    QMenu m(this);
    for (int min : {5, 15, 60})
        m.addAction(theme::icon("clock"), min == 60 ? tx("Pause for 1 hour") : tx("Pause for %1 minutes").arg(min), this, [this, min] { watcher_->pauseFor(min); });
    m.addSeparator();
    m.addAction(theme::icon("pause"), tx("Pause until I turn it back on"), this, [this] { watcher_->pauseFor(0); });
    m.exec(above - QPoint(0, m.sizeHint().height() + 4));
}

// ---------------------------------------------------------------- the quick list at the text cursor
void MainWindow::showQuickList() {
    if (!ready()) {  // locked: the window, to unlock it first
        summon();
        return;
    }
    if (quick_ && quick_->isVisible()) {  // its key again closes it
        quick_->dismiss();
        return;
    }
    if (isVisible() && isActiveWindow()) {  // Keepsake's own window is where the person is: its search, and its numbers
        closeSettings();
        search_->setFocus();
        showNumbers(true);
        QTimer::singleShot(1500, this, [this] { showNumbers(false); });
        return;
    }
    const quintptr fg = winsys::foreground();
    quickAt(winsys::caretRect(fg), fg);
}

void MainWindow::quickAt(const QRect& caret, quintptr target) {
    quickTarget_ = target;
    if (!quick_) {
        quick_ = new QuickList(history_);
        connect(quick_, &QuickList::chosen, this, &MainWindow::quickChosen);
        connect(quick_, &QuickList::dismissed, this, [this] {
            if (quickTarget_) winsys::giveFocusBack(quickTarget_);  // back to typing where the person was
        });
    }
    quick_->applyKeys();
    quick_->popUp(caret);
}

void MainWindow::quickChosen(const EntryPtr& e, bool plain) {
    const quintptr target = quickTarget_;
    if (!e || !ready()) return;
    if (e->snippet() && snippets::isTemplate(e->text)) {  // its blanks are asked for first, then it's pasted there
        target_ = target;
        summoned_ = true;
        useTemplate(e, plain, true);
        return;
    }
    if (!plain && settings().pastesPlain(winsys::appOf(target).exe)) plain = true;
    QPointer<MainWindow> self(this);
    watcher_->put(e, plain, [self, e, target](bool ok) {
        if (!self) return;
        if (!ok) {
            if (target) winsys::giveFocusBack(target);
            return;
        }
        e->uses += 1;
        self->history_->used(e);
        if (target) winsys::pasteInto(target);
    });
}

// ---------------------------------------------------------------- pinned items' own keys
void MainWindow::pinKeyPressed(quint64 id) {
    if (!ready()) {  // locked: the window, to unlock it first
        summon();
        return;
    }
    const EntryPtr e = history_->find(id);
    if (!e) return;
    if (quick_ && quick_->isVisible()) {  // the quick list is up: it goes, and the item is pasted where it came up
        quick_->dismiss();
        quickChosen(e, false);
        return;
    }
    if (isVisible() && isActiveWindow()) {  // in Keepsake's own window: as if it was chosen there
        pick(e, false, true);
        return;
    }
    quickTarget_ = winsys::foreground();
    quickChosen(e, false);
}

void MainWindow::syncPinKeys() {
    if (history_->state() != History::State::Ready) return;
    const bool forget = !pinKeysSynced_;  // the first time: items deleted in an earlier session can't come back
    pinKeysSynced_ = true;
    if (!settings().pinKeys.isEmpty()) pinkeys::sync(host_, *history_, forget);
}

void MainWindow::giveKey(const EntryPtr& e) {
    if (!e || !e->kept() || !ready()) return;
    const quint64 id = e->id;
    const QKeySequence before = pinkeys::of(id);
    Dialog d(this, before.isEmpty() ? tx("Give it a key") : tx("Change its key"),
             tx("Press the key in any app, and this item is pasted there at once."));
    const QString what = e->sensitive()                ? tx("Hidden: looks like %1").arg(e->why)
                         : e->kind == Kind::Picture    ? tx("Picture")
                         : e->snippet() && !e->title.isEmpty() ? e->title
                                                              : e->line().simplified();
    auto* item = new QLabel(QFontMetrics(theme::font(theme::Type::Body)).elidedText(what, Qt::ElideRight, 360));
    item->setTextFormat(Qt::PlainText);
    item->setObjectName("keyItem");
    d.body()->addWidget(item);
    auto* row = new QHBoxLayout;
    row->setSpacing(theme::S3);
    auto* label = new QLabel(tx("Key"));
    auto* field = new KeyField(before);
    field->setMinimumWidth(220);
    field->setAccessibleName(tx("Key for %1").arg(what.left(80)));
    label->setBuddy(field);
    row->addWidget(label);
    row->addStretch(1);
    row->addWidget(field);
    d.body()->addLayout(row);
    auto* hint = new QLabel(tx("Hold Ctrl, Alt or Win with another key, like Ctrl+Shift+1.") + QLatin1Char('\n') + tx("Backspace leaves it without a key."));
    hint->setWordWrap(true);
    hint->setProperty("role", "dim");
    hint->setFont(theme::font(theme::Type::Caption));
    d.body()->addWidget(hint);
    d.addButton(tx("Cancel"));
    QPushButton* save = d.addButton(tx("Save"), true);
    disconnect(save, &QPushButton::clicked, &d, &QDialog::accept);  // only once Windows gave the key to Keepsake
    if (!before.isEmpty() && !host_->pinHotkeyWorks(id))
        d.setError(tx("%1 is taken by Windows or another app at the moment. Choose another one.").arg(keymap::text(before)));

    QKeySequence want = before;
    // the keys Windows hands to Keepsake can be pressed here too, and not paste or open anything meanwhile
    connect(field, &KeyField::listening, &d, [this](bool on) { host_->pauseHotkeys(on); });
    connect(field, &KeyField::picked, &d, [&](const QKeySequence& k) {
        want = k;
        field->setKeys(k);
        const QString why = pinkeys::problem(id, k);
        d.setError(why);
        save->setEnabled(why.isEmpty());
    });
    connect(save, &QPushButton::clicked, &d, [&] {
        if (want == before) return d.accept();
        if (const QString why = pinkeys::problem(id, want); !why.isEmpty()) return d.setError(why);
        if (!pinkeys::set(host_, id, want)) {
            d.setError(tx("%1 is taken by Windows or another app. Choose another one.").arg(keymap::text(want)));
            save->setEnabled(false);
            return;
        }
        d.accept();
    });
    field->setFocus();
    QTimer::singleShot(0, field, [field] { field->click(); });  // listening at once
    const int answer = d.exec();
    host_->pauseHotkeys(false);
    if (answer != QDialog::Accepted || want == before) return;
    say(want.isEmpty() ? tx("It has no key now") : tx("%1 pastes it now, in any app").arg(keymap::text(want)), "keyboard");
    list_->viewport()->update();
    if (detail_->entry() && detail_->entry()->id == id) detail_->refresh();
}

// ---------------------------------------------------------------- from a terminal or a script
namespace {
// the flags that take a number after them
bool takesNumber(const QString& a) { return a == u"--paste" || a == u"--copy" || a == u"--pause"; }
int numberAfter(const QStringList& args, const char* flag) {  // -1: not there; 0: there, without a number
    const qsizetype i = args.indexOf(QLatin1String(flag));
    if (i < 0) return -1;
    bool ok = false;
    const int n = i + 1 < args.size() ? args[i + 1].toInt(&ok) : 0;
    return ok ? std::max(0, n) : 0;
}
}  // namespace

EntryPtr MainWindow::numbered(int n) const {
    if (n < 1) return nullptr;
    for (const EntryPtr& e : history_->items())
        if (!e->snippet() && --n == 0) return e;
    return nullptr;
}

int MainWindow::checkCommands(const QStringList& args) {
    for (const char* flag : {"--paste", "--copy"}) {
        const int n = numberAfter(args, flag);
        if (n < 0) continue;
        if (history_->state() == History::State::Locked) return 2;
        if (ready() && !numbered(n)) return 3;
    }
    return 1;
}

void MainWindow::runCommands(const QStringList& args) {
    if (args.contains(QLatin1String("--quit"))) {
        quit();
        return;
    }
    const int paste = numberAfter(args, "--paste"), copy = numberAfter(args, "--copy");
    if ((paste >= 0 || copy >= 0) && !ready()) {
        pendingCommands_ = args;  // once it's open; locked: once it's unlocked
        if (history_->state() == History::State::Locked) showFromTray();
        return;
    }
    bool acted = false;
    const bool plain = args.contains(QLatin1String("--plain"));
    if (paste >= 0 || copy >= 0) {
        useNumber(paste >= 0 ? paste : copy, plain, paste >= 0);
        acted = true;
    }
    if (const int minutes = numberAfter(args, "--pause"); minutes >= 0) {
        watcher_->pauseFor(minutes);
        acted = true;
    }
    if (args.contains(QLatin1String("--resume"))) {
        watcher_->setPaused(false);
        acted = true;
    }
    if (args.contains(QLatin1String("--screen-text"))) {
        copyFromScreen(From::Shortcut);
        acted = true;
    }
    if (args.contains(QLatin1String("--quick"))) {
        showQuickList();
        acted = true;
    }
    QStringList files;
    for (qsizetype i = 0; i < args.size(); ++i) {
        if (takesNumber(args[i]) && i + 1 < args.size() && !args[i + 1].startsWith(QLatin1String("--"))) {
            ++i;
            continue;
        }
        if (!args[i].startsWith(QLatin1String("--"))) files << args[i];
    }
    if (!files.isEmpty() || args.contains(QLatin1String("--show")) || !acted) showFromTray();
    if (!files.isEmpty()) importFiles(files, true);  // from outside: asked about first
}

void MainWindow::useNumber(int n, bool plain, bool paste) {
    const EntryPtr e = numbered(n);
    if (!e) {
        const QString why = tx("There's no item %1.").arg(n);
        if (isVisible()) say(why, "info");
        else if (tray_) tray_->showMessage(QStringLiteral("Keepsake"), why, QSystemTrayIcon::Information, 4000);
        return;
    }
    const quintptr target = paste ? winsys::foreground() : 0;
    const bool into = target && target != quintptr(winId());
    if (into && !plain && settings().pastesPlain(winsys::appOf(target).exe)) plain = true;
    QPointer<MainWindow> self(this);
    watcher_->put(e, plain, [self, e, into, target](bool ok) {
        if (!self || !ok) return;
        e->uses += 1;
        self->history_->used(e);
        if (into) winsys::pasteInto(target);
    });
}
