#include "dialogs.h"

#include <QAbstractListModel>
#include <QCheckBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSet>
#include <QShowEvent>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <dwmapi.h>

#include "i18n.h"
#include "rowdelegate.h"
#include "settings.h"
#include "snippets.h"
#include "theme.h"
#include "widgets.h"
#include "winsys.h"

Dialog::Dialog(QWidget* parent, const QString& title, const QString& text) : QDialog(parent) {
    setWindowTitle(title);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 18, 20, 18);
    v->setSpacing(0);
    auto* t = new QLabel(title);
    t->setTextFormat(Qt::PlainText);  // titles and texts can name items and files: never read as HTML
    t->setFont(theme::font(theme::Type::Title));
    v->addWidget(t);
    if (!text.isEmpty()) {
        auto* s = new QLabel(text);
        s->setTextFormat(Qt::PlainText);
        s->setWordWrap(true);
        s->setProperty("role", "dim");
        v->addSpacing(6);
        v->addWidget(s);
    }
    v->addSpacing(16);
    body_ = new QVBoxLayout;
    body_->setSpacing(12);
    v->addLayout(body_);

    errorRow_ = new QWidget;
    auto* er = new QHBoxLayout(errorRow_);
    er->setContentsMargins(0, 8, 0, 0);
    er->setSpacing(6);
    errorIcon_ = new QLabel;
    error_ = new QLabel;
    error_->setProperty("role", "bad");
    error_->setWordWrap(true);
    er->addWidget(errorIcon_, 0, Qt::AlignTop);
    er->addWidget(error_, 1);
    errorRow_->hide();
    v->addWidget(errorRow_);

    v->addSpacing(20);
    buttons_ = new QHBoxLayout;
    buttons_->setSpacing(8);
    buttons_->addStretch();
    v->addLayout(buttons_);
    setMinimumWidth(440);
}

QPushButton* Dialog::addButton(const QString& text, bool main) {
    auto* b = new QPushButton(text);
    b->setMinimumWidth(96);
    if (main) {
        b->setProperty("accent", true);
        b->setDefault(true);
        connect(b, &QPushButton::clicked, this, &QDialog::accept);
    } else {
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, &QDialog::reject);
    }
    buttons_->addWidget(b);
    return b;
}

void Dialog::setError(const QString& text) {
    errorRow_->setVisible(!text.isEmpty());
    error_->setText(text);
    errorIcon_->setPixmap(theme::pixmap("error", 14, theme::t().bad, devicePixelRatioF()));
}

void Dialog::showEvent(QShowEvent* e) {
    QDialog::showEvent(e);
    // the caption bar in the dialog's colours
    const HWND h = reinterpret_cast<HWND>(winId());
    const theme::Tokens& k = theme::t();
    const BOOL dark = k.dark;
    DwmSetWindowAttribute(h, 20, &dark, sizeof(dark));
    const COLORREF caption = RGB(k.window.red(), k.window.green(), k.window.blue()), text = RGB(k.text.red(), k.text.green(), k.text.blue());
    DwmSetWindowAttribute(h, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
    DwmSetWindowAttribute(h, 36 /* DWMWA_TEXT_COLOR */, &text, sizeof(text));
    winsys::hideFromCapture(this, settings().hideFromCapture);
}

bool confirm(QWidget* parent, const QString& title, const QString& text, const QString& verb) {
    Dialog d(parent, title, text);
    d.addButton(tx("Cancel"));
    d.addButton(verb, true)->setFocus();
    return d.exec() == QDialog::Accepted;
}

static QLineEdit* passwordField(const QString& placeholder) {
    auto* f = new QLineEdit;
    f->setEchoMode(QLineEdit::Password);
    f->setPlaceholderText(placeholder);
    f->setMinimumHeight(30);
    // a button in the field shows what was typed, while it is held
    auto* eye = f->addAction(theme::icon("eye", theme::Tint::Dim), QLineEdit::TrailingPosition);
    eye->setToolTip(tx("Show the password"));
    eye->setText(eye->toolTip());  // its name, for screen readers
    QObject::connect(eye, &QAction::triggered, f, [f, eye] {
        const bool show = f->echoMode() == QLineEdit::Password;
        f->setEchoMode(show ? QLineEdit::Normal : QLineEdit::Password);
        eye->setIcon(theme::icon(show ? "eye_off" : "eye", theme::Tint::Dim));
        eye->setToolTip(show ? tx("Hide the password") : tx("Show the password"));
        eye->setText(eye->toolTip());
    });
    return f;
}

static QLabel* fieldLabel(const QString& text) {
    auto* l = new QLabel(text);
    l->setProperty("role", "dim");
    return l;
}

QString askPassword(QWidget* parent, const QString& title, const QString& text, const QString& error) {
    Dialog d(parent, title, text);
    auto* f = passwordField({});
    f->setAccessibleName(tx("Password"));
    d.body()->addWidget(fieldLabel(tx("Password")));
    d.body()->setSpacing(6);
    d.body()->addWidget(f);
    d.setError(error);
    d.addButton(tx("Cancel"));
    auto* ok = d.addButton(tx("Open"), true);
    ok->setEnabled(false);
    QObject::connect(f, &QLineEdit::textChanged, &d, [ok](const QString& s) { ok->setEnabled(!s.isEmpty()); });
    f->setFocus();
    return d.exec() == QDialog::Accepted ? f->text() : QString();
}

namespace {
// how hard a password is to guess, roughly: bits from its length and the kinds of characters in it
int strength(const QString& p) {
    if (p.isEmpty()) return -1;
    int pool = 0;
    bool lower = false, upper = false, digit = false, other = false;
    for (const QChar c : p) {
        lower |= c.isLower();
        upper |= c.isUpper();
        digit |= c.isDigit();
        other |= !c.isLetterOrNumber();
    }
    pool = 26 * lower + 26 * upper + 10 * digit + 33 * other;
    QSet<QChar> distinct(p.begin(), p.end());
    const double bits = qMin<double>(p.size(), distinct.size() * 1.5) * std::log2(qMax(pool, 10));
    return bits < 40 ? 0 : bits < 60 ? 1 : bits < 80 ? 2 : 3;
}

class Meter : public QLabel {
public:
    int level = -1;
    Meter() { setMinimumHeight(18); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const theme::Tokens& k = theme::t();
        const QColor c = level <= 0 ? k.bad : level == 1 ? k.warn : k.good;
        for (int i = 0; i < 4; ++i) {
            p.setPen(Qt::NoPen);
            p.setBrush(level >= 0 && i <= level ? c : k.line);
            p.drawRoundedRect(QRectF(i * 50, 7, 44, 3), 1.5, 1.5);
        }
        if (level < 0) return;
        static const char* words[] = {"Easy to guess", "Fair", "Good", "Strong"};
        p.setPen(c);
        p.setFont(theme::font(theme::Type::Caption));
        p.drawText(QRect(212, 0, width() - 212, height()), Qt::AlignVCenter | Qt::AlignLeft, tx(words[level]));
    }
};
}  // namespace

QLabel* strengthMeter(QLineEdit* field) {
    auto* m = new Meter;
    QObject::connect(field, &QLineEdit::textChanged, m, [m](const QString& s) {
        m->level = strength(s);
        m->update();
    });
    return m;
}

QString passwordProblem(const QString& p) {
    if (p.size() < 8) return tx("Use at least 8 characters.");
    // the first ones anybody guessing tries
    static const QStringList common = {"password", "password1", "password12", "password123", "passw0rd", "p@ssw0rd", "p@ssword", "12345678", "123456789",
                                       "1234567890", "0123456789", "87654321", "12341234", "11111111", "00000000", "123123123", "qwertyui", "qwerty12",
                                       "qwerty123", "qwertyuiop", "1q2w3e4r", "1q2w3e4r5t", "asdfghjk", "asdfasdf", "zxcvbnm1", "iloveyou", "iloveyou1",
                                       "abc12345", "abcd1234", "letmein1", "welcome1", "welcome123", "admin123", "administrator", "sunshine", "football",
                                       "baseball", "superman", "princess", "trustno1", "starwars", "whatever", "monkey123", "dragon123", "master123",
                                       "computer", "internet", "changeme", "default1", "secret123", "clipboard", "keepsake", "keepsake1", "eg clipboard"};
    if (common.contains(p.toLower())) return tx("That's one of the passwords people guess first. Choose another.");
    if (QSet<QChar>(p.begin(), p.end()).size() <= 2) return tx("Use more than one or two different characters.");
    return {};
}

// the two fields of a new password, with the meter, and what's wrong with it under them
struct NewPasswordFields {
    QLineEdit *a, *b;
    void add(QBoxLayout* to) {
        a = passwordField({});
        b = passwordField({});
        a->setAccessibleName(tx("New password"));
        b->setAccessibleName(tx("The same password again"));
        to->addWidget(fieldLabel(tx("New password")));
        to->addWidget(a);
        to->addWidget(strengthMeter(a));
        to->addSpacing(6);
        to->addWidget(fieldLabel(tx("The same password again")));
        to->addWidget(b);
    }
    bool ok() const { return a->text() == b->text() && passwordProblem(a->text()).isEmpty(); }
    QString error() const {
        // said once there's something to say about it: not while the first characters are typed
        if (!b->text().isEmpty() && a->text() != b->text() && b->text().size() >= a->text().size()) return tx("The two passwords aren't the same.");
        if (!b->text().isEmpty() || a->text().size() >= 8) return passwordProblem(a->text());
        return {};
    }
};

QString newPassword(QWidget* parent, const QString& title, const QString& text, const QString& verb) {
    Dialog d(parent, title, text);
    d.body()->setSpacing(6);
    NewPasswordFields f;
    f.add(d.body());
    d.addButton(tx("Cancel"));
    auto* ok = d.addButton(verb, true);
    auto check = [&] {
        ok->setEnabled(f.ok());
        d.setError(f.error());
    };
    QObject::connect(f.a, &QLineEdit::textChanged, &d, check);
    QObject::connect(f.b, &QLineEdit::textChanged, &d, check);
    check();
    f.a->setFocus();
    return d.exec() == QDialog::Accepted ? f.a->text() : QString();
}

bool askReset(QWidget* parent, ResetChoice* c) {
    Dialog d(parent, tx("Reset the password"),
             tx("Nobody can open your history without its password, not even Keepsake, so it can't be recovered. Start again with a new password, and choose "
                "what happens to the history you have now."));
    d.setMinimumWidth(500);
    d.body()->setSpacing(6);
    d.body()->addWidget(fieldLabel(tx("Your history now")));
    auto* fate = new Segmented;
    fate->addOption(tx("Keep it locked"), "keep");
    fate->addOption(tx("Erase it"), "erase");
    fate->setCurrent("keep");
    fate->setAccessibleName(tx("Your history now"));
    d.body()->addWidget(fate);
    auto* what = new QLabel;
    what->setWordWrap(true);
    what->setProperty("role", "hint");
    d.body()->addWidget(what);
    d.body()->addSpacing(10);
    NewPasswordFields f;
    f.add(d.body());
    d.addButton(tx("Cancel"));
    auto* ok = d.addButton(tx("Reset password"), true);
    auto update = [&] {
        const bool erase = fate->current() == "erase";
        what->setText(erase ? tx("It's overwritten and deleted from this PC. Nobody can ever read it again, not even with the old password.")
                            : tx("It stays on this PC just as it is, locked with the old password. Only that password opens it: if you remember it, open it "
                                 "from Settings › Privacy and security, and its items come back."));
        ok->setText(erase ? tx("Erase and reset") : tx("Reset password"));
        ok->setEnabled(f.ok());
        d.setError(f.error());
        if (d.isVisible()) d.adjustSize();  // before it's shown, the wrapped lines don't know their width yet
    };
    QObject::connect(fate, &Segmented::picked, &d, update);
    QObject::connect(f.a, &QLineEdit::textChanged, &d, update);
    QObject::connect(f.b, &QLineEdit::textChanged, &d, update);
    update();
    f.a->setFocus();
    // as tall as its lines are at the width it has, not at the narrower one Qt guesses first
    d.layout()->activate();
    d.resize(d.minimumWidth(), d.heightForWidth(d.minimumWidth()));
    if (d.exec() != QDialog::Accepted) return false;
    c->password = f.a->text();
    c->erase = fate->current() == "erase";
    return true;
}

namespace {
// the history's items, each with a tick box
class PickModel : public QAbstractListModel {
public:
    PickModel(const QList<EntryPtr>& items, QObject* parent) : QAbstractListModel(parent), items_(items) {}
    int rowCount(const QModelIndex& p = {}) const override { return p.isValid() ? 0 : int(items_.size()); }
    QVariant data(const QModelIndex& i, int role) const override {
        if (!i.isValid() || i.row() >= items_.size()) return {};
        const EntryPtr& e = items_[i.row()];
        if (role == Qt::CheckStateRole) return ticked_.contains(e->id) ? Qt::Checked : Qt::Unchecked;
        if (role == Qt::DisplayRole || role == Qt::AccessibleTextRole)
            return e->sensitive() ? tx("Hidden item") : e->kind == Kind::Picture ? tx("Picture") : e->snippet() && !e->title.isEmpty() ? e->title : e->line();
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex&) const override { return Qt::ItemIsEnabled | Qt::ItemIsUserCheckable; }
    bool setData(const QModelIndex& i, const QVariant& v, int role) override {
        if (role != Qt::CheckStateRole || !i.isValid()) return false;
        const quint64 id = items_[i.row()]->id;
        if (v.toInt() == Qt::Checked) ticked_.insert(id);
        else ticked_.remove(id);
        emit dataChanged(i, i, {Qt::CheckStateRole});
        return true;
    }
    // these rows ticked or not, as f says; the others stay as they are
    void tick(const QList<int>& rows, const std::function<bool(const EntryPtr&)>& f) {
        for (int r : rows) {
            if (f(items_[r])) ticked_.insert(items_[r]->id);
            else ticked_.remove(items_[r]->id);
        }
        if (!items_.isEmpty()) emit dataChanged(index(0), index(int(items_.size()) - 1), {Qt::CheckStateRole});
    }
    EntryPtr at(int row) const { return row >= 0 && row < items_.size() ? items_[row] : nullptr; }
    const QList<EntryPtr>& items() const { return items_; }
    bool ticked(const EntryPtr& e) const { return ticked_.contains(e->id); }
    int count() const { return int(ticked_.size()); }

private:
    QList<EntryPtr> items_;
    QSet<quint64> ticked_;
};

// a menu whose ticks don't close it: several can be chosen in one go
class StayOpenMenu : public QMenu {
public:
    using QMenu::QMenu;

protected:
    void mouseReleaseEvent(QMouseEvent* e) override {
        QAction* a = actionAt(e->position().toPoint());
        if (a && a->isCheckable() && a->isEnabled()) return a->trigger();
        QMenu::mouseReleaseEvent(e);
    }
    void keyPressEvent(QKeyEvent* e) override {
        QAction* a = activeAction();
        if (a && a->isCheckable() && a->isEnabled() && (e->key() == Qt::Key_Space || e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter)) return a->trigger();
        QMenu::keyPressEvent(e);
    }
};

QToolButton* pickButton(const QString& text, const QString& tip) {
    auto* b = textButton(text, tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setAccessibleName(text);
    return b;
}

bool found(const EntryPtr& e, const QStringList& words) {
    for (const QString& w : words) {
        bool in = e->title.contains(w, Qt::CaseInsensitive) || e->source.contains(w, Qt::CaseInsensitive) || (!e->sensitive() && e->text.contains(w, Qt::CaseInsensitive));
        for (const QString& t : e->tags) in = in || t.contains(w.startsWith(u'#') ? w.mid(1) : w, Qt::CaseInsensitive);
        if (!in) return false;
    }
    return true;
}
}  // namespace

bool askExport(QWidget* parent, const QList<EntryPtr>& items, const QList<EntryPtr>& ticked, ExportChoice* c) {
    const QLocale l = i18n::locale();
    Dialog d(parent, tx("Export"), tx("Tick the items to put in the file, then choose what kind of file it is and who can open it."));
    d.setMinimumWidth(900);
    auto* cols = new QHBoxLayout;
    cols->setSpacing(theme::S6);
    d.body()->addLayout(cols);

    // ---- the items
    auto* left = new QVBoxLayout;
    left->setSpacing(6);
    cols->addLayout(left, 11);
    auto* model = new PickModel(items, &d);
    auto* find = new SearchField(tx("Find items"));
    find->setAccessibleName(tx("Find items"));
    left->addWidget(find);
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(2);
    buttons->setContentsMargins(0, 0, 0, 0);
    auto* all = pickButton(tx("All"), tx("Tick every item shown"));
    auto* none = pickButton(tx("None"), tx("Untick every item shown"));
    auto* noPinned = pickButton(tx("Leave out pinned"), tx("Untick the pinned ones"));
    auto* tags = pickButton(tx("Only tags"), tx("Tick only the items with the tags you choose"));
    tags->setIcon(theme::icon("down", theme::Tint::Dim));  // after the words: it opens a menu
    tags->setIconSize(QSize(12, 12));
    tags->setLayoutDirection(Qt::RightToLeft);
    tags->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    tags->setPopupMode(QToolButton::InstantPopup);
    auto* tagMenu = new StayOpenMenu(tags);
    tagMenu->setLayoutDirection(Qt::LeftToRight);
    tags->setMenu(tagMenu);
    for (auto* b : {all, none, noPinned, tags}) buttons->addWidget(b);
    buttons->addStretch(1);
    left->addLayout(buttons);

    auto* list = new QListView;
    list->setModel(model);
    auto* rows = new RowDelegate([model](int row) { return model->at(row); }, list);
    rows->setChecks(true);
    list->setItemDelegate(rows);
    list->setUniformItemSizes(true);
    list->setSelectionMode(QAbstractItemView::NoSelection);
    list->setMouseTracking(true);
    list->viewport()->setAttribute(Qt::WA_Hover);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setMinimumHeight(RowDelegate::HEIGHT * 6 + 4);
    list->setAccessibleName(tx("Items to export"));
    list->setObjectName("exportList");
    left->addWidget(list, 1);
    auto* count = new QLabel;
    count->setProperty("role", "dim");
    left->addWidget(count);

    // the tags there are, most used first
    QHash<QString, QPair<QString, int>> tagCount;  // lower case → as written, items
    for (const EntryPtr& e : items)
        for (const QString& t : e->tags) {
            auto& n = tagCount[t.toLower()];
            if (n.first.isEmpty()) n.first = t;
            ++n.second;
        }
    QList<QPair<QString, int>> tagList = tagCount.values();
    std::sort(tagList.begin(), tagList.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first.compare(b.first, Qt::CaseInsensitive) < 0; });
    if (tagList.isEmpty()) {
        tags->setEnabled(false);
        tags->setToolTip(tx("No item has a tag yet"));
    }
    for (const auto& [t, n] : tagList) {
        QAction* a = tagMenu->addAction(QStringLiteral("#%1  (%2)").arg(t, l.toString(n)));
        a->setCheckable(true);
        a->setData(t);
    }

    // ---- the file
    auto* right = new QVBoxLayout;
    right->setSpacing(6);
    cols->addLayout(right, 9);
    right->addWidget(fieldLabel(tx("Kind of file")));
    auto* format = new Segmented;
    format->addOption(tx("Keepsake"), "keepsake", tx(".keepsake: encrypted, and only Keepsake opens it"));
    format->addOption("JSON", "json", tx("Plain text that other programs can read"));
    format->addOption("CSV", "csv", tx("A table for Excel and the like"));
    format->setCurrent(settings().exportFormat);
    format->setAccessibleName(tx("Kind of file"));
    right->addWidget(format);
    right->addSpacing(8);

    auto* lockLabel = fieldLabel(tx("Who can open it"));
    auto* lock = new Segmented;
    lock->addOption(tx("Password"), "password", tx("Anyone with the password, on any PC"));
    lock->addOption(tx("My Windows account"), "account", tx("Only you, signed in to this Windows account"));
    lock->addOption(tx("Both"), "both", tx("Only you, on this Windows account, and only with the password"));
    lock->addOption(tx("No password"), "open", tx("Anyone with the file and Keepsake, on any PC"));
    lock->setCurrent(settings().exportLock);
    lock->setAccessibleName(tx("Who can open it"));
    right->addWidget(lockLabel);
    right->addWidget(lock);
    right->addSpacing(8);

    auto* pwBox = new QWidget;
    auto* pv = new QVBoxLayout(pwBox);
    pv->setContentsMargins(0, 0, 0, 0);
    pv->setSpacing(6);
    auto* a = passwordField({});
    auto* b = passwordField({});
    a->setAccessibleName(tx("Password"));
    b->setAccessibleName(tx("The same password again"));
    pv->addWidget(fieldLabel(tx("Password")));
    pv->addWidget(a);
    pv->addWidget(strengthMeter(a));
    pv->addWidget(fieldLabel(tx("The same password again")));
    pv->addWidget(b);
    right->addWidget(pwBox);

    auto* pictures = new QCheckBox(tx("With pictures"));
    pictures->setChecked(true);
    right->addSpacing(4);
    right->addWidget(pictures);

    auto* note = new QLabel;
    note->setWordWrap(true);
    note->setProperty("role", "hint");
    right->addSpacing(4);
    right->addWidget(note);
    right->addStretch(1);

    d.addButton(tx("Cancel"));
    auto* ok = d.addButton(tx("Export…"), true);

    // ---- what's ticked at first: the chosen items, or all of them
    QSet<quint64> first;
    for (const EntryPtr& e : ticked) first.insert(e->id);
    QList<int> every;
    for (int r = 0; r < items.size(); ++r) every << r;
    model->tick(every, [&first](const EntryPtr& e) { return first.isEmpty() || first.contains(e->id); });

    auto shown = [&] {
        QList<int> r;
        for (int i = 0; i < model->rowCount(); ++i)
            if (!list->isRowHidden(i)) r << i;
        return r;
    };
    auto clearTags = [&] {
        for (QAction* x : tagMenu->actions()) x->setChecked(false);
        tags->setText(tx("Only tags"));
    };
    // what goes in, of what's ticked: a file anyone can open leaves out what's hidden; pictures only in .keepsake files
    auto goesIn = [&](const EntryPtr& e) {
        const bool keepsake = format->current() == "keepsake";
        if (e->sensitive() && (!keepsake || lock->current() == "open")) return false;
        if (e->kind == Kind::Picture && (!keepsake || !pictures->isChecked())) return false;
        return true;
    };

    auto update = [&] {
        const bool keepsake = format->current() == "keepsake";
        const bool open = keepsake && lock->current() == "open";
        const bool pw = keepsake && (lock->current() == "password" || lock->current() == "both");
        lockLabel->setVisible(keepsake);
        lock->setVisible(keepsake);
        pwBox->setVisible(pw);
        pictures->setVisible(keepsake);
        if (!keepsake) note->setText(tx("Anyone who opens a %1 file can read it. Pictures and hidden items are left out.").arg(format->current().toUpper()));
        else if (open) note->setText(tx("Not encrypted with a password: anyone who has the file can open it in Keepsake, on any PC. Hidden items are left out."));
        else if (lock->current() == "account") note->setText(tx("Encrypted twice, with AES-256 and ChaCha20. Only Keepsake, signed in to this Windows account, opens it."));
        else note->setText(tx("Encrypted twice, with AES-256 and ChaCha20. Only Keepsake opens .keepsake files, and only with this password. Without it, nobody can get it back."));
        int in = 0, out = 0;
        for (const EntryPtr& e : model->items())
            if (model->ticked(e)) (goesIn(e) ? in : out)++;
        QString words = tx("%1 of %2 ticked").arg(l.toString(model->count()), l.toString(items.size()));
        if (out) words += QStringLiteral(" · ") + (out == 1 ? tx("1 of them is left out") : tx("%1 of them are left out").arg(l.toString(out)));
        count->setText(words);
        ok->setText(open ? tx("Export without password…") : tx("Export…"));
        const bool same = a->text() == b->text();
        ok->setEnabled(in > 0 && (!pw || (same && passwordProblem(a->text()).isEmpty())));
        d.setError(!pw ? QString()
                   : !b->text().isEmpty() && !same && b->text().size() >= a->text().size() ? tx("The two passwords aren't the same.")
                   : !b->text().isEmpty() || a->text().size() >= 8                         ? passwordProblem(a->text())
                                                                                            : QString());
    };
    QObject::connect(find, &QLineEdit::textChanged, &d, [&](const QString& s) {
        const QStringList words = s.split(u' ', Qt::SkipEmptyParts);
        for (int r = 0; r < model->rowCount(); ++r) list->setRowHidden(r, !found(model->at(r), words));
    });
    QObject::connect(all, &QToolButton::clicked, &d, [&] {
        clearTags();
        model->tick(shown(), [](const EntryPtr&) { return true; });
    });
    QObject::connect(none, &QToolButton::clicked, &d, [&] {
        clearTags();
        model->tick(shown(), [](const EntryPtr&) { return false; });
    });
    QObject::connect(noPinned, &QToolButton::clicked, &d, [&] {
        model->tick(every, [&](const EntryPtr& e) { return model->ticked(e) && !e->pinned(); });
    });
    QObject::connect(tagMenu, &QMenu::triggered, &d, [&] {
        QStringList chosen;
        for (QAction* x : tagMenu->actions())
            if (x->isChecked()) chosen << x->data().toString();
        tags->setText(chosen.isEmpty() ? tx("Only tags") : chosen.size() == 1 ? QLatin1Char('#') + chosen.first() : tx("Only %1 tags").arg(chosen.size()));
        model->tick(every, [&](const EntryPtr& e) {
            for (const QString& t : e->tags)
                if (chosen.contains(t, Qt::CaseInsensitive)) return true;
            return false;
        });
    });
    QObject::connect(model, &QAbstractItemModel::dataChanged, &d, update);
    QObject::connect(format, &Segmented::picked, &d, update);
    QObject::connect(lock, &Segmented::picked, &d, update);
    QObject::connect(pictures, &QCheckBox::toggled, &d, update);
    QObject::connect(a, &QLineEdit::textChanged, &d, update);
    QObject::connect(b, &QLineEdit::textChanged, &d, update);
    update();
    // the first ticked item in view
    for (int r = 0; r < model->rowCount(); ++r)
        if (model->ticked(model->at(r))) {
            list->setCurrentIndex(model->index(r));
            list->scrollTo(model->index(r), QAbstractItemView::PositionAtTop);
            break;
        }
    list->setFocus();
    if (d.exec() != QDialog::Accepted) return false;
    c->format = format->current() == "json" ? ExportChoice::Json : format->current() == "csv" ? ExportChoice::Csv : ExportChoice::EgClip;
    const QString lk = lock->current();
    c->lock = lk == "account" ? vault::Lock::Account : lk == "both" ? vault::Lock::Both : lk == "open" ? vault::Lock::Open : vault::Lock::Password;
    c->password = vault::needsPassword(c->lock) ? a->text() : QString();
    c->pictures = pictures->isChecked();
    c->items.clear();
    for (const EntryPtr& e : items)
        if (model->ticked(e) && goesIn(e)) c->items << e;
    settings().exportFormat = format->current();
    settings().exportLock = lk;
    settings().save();
    return true;
}

// ---------------------------------------------------------------- editing, snippets, tags, templates
static QPlainTextEdit* textBox(const QString& text, const QString& name) {
    auto* t = new QPlainTextEdit(text);
    t->setAccessibleName(name);
    t->setTabChangesFocus(true);
    t->setMinimumSize(520, 200);
    return t;
}

EditResult editText(QWidget* parent, QString* text) {
    Dialog d(parent, tx("Edit"), tx("Change it, then save it in its place, or as a new item beside the one you have."));
    auto* t = textBox(*text, tx("Text"));
    d.body()->addWidget(t);
    d.addButton(tx("Cancel"));
    auto* copy = d.addButton(tx("Save as new"));
    QObject::disconnect(copy, &QPushButton::clicked, &d, &QDialog::reject);
    QObject::connect(copy, &QPushButton::clicked, &d, [&d] { d.done(2); });
    auto* save = d.addButton(tx("Save"), true);
    auto check = [&] {
        const bool any = !t->toPlainText().trimmed().isEmpty();
        save->setEnabled(any);
        copy->setEnabled(any);
    };
    QObject::connect(t, &QPlainTextEdit::textChanged, &d, check);
    check();
    t->setFocus();
    t->moveCursor(QTextCursor::End);
    const int r = d.exec();
    if (r == QDialog::Rejected) return EditResult::Cancel;
    *text = t->toPlainText();
    return r == 2 ? EditResult::SaveAsNew : EditResult::Save;
}

static QLineEdit* tagsField(const QStringList& tags) {
    auto* f = new QLineEdit(tags.join(QStringLiteral(", ")));
    f->setPlaceholderText(tx("work, code, address"));
    f->setAccessibleName(tx("Tags, separated by commas"));
    f->setMinimumHeight(30);
    return f;
}

static QStringList tagsOf(const QLineEdit* f) {
    QStringList r;
    for (QString t : f->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        t = t.simplified().remove(QLatin1Char('#'));
        if (!t.isEmpty() && !r.contains(t, Qt::CaseInsensitive)) r << t.left(40);
    }
    return r;
}

bool editSnippet(QWidget* parent, const QString& title, QString* name, QString* text, QStringList* tags) {
    Dialog d(parent, title,
             tx("Words in braces, like {name}, are asked for each time you use it. {date}, {time} and {clipboard} fill themselves in."));
    auto* n = new QLineEdit(*name);
    n->setPlaceholderText(tx("Reply to a customer"));
    n->setAccessibleName(tx("Name"));
    n->setMinimumHeight(30);
    auto* t = textBox(*text, tx("Text"));
    t->setPlaceholderText(tx("Dear {name},\n\nThank you for your message of {date}."));
    auto* g = tagsField(*tags);
    d.body()->addWidget(fieldLabel(tx("Name")));
    d.body()->addWidget(n);
    d.body()->addWidget(fieldLabel(tx("Text")));
    d.body()->addWidget(t);
    auto* asks = new QLabel;
    asks->setProperty("role", "dim");
    asks->setWordWrap(true);
    d.body()->addWidget(asks);
    d.body()->addWidget(fieldLabel(tx("Tags")));
    d.body()->addWidget(g);
    d.addButton(tx("Cancel"));
    auto* save = d.addButton(tx("Save"), true);
    auto check = [&] {
        const QString s = t->toPlainText();
        save->setEnabled(!s.trimmed().isEmpty());
        const QStringList f = snippets::fields(s);
        asks->setText(f.isEmpty() ? tx("It's pasted just as it is.") : tx("It asks for: %1").arg(f.join(QStringLiteral(", "))));
    };
    QObject::connect(t, &QPlainTextEdit::textChanged, &d, check);
    check();
    (name->isEmpty() ? static_cast<QWidget*>(n) : t)->setFocus();
    if (d.exec() != QDialog::Accepted) return false;
    *text = t->toPlainText();
    *name = n->text().simplified();
    if (name->isEmpty()) *name = text->section(QLatin1Char('\n'), 0, 0).simplified().left(60);
    *tags = tagsOf(g);
    return true;
}

bool askName(QWidget* parent, QString* name) {
    Dialog d(parent, name->isEmpty() ? tx("Name it") : tx("Rename it"), tx("Search finds it by its name. Leave it empty to take the name away."));
    auto* field = new QLineEdit(*name);
    field->setAccessibleName(tx("Name"));
    field->setMaxLength(120);
    field->setMinimumWidth(360);
    field->selectAll();
    d.body()->addWidget(field);
    d.addButton(tx("Cancel"));
    d.addButton(tx("Save"), true);
    if (d.exec() != QDialog::Accepted) return false;
    *name = field->text().simplified();
    return true;
}

bool askTags(QWidget* parent, const QStringList& current, const QStringList& all, QStringList* out) {
    Dialog d(parent, tx("Tags"), tx("Words to find it by: search for #work, or choose a tag in the filter. Separate them with commas."));
    auto* f = tagsField(current);
    d.body()->addWidget(f);
    // the ones in use, a click away
    QStringList others;
    for (const QString& t : all)
        if (!current.contains(t, Qt::CaseInsensitive) && others.size() < 12) others << t;
    if (!others.isEmpty()) {
        auto* row = new QHBoxLayout;
        row->setSpacing(6);
        for (const QString& t : std::as_const(others)) {
            auto* b = new QPushButton(QLatin1Char('#') + t);
            b->setObjectName("chip");
            b->setAutoDefault(false);
            b->setAccessibleName(tx("Add the tag %1").arg(t));
            QObject::connect(b, &QPushButton::clicked, &d, [f, b, t] {
                QStringList now = tagsOf(f);
                if (!now.contains(t, Qt::CaseInsensitive)) now << t;
                f->setText(now.join(QStringLiteral(", ")));
                b->setEnabled(false);
            });
            row->addWidget(b);
        }
        row->addStretch(1);
        d.body()->addWidget(fieldLabel(tx("In use")));
        d.body()->addLayout(row);
    }
    d.addButton(tx("Cancel"));
    d.addButton(tx("Save"), true);
    f->setFocus();
    f->end(false);
    if (d.exec() != QDialog::Accepted) return false;
    *out = tagsOf(f);
    return true;
}

bool fillTemplate(QWidget* parent, const QString& name, const QStringList& fields, QHash<QString, QString>* values, const QString& verb) {
    Dialog d(parent, name.isEmpty() ? tx("Fill in") : name, tx("What goes in its place, for each of these:"));
    QList<QLineEdit*> edits;
    for (const QString& f : fields) {
        auto* e = new QLineEdit(values->value(f));
        e->setAccessibleName(f);
        e->setMinimumHeight(30);
        d.body()->addWidget(fieldLabel(f.left(1).toUpper() + f.mid(1)));
        d.body()->addWidget(e);
        edits << e;
    }
    d.addButton(tx("Cancel"));
    d.addButton(verb, true);
    if (!edits.isEmpty()) {
        edits.first()->setFocus();
        edits.first()->selectAll();
    }
    if (d.exec() != QDialog::Accepted) return false;
    for (int i = 0; i < fields.size(); ++i) values->insert(fields[i], edits[i]->text());
    return true;
}
