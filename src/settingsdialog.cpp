#include "settingsdialog.h"

#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QThread>
#include <memory>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include "access.h"
#include "backup.h"
#include "crashreport.h"
#include "dialogs.h"
#include "history.h"
#include "i18n.h"
#include "keymap.h"
#include "pinkeys.h"
#include "rules.h"
#include "motion.h"
#include "settings.h"
#include "crypto.h"
#include "theme.h"
#include "update.h"
#include "version.h"
#include "widgets.h"
#include "winrt.h"
#include "winsys.h"

using theme::t;

namespace {
// a round swatch for an accent colour, with a ring when it's the chosen one
class AccentDot : public QAbstractButton {
public:
    AccentDot(const QString& id, const QString& name, const QColor& c) : id_(id), c_(c) {
        setCheckable(true);
        setAutoExclusive(true);
        setFixedSize(30, 30);
        setToolTip(name);
        setAccessibleName(name);
        setFocusPolicy(Qt::TabFocus);
    }
    QString id() const { return id_; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(5, 5, -5, -5);
        p.setPen(Qt::NoPen);
        p.setBrush(c_);
        p.drawEllipse(r);
        if (isChecked() || underMouse() || hasFocus()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(isChecked() ? t().text : t().text3, 2));
            p.drawEllipse(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
        }
    }
    void enterEvent(QEnterEvent*) override { update(); }
    void leaveEvent(QEvent*) override { update(); }

private:
    QString id_;
    QColor c_;
};

struct Item {
    QString text;
    QVariant value;
};

QComboBox* combo(const QList<Item>& items, const QVariant& now, const QString& name) {
    auto* c = new QComboBox;
    for (const Item& i : items) c->addItem(i.text, i.value);
    int at = c->findData(now);
    if (at < 0) {
        c->addItem(now.toString(), now);  // set by hand in settings.ini
        at = c->count() - 1;
    }
    c->setCurrentIndex(at);
    c->setAccessibleName(name);
    c->setMinimumWidth(150);
    c->setFocusPolicy(Qt::StrongFocus);
    return c;
}

QString minutes(int m) {
    if (m % 1440 == 0) return m == 1440 ? tx("1 day") : tx("%1 days").arg(m / 1440);
    if (m % 60 == 0) return m == 60 ? tx("1 hour") : tx("%1 hours").arg(m / 60);
    return m == 1 ? tx("1 minute") : tx("%1 minutes").arg(m);
}

// a row of settings: what it is and what it does on the left, its control on the right
QWidget* makeRow(const QString& title, const QString& text, QWidget* control, QLabel** textLabel = nullptr, QLabel** titleLabel = nullptr) {
    auto* r = new QWidget;
    auto* h = new QHBoxLayout(r);
    h->setContentsMargins(0, 10, 0, 10);
    h->setSpacing(theme::S4);
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    auto* tl = theme::label(title, theme::Type::Body);
    tl->setWordWrap(true);
    words->addWidget(tl);
    QLabel* dl = nullptr;
    if (!text.isNull()) {
        dl = theme::label(text, theme::Type::Caption, "dim");
        dl->setWordWrap(true);
        words->addWidget(dl);
    }
    h->addLayout(words, 1);
    if (control) {
        h->addWidget(control, 0, Qt::AlignVCenter);
        if (control->accessibleName().isEmpty()) control->setAccessibleName(title);
        if (dl && control->accessibleDescription().isEmpty()) control->setAccessibleDescription(text);
        tl->setBuddy(control);
    }
    if (textLabel) *textLabel = dl;
    if (titleLabel) *titleLabel = tl;
    return r;
}

// while the pages are made: each of their rows, so that it can be found (settingsfind.cpp)
std::function<void(QWidget* row, QVBoxLayout* home, const QString& group, const QString& title, const QString& text, QLabel* titleLabel,
                   QLabel* textLabel)>
    g_made;

// a page of settings: its title, a line about it, then cards of rows
class PageBuilder {
public:
    explicit PageBuilder(QWidget* page) {
        page->setObjectName("settingsPage");
        page->setAttribute(Qt::WA_StyledBackground);
        auto* outer = new QHBoxLayout(page);
        outer->setContentsMargins(theme::S8, theme::S6, theme::S8, theme::S8);
        auto* col = new QWidget;
        col->setMaximumWidth(720);
        v_ = new QVBoxLayout(col);
        v_->setContentsMargins(0, 0, 0, 0);
        v_->setSpacing(theme::S3);
        outer->addWidget(col, 1);
    }
    QLabel* title(const QString& title, const QString& sub) {
        group_.clear();
        v_->addWidget(theme::label(title, theme::Type::Title));
        QLabel* s = theme::label(sub, theme::Type::Body, "dim");
        s->setWordWrap(true);
        v_->addWidget(s);
        v_->addSpacing(theme::S2);
        return s;
    }
    QLabel* heading(const QString& text) {
        v_->addSpacing(theme::S2);
        QLabel* l = theme::label(text, theme::Type::Strong);
        v_->addWidget(l);
        group_ = text;
        return l;
    }
    void card() {
        card_ = new Card;
        cv_ = new QVBoxLayout(card_);
        cv_->setContentsMargins(theme::S4, theme::S1, theme::S4, theme::S1);
        cv_->setSpacing(0);
        v_->addWidget(card_);
        rows_ = 0;
    }
    // a row: what it is and what it does on the left, its control on the right
    QWidget* row(const QString& title, const QString& text, QWidget* control, QLabel** textLabel = nullptr) {
        if (rows_++) cv_->addWidget(hline());
        QLabel *tl = nullptr, *dl = nullptr;
        QWidget* r = makeRow(title, text, control, &dl, &tl);
        if (textLabel) *textLabel = dl;
        cv_->addWidget(r);
        if (g_made) g_made(r, cv_, group_, title, text, tl, dl);
        return r;
    }
    void add(QWidget* w) { v_->addWidget(w); }
    void end() { v_->addStretch(1); }

private:
    QVBoxLayout* v_;
    Card* card_ = nullptr;
    QVBoxLayout* cv_ = nullptr;
    int rows_ = 0;
    QString group_;  // the heading the rows are under
};

// The pages. Getting the keyboard doesn't choose one while none is chosen, which is while a setting is looked for.
class NavList : public QListWidget {
protected:
    void focusInEvent(QFocusEvent* e) override {
        const bool none = currentRow() < 0;
        const QSignalBlocker b(this);
        QListWidget::focusInEvent(e);
        if (none) setCurrentRow(-1);
    }
};

// While a setting is looked for: how many fit on each page. Pages with none are dimmed.
class NavRows : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& o, const QModelIndex& i) const override {
        const QVariant count = i.data(Qt::UserRole + 1);
        p->save();
        if (count.isValid() && !count.toInt()) p->setOpacity(theme::highContrast() ? .6 : t().dark ? .45 : .5);
        QStyledItemDelegate::paint(p, o, i);
        if (count.toInt()) {
            p->setFont(theme::font(theme::Type::Caption));
            p->setPen(t().accentText);
            p->drawText(o.rect.adjusted(0, 0, -12, 0), Qt::AlignRight | Qt::AlignVCenter, QString::number(count.toInt()));
        }
        p->restore();
    }

protected:
    // a long name gives way to the number (Confidentialité et sécurité)
    void initStyleOption(QStyleOptionViewItem* o, const QModelIndex& i) const override {
        QStyledItemDelegate::initStyleOption(o, i);
        const int count = i.data(Qt::UserRole + 1).toInt();
        if (!count) return;
        const int number = QFontMetrics(theme::font(theme::Type::Caption)).horizontalAdvance(QString::number(count));
        const int room = o->rect.width() - o->decorationSize.width() - 30 - number - 12 - theme::S2;
        o->text = o->fontMetrics.elidedText(o->text, Qt::ElideRight, qMax(24, room));
    }
};

}  // namespace

SettingsPage::SettingsPage(History* history, Host* host, QWidget* parent) : QWidget(parent), history_(history), host_(host) {
    auto* h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);
    auto* side = new QWidget;
    side->setObjectName("settingsNav");
    side->setAttribute(Qt::WA_StyledBackground);
    side->setFixedWidth(220);
    auto* sv = new QVBoxLayout(side);
    sv->setContentsMargins(theme::S2, theme::S3, theme::S2, theme::S3);
    sv->setSpacing(theme::S2);
    field_ = new SearchField(tx("Find a setting"));
    field_->setObjectName("findSetting");
    field_->setAccessibleName(tx("Find a setting"));
    field_->installEventFilter(this);
    sv->addWidget(field_);
    nav_ = new NavList;
    nav_->setObjectName("navList");
    nav_->setItemDelegate(new NavRows(nav_));
    nav_->setFrameShape(QFrame::NoFrame);
    nav_->setIconSize(QSize(16, 16));
    nav_->setAccessibleName(tx("Settings pages"));
    nav_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    const QList<QPair<QString, QString>> pages = {{"settings", tx("General")},
                                                  {"keyboard", tx("Keys")},
                                                  {"history", tx("What is kept")},
                                                  {"shield", tx("Privacy and security")},
                                                  {"cloud", tx("Backups")},
                                                  {"palette", tx("Appearance")},
                                                  {"info", tx("About")}};
    for (const auto& [icon, name] : pages) {
        auto* it = new QListWidgetItem(theme::icon(icon), name);
        it->setData(Qt::UserRole, icon);
        nav_->addItem(it);
    }
    sv->addWidget(nav_);
    h->addWidget(side);

    stack_ = new QStackedWidget;
    g_made = [this](QWidget* row, QVBoxLayout* home, const QString& group, const QString& title, const QString& text, QLabel* titleLabel,
                    QLabel* textLabel) { addSetting(row, home, group, title, text, titleLabel, textLabel); };
    const QList<QWidget* (SettingsPage::*)()> makers = {&SettingsPage::general, &SettingsPage::keysPage, &SettingsPage::kept, &SettingsPage::privacy,
                                                       &SettingsPage::backups, &SettingsPage::appearance, &SettingsPage::about};
    for (int i = 0; i < makers.size(); ++i) {
        building_ = i;
        stack_->addWidget(scroll((this->*makers[i])()));
    }
    g_made = nullptr;
    results_ = new QScrollArea;
    results_->setObjectName("foundSettings");
    results_->setWidgetResizable(true);
    results_->setFrameShape(QFrame::NoFrame);
    results_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    stack_->addWidget(results_);
    say_ = new QTimer(this);
    say_->setSingleShot(true);
    say_->setInterval(600);
    connect(say_, &QTimer::timeout, this, [this] { access::announce(said_, field_); });
    connect(field_, &QLineEdit::textChanged, this, &SettingsPage::find);
    h->addWidget(stack_, 1);
    connect(nav_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0) return;
        if (searching_) {  // to that page, and the first setting found there
            for (int i : std::as_const(shown_))
                if (findable_[i].page == row) {
                    QWidget* hit = findable_[i].target ? findable_[i].target.data() : findable_[i].row.data();
                    if (hit) return go(hit, row);
                }
            endSearch(false);
        }
        if (row == stack_->currentIndex()) return;
        if (isVisible()) motion::switchTo(stack_, stack_->widget(row), motion::Way::Up);
        else stack_->setCurrentIndex(row);
    });
    // a page chosen by a tool rather than by the keys or the mouse (Narrator, Voice Access and the like select it): it's
    // the one shown, too
    connect(nav_, &QListWidget::itemSelectionChanged, this, [this] {
        const QList<QListWidgetItem*> chosen = nav_->selectedItems();
        if (chosen.size() == 1 && nav_->row(chosen.first()) != nav_->currentRow()) nav_->setCurrentRow(nav_->row(chosen.first()));
    });
    nav_->setCurrentRow(0);
    setFocusProxy(field_);
    refresh();
}

QWidget* SettingsPage::scroll(QWidget* page) {
    auto* s = new QScrollArea;
    s->setWidget(page);
    s->setWidgetResizable(true);
    s->setFrameShape(QFrame::NoFrame);
    s->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    return s;
}

void SettingsPage::showPage(int page) {
    endSearch(false);
    nav_->setCurrentRow(qBound(0, page, nav_->count() - 1));
    if (stack_->currentIndex() != nav_->currentRow()) stack_->setCurrentIndex(nav_->currentRow());
    refresh();
}

int SettingsPage::page() const { return nav_->currentRow(); }

void SettingsPage::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) {
        if (endFinding()) {
            field_->setFocus(Qt::OtherFocusReason);
            return;
        }
        emit back();
        return;
    }
    QWidget::keyPressEvent(e);
}

void SettingsPage::saveAndApply() {
    settings().save();
    emit changed();
    if (searching_) mark();  // the theme may have changed: the marks in its colours
}

void SettingsPage::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    refreshDesktop();
}

void SettingsPage::showDesktopIcon() {
    if (desktop_) go(desktop_->parentWidget(), General);
    else showPage(General);
}

void SettingsPage::refreshDesktop() {
    if (!desktop_) return;
    const QSignalBlocker b(desktop_);
    desktop_->setChecked(winsys::hasDesktopIcon());
}

// ---------------------------------------------------------------- general
QWidget* SettingsPage::general() {
    auto* page = new QWidget;
    PageBuilder b(page);
    b.title(tx("General"), portable() ? tx("How you bring Keepsake up. This one is portable: it keeps everything in the Data folder beside it, and "
                                           "leaves nothing on the PC.")
                                      : tx("How Keepsake starts, and how you bring it up."));
    b.card();
    if (!portable()) {
        auto* start = new ToggleSwitch;
        start->setChecked(winsys::startsWithWindows());
        connect(start, &ToggleSwitch::toggled, this, [this](bool on) {
            settings().startWithWindows = on;
            winsys::setStartWithWindows(on);
            saveAndApply();
        });
        b.row(tx("Start with Windows"), tx("Keepsake starts quietly when you sign in, so nothing you copy is missed."), start);

        desktop_ = new ToggleSwitch;
        connect(desktop_, &ToggleSwitch::toggled, this, [this](bool on) {
            if (!winsys::setDesktopIcon(on))
                emit message(on ? tx("The icon couldn't be put on the desktop.")
                                : tx("This icon is on the desktop of everyone who uses this PC. Only an administrator can take it away."),
                             "error");
            refreshDesktop();
        });
        b.row(tx("Icon on the desktop"), tx("Keepsake's icon on your desktop, to open it with a double-click."), desktop_);
    }

    auto* keys = new QPushButton(tx("Change keys…"));
    connect(keys, &QPushButton::clicked, this, [this] { showPage(Keys); });
    b.row(tx("Keys"), QStringLiteral(" "), keys, &keysText_);

    auto* paste = new ToggleSwitch;
    paste->setChecked(settings().pasteAfterPick);
    connect(paste, &ToggleSwitch::toggled, this, [this](bool on) {
        settings().pasteAfterPick = on;
        saveAndApply();
    });
    b.row(tx("Paste after choosing"), tx("When the shortcut opened it, choosing an item pastes it into the app you were in. Off: it's only copied."), paste);

    auto* plain = new QPushButton(tx("Choose apps…"));
    connect(plain, &QPushButton::clicked, this, [this] {
        if (!chooseApps(&settings().plainApps, tx("Paste plain text into these apps"),
                        tx("What Keepsake pastes into these apps is always plain text, without fonts, colours or links. Word or Outlook, for "
                           "example, if you never want the look of what you copied.")))
            return;
        saveAndApply();
        refresh();
    });
    b.row(tx("Paste plain text into these apps"), QStringLiteral(" "), plain, &plainText_);

    auto* note = new ToggleSwitch;
    note->setChecked(settings().copyNote);
    connect(note, &ToggleSwitch::toggled, this, [this](bool on) {
        settings().copyNote = on;
        saveAndApply();
    });
    b.row(tx("Show “Copied” when you copy"), tx("A short note by the pointer says what was kept. It doesn't take the focus or get in the way of clicks."), note);

    addLanguage_ = new QPushButton(tx("Add a language…"));
    connect(addLanguage_, &QPushButton::clicked, this, &SettingsPage::chooseLanguages);
    b.row(tx("Languages it reads"), QStringLiteral(" "), addLanguage_, &languagesText_);
    refreshLanguages();

    auto* tray = new ToggleSwitch;
    tray->setChecked(settings().closeToTray);
    connect(tray, &ToggleSwitch::toggled, this, [this](bool on) {
        settings().closeToTray = on;
        saveAndApply();
    });
    b.row(tx("Keep recording when the window is closed"), QStringLiteral(" "), tray, &trayText_);

    if (!portable()) {
        auto* assoc = new ToggleSwitch;
        assoc->setChecked(settings().associate);
        connect(assoc, &ToggleSwitch::toggled, this, [this](bool on) {
            settings().associate = on;
            winsys::associate(on);
            saveAndApply();
        });
        b.row(tx("Open .keepsake files with Keepsake"), tx("Double-click an export to import it, with its dates and times."), assoc);
    }
    b.end();
    return page;
}

// ---------------------------------------------------------------- keys
QWidget* SettingsPage::keysPage() {
    auto* page = new QWidget;
    PageBuilder b(page);
    b.title(tx("Keys"), tx("Click a key, then press the new one. Backspace leaves it without a key; Esc keeps it as it was."));
    b.heading(tx("Anywhere in Windows"));
    b.card();
    for (const keymap::Action& a : keymap::all())
        if (a.scope == keymap::Scope::Anywhere) b.row(tx(a.what), a.about ? tx(a.about) : QString(), keyControl(QLatin1String(a.id)));
    if (!portable()) {
        b.card();
        winV_ = new ToggleSwitch;
        winV_->setChecked(settings().winV);
        connect(winV_, &ToggleSwitch::toggled, this, [this](bool on) {
            if (on == settings().winV) return;
            if (on && !confirm(window(), tx("Open Keepsake with Win+V?"),
                               tx("Windows' own clipboard history gives up Win+V, and Win+V opens Keepsake instead. Windows takes this in when you "
                                  "sign in again; until then Win+V stays Windows'. Turning this off gives it back."),
                               tx("Use Win+V"))) {
                winV_->setChecked(false);
                return;
            }
            if (!winsys::takeWinV(on)) {
                emit message(tx("Windows' setting for Win+V couldn't be changed."), "error");
                winV_->setChecked(settings().winV);
                return;
            }
            settings().winV = on;
            host_->setWinV(on);
            saveAndApply();
            refreshKeys();
            emit message(on ? (host_->winVWorks() ? tx("Win+V opens Keepsake now") : tx("Win+V opens Keepsake after you sign in to Windows again"))
                            : tx("Win+V is Windows' own clipboard history again, after you sign in again"),
                         "keyboard");
        });
        b.row(tx("Open with Win+V"), QStringLiteral(" "), winV_, &winVText_);
    }
    addDoor(Keys, b.heading(tx("Pinned items")), tx("Keys for pinned items"),
            tx("A pinned item can have a key of its own, which pastes it in any app."));
    pinKeysBox_ = new QWidget;
    auto* pv = new QVBoxLayout(pinKeysBox_);
    pv->setContentsMargins(0, 0, 0, 0);
    b.add(pinKeysBox_);
    refreshPinKeys();
    b.heading(tx("In Keepsake"));
    b.card();
    for (const keymap::Action& a : keymap::all())
        if (a.scope == keymap::Scope::Window) b.row(tx(a.what), a.about ? tx(a.about) : QString(), keyControl(QLatin1String(a.id)));
    b.card();
    resetKeys_ = new QPushButton(theme::icon("undo"), tx("Reset all keys"));
    connect(resetKeys_, &QPushButton::clicked, this, &SettingsPage::resetAllKeys);
    b.row(tx("Reset all keys"), tx("Every key back as it was when Keepsake came."), resetKeys_);
    b.end();
    refreshKeys();
    return page;
}

QWidget* SettingsPage::keyControl(const QString& id) {
    auto* w = new QWidget;
    auto* h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(theme::S1);
    auto* field = new KeyField(keymap::of(id));
    field->setDigits(id == u"first");
    if (const keymap::Action* a = keymap::find(id)) field->setAccessibleName(tx(a->what));
    auto* reset = theme::iconButton("undo", tx("Back to %1").arg(keymap::text(id, keymap::standard(id))), 14);
    reset->setAccessibleName(tx("Back to %1").arg(keymap::text(id, keymap::standard(id))));
    QSizePolicy keep = reset->sizePolicy();
    keep.setRetainSizeWhenHidden(true);  // nothing moves when it comes and goes
    reset->setSizePolicy(keep);
    h->addWidget(field);
    h->addWidget(reset);
    keyFields_.insert(id, field);
    keyResets_.insert(id, reset);
    connect(field, &KeyField::picked, this, [this, id](const QKeySequence& k) { setKey(id, k); });
    // the keys Windows hands to Keepsake can be pressed here too, and not open it meanwhile
    connect(field, &KeyField::listening, this, [this](bool on) { host_->pauseHotkeys(on); });
    connect(reset, &QToolButton::clicked, this, [this, id] { setKey(id, keymap::standard(id)); });
    return w;
}

namespace {
// the keys Windows hands to Keepsake from any app; false: another app has them (or it isn't one of those)
bool giveToWindows(Host* host, const QString& id, const QKeySequence& k) {
    if (id == u"open") return host->setHotkey(k);
    if (id == u"screenText") return host->setTextHotkey(k);
    if (id == u"quick") return host->setQuickHotkey(k);
    return false;
}
bool windowsHas(const QString& id) { return id == u"open" || id == u"screenText" || id == u"quick"; }
}  // namespace

bool SettingsPage::applyKey(const QString& id, const QKeySequence& k, bool quiet) {
    // the ones Windows hands over first: another app may have them
    if (windowsHas(id)) {
        const QKeySequence before = keymap::of(id);
        if (!giveToWindows(host_, id, k)) {
            if (!quiet) emit message(tx("%1 is taken by Windows or another app. Choose another one.").arg(keymap::text(k)), "warning");
            giveToWindows(host_, id, before);
            return false;
        }
    }
    keymap::set(id, k);
    return true;
}

void SettingsPage::setKey(const QString& id, const QKeySequence& k) {
    const keymap::Action* a = keymap::find(id);
    const QKeySequence before = keymap::of(id);
    if (!a || k == before) return refreshKeys();
    if (const QString why = keymap::problem(id, k); !why.isEmpty()) {
        emit message(why, "warning");
        return refreshKeys();
    }
    // another one has it: it's moved here, if that's what the person wants
    const QString other = keymap::owner(id, k);
    const QKeySequence otherBefore = other.isEmpty() ? QKeySequence() : keymap::of(other);
    if (!other.isEmpty()) {
        const QString was = tx(keymap::find(other)->what), now = tx(a->what), name = keymap::text(id, k);
        if (!confirm(window(), tx("Use %1 here?").arg(name),
                     tx("%1 is the key for “%2”. Use it for “%3” instead? “%2” is left without a key.").arg(name, was, now), tx("Use it here")))
            return refreshKeys();
        applyKey(other, {}, true);
    }
    if (!applyKey(id, k)) {
        if (!other.isEmpty()) applyKey(other, otherBefore, true);
        return refreshKeys();
    }
    settings().save();
    refreshKeys();
    emit changed();
    emit message(k.isEmpty() ? tx("“%1” has no key now").arg(tx(a->what)) : tx("“%1” is %2 now").arg(tx(a->what), keymap::text(id)), "keyboard");
}

void SettingsPage::resetAllKeys() {
    QStringList ids, failed;
    for (const keymap::Action& a : keymap::all())
        if (keymap::changed(QLatin1String(a.id))) ids << QLatin1String(a.id);
    if (ids.isEmpty()) return;
    // the ones Windows hands over let go first, so they can change places
    for (const QString& id : std::as_const(ids))
        if (windowsHas(id)) giveToWindows(host_, id, {});
    for (const QString& id : std::as_const(ids)) {
        if (applyKey(id, keymap::standard(id), true)) continue;
        failed << tx(keymap::find(id)->what);
        if (windowsHas(id)) giveToWindows(host_, id, keymap::of(id));
    }
    settings().save();
    refreshKeys();
    emit changed();
    emit message(failed.isEmpty() ? tx("Every key is back as it was") : tx("Another app has the keys for %1, so they stay as they were").arg(failed.join(", ")),
                 failed.isEmpty() ? "undo" : "warning");
}

void SettingsPage::refreshKeys() {
    field_->setToolTip(theme::tip(tx("Find a setting"), keymap::text(QStringLiteral("search"))));
    bool any = false;
    for (auto it = keyFields_.cbegin(); it != keyFields_.cend(); ++it) {
        it.value()->setKeys(keymap::of(it.key()));
        const bool changed = keymap::changed(it.key());
        keyResets_.value(it.key())->setVisible(changed);
        any = any || changed;
    }
    if (resetKeys_) resetKeys_->setEnabled(any);
    if (keysText_) {
        const QString open = keymap::text(QStringLiteral("open")), text = keymap::text(QStringLiteral("screenText"));
        QString s = open.isEmpty() ? tx("No key opens Keepsake from other apps.") : tx("%1 opens Keepsake from any app.").arg(open);
        if (const QString quick = keymap::text(QStringLiteral("quick")); !quick.isEmpty())
            s += QLatin1Char(' ') + tx("%1 shows a small list where you type.").arg(quick);
        if (!text.isEmpty()) s += QLatin1Char(' ') + tx("%1 copies text from the screen.").arg(text);
        keysText_->setText(s + QLatin1Char(' ') + tx("Change these and every other key."));
    }
    if (winVText_) {
        if (!settings().winV)
            winVText_->setText(tx("Win+V opens Keepsake, in place of Windows' own clipboard history. %1 goes on working too.")
                                   .arg(keymap::text(QStringLiteral("open")).isEmpty() ? tx("Keepsake's own key") : keymap::text(QStringLiteral("open"))));
        else if (host_->winVWorks())
            winVText_->setText(tx("On: Win+V opens Keepsake. Off gives it back to Windows' own clipboard history."));
        else
            winVText_->setText(tx("On, from the next time you sign in to Windows: until then, Win+V is still Windows' own clipboard history."));
    }
    if (trayText_) {
        const QString quit = keymap::text(QStringLiteral("quit"));
        trayText_->setText(quit.isEmpty() ? tx("Keepsake stays in the notification area, next to the clock. Quit it from there.")
                                          : tx("Keepsake stays in the notification area, next to the clock. Quit it from there or with %1.").arg(quit));
    }
}

// ---------------------------------------------------------------- what is kept
QWidget* SettingsPage::kept() {
    auto* page = new QWidget;
    PageBuilder b(page);
    b.title(tx("What is kept"), tx("Everything you copy is kept, newest first, until one of these limits says otherwise. Pinned items are always kept."));
    b.card();
    QList<Item> counts;
    for (int n : {100, 250, 500, 1000, 2500, 5000, 10000}) counts << Item{tx("%1 items").arg(QLocale().toString(n)), n};
    counts << Item{tx("No limit"), 0};
    auto* most = combo(counts, settings().maxItems, tx("Keep at most"));
    connect(most, &QComboBox::activated, this, [this, most](int i) {
        const int n = most->itemData(i).toInt();
        int unpinned = 0;
        for (const EntryPtr& e : history_->items()) unpinned += !e->pinned();
        if (n > 0 && unpinned > n &&
            !confirm(this, tx("Keep only %1 items?").arg(QLocale().toString(n)),
                     tx("The %1 oldest items that aren't pinned are erased now. This can't be undone.").arg(QLocale().toString(unpinned - n)), tx("Erase them"))) {
            most->setCurrentIndex(most->findData(settings().maxItems));
            return;
        }
        settings().maxItems = n;
        saveAndApply();
    });
    b.row(tx("Keep at most"), tx("When there are more, the oldest go first."), most);

    QList<Item> days = {{tx("Never"), 0}};
    for (int d : {1, 7, 30, 90, 365}) days << Item{d == 365 ? tx("1 year") : d == 1 ? tx("1 day") : tx("%1 days").arg(d), d};
    auto* older = combo(days, settings().keepDays, tx("Forget items older than"));
    connect(older, &QComboBox::activated, this, [this, older](int i) {
        const int d = older->itemData(i).toInt();
        const qint64 cut = QDateTime::currentMSecsSinceEpoch() - qint64(d) * 86400000;
        int gone = 0;
        if (d > 0)
            for (const EntryPtr& e : history_->items()) gone += !e->pinned() && e->time < cut;
        if (gone && !confirm(this, tx("Forget what is older?"), tx("%1 items are older than that, and are erased now. This can't be undone.").arg(QLocale().toString(gone)),
                             tx("Erase them"))) {
            older->setCurrentIndex(older->findData(settings().keepDays));
            return;
        }
        settings().keepDays = d;
        saveAndApply();
    });
    b.row(tx("Forget items older than"), tx("Pinned items stay, however old they are."), older);

    b.card();
    auto toggleRow = [this, &b](const QString& title, const QString& text, bool* value) {
        auto* s = new ToggleSwitch;
        s->setChecked(*value);
        connect(s, &ToggleSwitch::toggled, this, [this, value](bool on) {
            *value = on;
            saveAndApply();
        });
        b.row(title, text, s);
    };
    toggleRow(tx("Pictures"), tx("Screenshots and copied pictures. They are kept as PNG, encrypted like everything else."), &settings().recordPictures);
    toggleRow(tx("Text in pictures"),
              tx("Windows reads the text in each picture on this PC, so search finds a screenshot by what's written in it. Turned off, "
                 "the text read so far is forgotten."),
              &settings().readPictures);
    toggleRow(tx("Files and folders"), tx("What you copy in File Explorer: the paths, not the files themselves."), &settings().recordFiles);
    toggleRow(tx("Formatting"), tx("Text from web pages and documents keeps its look, to paste it as it was. Without it, only the text is kept."),
              &settings().recordFormatting);
    toggleRow(tx("Clean links"),
              tx("Parts of copied links that only track who clicked them, like utm_source and fbclid, are taken out. What you paste is the "
                 "clean link."),
              &settings().cleanLinks);

    QList<Item> mb;
    for (int n : {5, 10, 25, 50, 100}) mb << Item{tx("%1 MB").arg(n), n};
    auto* pic = combo(mb, settings().maxPictureMB, tx("Largest picture"));
    connect(pic, &QComboBox::activated, this, [this, pic](int i) {
        settings().maxPictureMB = pic->itemData(i).toInt();
        saveAndApply();
    });
    b.row(tx("Largest picture"), tx("Larger ones aren't kept. A full-screen screenshot is about 1 to 5 MB."), pic);
    QList<Item> kb = {{tx("256 KB"), 256}, {tx("1 MB"), 1024}, {tx("4 MB"), 4096}, {tx("16 MB"), 16384}};
    auto* text = combo(kb, settings().maxTextKB, tx("Longest text"));
    connect(text, &QComboBox::activated, this, [this, text](int i) {
        settings().maxTextKB = text->itemData(i).toInt();
        saveAndApply();
    });
    b.row(tx("Longest text"), tx("Longer copies aren't kept. 1 MB is about 500 pages."), text);

    addDoor(Kept, b.heading(tx("Rules")), tx("Rules"),
            tx("Tag, hide or pin what you copy from an app or a site, or leave out what matches a pattern."));
    rulesBox_ = new QWidget;
    auto* rv = new QVBoxLayout(rulesBox_);
    rv->setContentsMargins(0, 0, 0, 0);
    b.add(rulesBox_);
    refreshRules();

    b.card();
    auto* clear = new QPushButton(theme::icon("clear"), tx("Clear history…"));
    connect(clear, &QPushButton::clicked, this, &SettingsPage::clearRequested);
    b.row(tx("Clear the history"), tx("Everything except pinned items and snippets is erased from this PC."), clear);
    b.end();
    return page;
}

// ---------------------------------------------------------------- privacy and security
QWidget* SettingsPage::privacy() {
    auto* page = new QWidget;
    PageBuilder b(page);
    privacySub_ = b.title(tx("Privacy and security"), QString());
    b.card();
    auto* pwButtons = new QWidget;
    auto* ph = new QHBoxLayout(pwButtons);
    ph->setContentsMargins(0, 0, 0, 0);
    ph->setSpacing(theme::S2);
    setPw_ = new QPushButton(theme::icon("key"), tx("Set a password…"));
    changePw_ = new QPushButton(tx("Change…"));
    removePw_ = new QPushButton(tx("Remove…"));
    for (auto* p : {setPw_, changePw_, removePw_}) ph->addWidget(p);
    connect(setPw_, &QPushButton::clicked, this, &SettingsPage::choosePassword);
    connect(changePw_, &QPushButton::clicked, this, &SettingsPage::changePassword);
    connect(removePw_, &QPushButton::clicked, this, &SettingsPage::removePassword);
    b.row(tx("Password"), QStringLiteral(" "), pwButtons, &passwordText_);
    pwButtons->setAccessibleName(tx("Password"));

    QList<Item> after;
    for (int m : {1, 2, 5, 10, 15, 30, 60}) after << Item{minutes(m), m};
    after << Item{tx("Never"), 0};
    lockAfter_ = combo(after, settings().autoLockMin, tx("Lock after"));
    connect(lockAfter_, &QComboBox::activated, this, [this](int i) {
        settings().autoLockMin = lockAfter_->itemData(i).toInt();
        saveAndApply();
    });
    b.row(tx("Lock when you're away for"), tx("Counts while Keepsake isn't in front. What you copy is still recorded while it's locked."), lockAfter_);
    lockWithWindows_ = new ToggleSwitch;
    lockWithWindows_->setChecked(settings().lockWithWindows);
    connect(lockWithWindows_, &ToggleSwitch::toggled, this, [this](bool on) {
        settings().lockWithWindows = on;
        saveAndApply();
    });
    b.row(tx("Lock when Windows locks"), tx("Win+L, the screen saver, or sleep locks Keepsake as well."), lockWithWindows_);
    hello_ = new ToggleSwitch;
    hello_->setChecked(!settings().helloKey.isEmpty());
    connect(hello_, &ToggleSwitch::toggled, this, &SettingsPage::setHello);
    b.row(tx("Unlock with Windows Hello"), QStringLiteral(" "), hello_, &helloText_);
    hello::available(this, [this](bool ok) {
        helloAvailable_ = ok;
        refresh();
    });
    eraseAfterTries_ = new ToggleSwitch;
    eraseAfterTries_->setChecked(settings().eraseAfterTries);
    connect(eraseAfterTries_, &ToggleSwitch::toggled, this, [this](bool on) {
        settings().eraseAfterTries = on;
        saveAndApply();
    });
    b.row(tx("Erase the history after 10 wrong passwords"),
          tx("For someone who tries to guess it. After 5 wrong passwords in a row Keepsake makes them wait anyway, longer each time."), eraseAfterTries_);

    // histories locked with an old password, after "Forgot the password?": there only when there are some
    sealedBox_ = new QWidget;
    auto* sv = new QVBoxLayout(sealedBox_);
    sv->setContentsMargins(0, 0, 0, 0);
    sv->setSpacing(theme::S3);
    b.add(sealedBox_);

    b.heading(tx("What isn't kept"));
    b.card();
    auto* respect = new ToggleSwitch;
    respect->setChecked(settings().respectApps);
    connect(respect, &ToggleSwitch::toggled, this, [this](bool on) {
        settings().respectApps = on;
        saveAndApply();
    });
    b.row(tx("Leave out what password managers mark as private"),
          tx("KeePass, 1Password, Bitwarden and others tell Windows not to keep what they copy. Keepsake listens."), respect);
    auto* privateCopies = combo({{tx("Keep them for a while"), "forget"}, {tx("Leave them out"), "skip"}, {tx("Keep them"), "keep"}},
                                settings().privateCopies, tx("Copies from private browser windows"));
    connect(privateCopies, &QComboBox::activated, this, [this, privateCopies](int i) {
        settings().privateCopies = privateCopies->itemData(i).toString();
        saveAndApply();
    });
    b.row(tx("Copies from private browser windows"),
          tx("Incognito and InPrivate windows ask not to keep what's copied in them. For a while: you can still paste it, then it's "
             "erased with the hidden items."),
          privateCopies);
    auto* apps = new QPushButton(tx("Change…"));
    connect(apps, &QPushButton::clicked, this, [this] {
        if (!chooseApps(&settings().ignoredApps, tx("Apps to leave out"), tx("Nothing copied in these apps is kept. Password managers are on the list already."),
                        Settings::defaultIgnored()))
            return;
        saveAndApply();
        refresh();
    });
    b.row(tx("Apps to leave out"), QStringLiteral(" "), apps, &appsText_);

    auto* secrets = combo({{tx("Hide it"), "hide"}, {tx("Don't keep it"), "skip"}, {tx("Keep it as it is"), "keep"}}, settings().secrets,
                          tx("When something looks like a password, key or card number"));
    connect(secrets, &QComboBox::activated, this, [this, secrets](int i) {
        settings().secrets = secrets->itemData(i).toString();
        saveAndApply();
    });
    b.row(tx("When something looks like a password, key or card number"),
          tx("Hidden items show only “Hidden” in the list until you choose to see them, and are erased after a while."), secrets);
    QList<Item> forget;
    for (int m : {1, 5, 15, 60, 1440}) forget << Item{minutes(m), m};
    forget << Item{tx("Never"), 0};
    auto* forgetBox = combo(forget, settings().forgetSecretsMin, tx("Erase hidden items after"));
    connect(forgetBox, &QComboBox::activated, this, [this, forgetBox](int i) {
        settings().forgetSecretsMin = forgetBox->itemData(i).toInt();
        saveAndApply();
    });
    b.row(tx("Erase hidden items after"), tx("And copies from private windows. Counted from when they were copied; pinned ones stay."), forgetBox);
    QList<Item> clear;
    for (int s : {10, 30, 60, 120}) clear << Item{s < 60 ? tx("%1 seconds").arg(s) : minutes(s / 60), s};
    clear << Item{tx("Never"), 0};
    auto* clearBox = combo(clear, settings().clearClipboardSec, tx("Clear the clipboard after pasting a hidden item"));
    connect(clearBox, &QComboBox::activated, this, [this, clearBox](int i) {
        settings().clearClipboardSec = clearBox->itemData(i).toInt();
        saveAndApply();
    });
    b.row(tx("Clear the clipboard after pasting a hidden item"), tx("Only if it's still there by then. Windows' own clipboard history is told not to keep it."),
          clearBox);

    b.heading(tx("On this PC"));
    b.card();
    auto toggleRow = [this, &b](const QString& title, const QString& text, bool* value) {
        auto* s = new ToggleSwitch;
        s->setChecked(*value);
        connect(s, &ToggleSwitch::toggled, this, [this, value](bool on) {
            *value = on;
            saveAndApply();
        });
        b.row(title, text, s);
    };
    toggleRow(tx("Hide the window from screenshots and screen sharing"), tx("Others in a meeting, and screenshot tools, see an empty window instead."),
              &settings().hideFromCapture);
    toggleRow(tx("Erase deleted items from the disk at once"),
              tx("The history is written anew with a new key soon after you delete something, so it can't be recovered, not even from the disk."),
              &settings().eraseAtOnce);
    toggleRow(tx("Clear the history when Keepsake quits"), tx("Pinned items stay."), &settings().clearOnExit);

    b.card();
    auto* erase = new QPushButton(theme::icon("delete", theme::Tint::Bad), tx("Erase everything…"));
    connect(erase, &QPushButton::clicked, this, &SettingsPage::eraseAllRequested);
    b.row(tx("Erase everything"), tx("The whole history, pinned items and snippets too. This can't be undone."), erase);
    b.end();
    return page;
}

// ---------------------------------------------------------------- rules for what's copied
namespace {
// the apps things were copied from, for a rule: exe → the name people know
QList<QPair<QString, QString>> recentApps(History* history) {
    QList<QPair<QString, QString>> apps;
    QSet<QString> seen;
    for (const EntryPtr& e : history->items()) {
        if (e->sourceExe.isEmpty() || e->snippet() || seen.contains(e->sourceExe.toLower())) continue;
        if (e->sourceExe.compare(QLatin1String("Keepsake.exe"), Qt::CaseInsensitive) == 0) continue;
        seen.insert(e->sourceExe.toLower());
        apps.append({e->sourceExe, e->source.isEmpty() ? QFileInfo(e->sourceExe).completeBaseName() : e->source});
        if (apps.size() >= 20) break;
    }
    return apps;
}

QString appNameOf(History* history, const QString& exe) {
    for (const EntryPtr& e : history->items())
        if (!e->source.isEmpty() && e->sourceExe.compare(exe, Qt::CaseInsensitive) == 0) return e->source;
    return exe;
}
}  // namespace

void SettingsPage::refreshRules() {
    if (!rulesBox_) return;
    while (QLayoutItem* old = rulesBox_->layout()->takeAt(0)) {
        delete old->widget();
        delete old;
    }
    auto* card = new Card;
    auto* cv = new QVBoxLayout(card);
    cv->setContentsMargins(theme::S4, theme::S1, theme::S4, theme::S1);
    cv->setSpacing(0);
    rulesBox_->layout()->addWidget(card);
    const QList<Rule>& list = settings().copyRules;
    for (int i = 0; i < list.size(); ++i) {
        const Rule& r = list[i];
        const QString when = rules::whenText(r, r.when == u"app" ? appNameOf(history_, r.match) : QString());
        auto* buttons = new QWidget;
        auto* h = new QHBoxLayout(buttons);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(theme::S1);
        auto* edit = theme::iconButton("edit", tx("Change the rule"), 14);
        edit->setAccessibleName(tx("Change the rule: %1").arg(when));
        auto* remove = theme::iconButton("delete", tx("Remove the rule"), 14);
        remove->setAccessibleName(tx("Remove the rule: %1").arg(when));
        h->addWidget(edit);
        h->addWidget(remove);
        connect(edit, &QAbstractButton::clicked, this, [this, i] { editRule(i); });
        connect(remove, &QAbstractButton::clicked, this, [this, i] {
            if (i >= settings().copyRules.size()) return;
            const Rule gone = settings().copyRules.takeAt(i);
            saveAndApply();
            QTimer::singleShot(0, this, [this] { refreshRules(); });  // not while its button is still being clicked
            emit messageWithAction(tx("Rule removed"), "delete", tx("Undo"), [this, gone, i] {
                settings().copyRules.insert(qMin(i, int(settings().copyRules.size())), gone);
                saveAndApply();
                refreshRules();
            });
        });
        if (i) cv->addWidget(hline());
        QWidget* row = makeRow(when, rules::thenText(r), buttons);
        auto* icon = new QLabel;  // what the rule looks at, as in the dialog
        icon->setPixmap(theme::icon(rules::icon(r)).pixmap(16, 16));
        icon->setFixedWidth(20);
        static_cast<QHBoxLayout*>(row->layout())->insertWidget(0, icon);
        cv->addWidget(row);
    }
    if (!list.isEmpty()) cv->addWidget(hline());
    auto* add = new QPushButton(theme::icon("add"), tx("Add a rule…"));
    connect(add, &QPushButton::clicked, this, [this] { editRule(-1); });
    cv->addWidget(list.isEmpty() ? makeRow(tx("No rules yet"),
                                           tx("A rule can tag what you copy in an app, keep a website's text without its formatting, "
                                              "or never keep text that has some words."),
                                           add)
                                 : makeRow(tx("Every rule that fits a copy is used. “Don't keep it” goes before the rest."), QString(), add));
}

void SettingsPage::editRule(int index) {
    const bool adding = index < 0 || index >= settings().copyRules.size();
    Rule rule = adding ? Rule{} : settings().copyRules[index];
    Dialog d(this, adding ? tx("Add a rule") : tx("Change the rule"), tx("It's used for what you copy from now on. What's kept already stays as it is."));
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(theme::S2);
    grid->setVerticalSpacing(theme::S1);
    auto* whenLabel = theme::label(tx("When it's"), theme::Type::Caption, "dim");
    auto* thenLabel = theme::label(tx("Then"), theme::Type::Caption, "dim");
    auto* when = new QComboBox;
    when->setAccessibleName(tx("When it's"));
    when->addItem(theme::icon("monitor"), tx("Copied in an app"), "app");
    when->addItem(theme::icon("globe"), tx("Copied from a website"), "site");
    when->addItem(theme::icon("font"), tx("Text that has these words"), "words");
    when->addItem(theme::icon("code"), tx("Text that matches a pattern"), "pattern");
    when->setCurrentIndex(qMax(0, when->findData(rule.when)));
    // what it looks for: an app from the list, or words
    auto* app = new QComboBox;
    app->setAccessibleName(tx("App"));
    for (const auto& [exe, name] : recentApps(history_)) app->addItem(QStringLiteral("%1 (%2)").arg(name, exe), exe);
    if (rule.when == u"app" && !rule.match.isEmpty() && app->findData(rule.match, Qt::UserRole, Qt::MatchFixedString) < 0)
        app->insertItem(0, rule.match, rule.match);
    app->addItem(theme::icon("folder_open"), tx("Another app…"), QString());
    if (rule.when == u"app") app->setCurrentIndex(qMax(0, app->findData(rule.match, Qt::UserRole, Qt::MatchFixedString)));
    auto* words = new QLineEdit(rule.when == u"app" ? QString() : rule.match);
    words->setAccessibleName(tx("What it looks for"));
    auto* then = new QComboBox;
    then->setAccessibleName(tx("Then"));
    then->addItem(theme::icon("tag"), tx("Add a tag"), "tag");
    then->addItem(theme::icon("text"), tx("Keep it as plain text"), "plain");
    then->addItem(theme::icon("shield"), tx("Hide it, like a password"), "hide");
    then->addItem(theme::icon("pin"), tx("Pin it"), "pin");
    then->addItem(theme::icon("close"), tx("Don't keep it"), "skip");
    then->setCurrentIndex(qMax(0, then->findData(rule.then)));
    auto* tag = new QLineEdit(rule.tag);
    tag->setAccessibleName(tx("Tag"));
    tag->setPlaceholderText(tx("A tag, like code"));
    for (QComboBox* c : {when, then}) c->setMinimumWidth(210);
    app->setMinimumWidth(240);
    words->setMinimumWidth(240);
    grid->addWidget(whenLabel, 0, 0);
    grid->addWidget(when, 1, 0);
    grid->addWidget(app, 1, 1);
    grid->addWidget(words, 1, 1);
    grid->addItem(new QSpacerItem(0, theme::S3), 2, 0);
    grid->addWidget(thenLabel, 3, 0);
    grid->addWidget(then, 4, 0);
    grid->addWidget(tag, 4, 1);
    grid->setColumnStretch(1, 1);
    d.body()->addLayout(grid);
    d.addButton(tx("Cancel"));
    QPushButton* ok = d.addButton(adding ? tx("Add the rule") : tx("Save"), true);

    // the rule as the dialog has it now, and whether it can be saved
    auto current = [&]() {
        Rule r;
        r.when = when->currentData().toString();
        r.then = then->currentData().toString();
        r.match = r.when == u"app" ? app->currentData().toString() : words->text().trimmed();
        if (r.when == u"pattern") r.match = words->text();  // its spaces may matter
        r.tag = r.then == u"tag" ? tag->text().simplified().remove(QLatin1Char('#')) : QString();
        return r;
    };
    auto update = [&] {
        const QString w = when->currentData().toString();
        app->setVisible(w == u"app");
        words->setVisible(w != u"app");
        words->setPlaceholderText(w == u"site" ? tx("A website, like docs.google.com") : w == u"words" ? tx("Words, like ORDER-") : tx("A regular expression, like ^[0-9]{6}$"));
        tag->setVisible(then->currentData().toString() == u"tag");
        const Rule r = current();
        QString error;
        if (w == u"pattern" && !words->text().isEmpty() && !QRegularExpression(words->text()).isValid())
            error = tx("Keepsake can't read this pattern: %1").arg(QRegularExpression(words->text()).errorString());
        else if (w == u"pattern" && rules::slowPattern(words->text()))
            error = tx("Keepsake can't use this pattern: a repeat inside a repeat, like (a+)+, can take minutes on some text.");
        else if (w == u"site" && !words->text().trimmed().isEmpty() && !rules::valid(r) && r.then != u"tag")
            error = tx("That isn't the name of a website.");
        d.setError(error);
        ok->setEnabled(rules::valid(r));
    };
    connect(when, &QComboBox::currentIndexChanged, &d, [&] {
        update();
        (when->currentData().toString() == u"app" ? static_cast<QWidget*>(app) : words)->setFocus();
    });
    connect(then, &QComboBox::currentIndexChanged, &d, [&] {
        update();
        if (tag->isVisible()) tag->setFocus();
    });
    connect(words, &QLineEdit::textChanged, &d, [&] { update(); });
    connect(tag, &QLineEdit::textChanged, &d, [&] { update(); });
    connect(app, &QComboBox::activated, &d, [&](int i) {
        if (!app->itemData(i).toString().isEmpty()) {
            update();
            return;
        }
        const QString f = QFileDialog::getOpenFileName(&d, tx("Choose an app"), QDir::fromNativeSeparators(qEnvironmentVariable("ProgramFiles")), tx("Apps (*.exe)"));
        if (f.isEmpty()) {
            app->setCurrentIndex(0);
        } else {
            const QString exe = QFileInfo(f).fileName();
            int at = app->findData(exe, Qt::UserRole, Qt::MatchFixedString);
            if (at < 0) {
                app->insertItem(0, exe, exe);
                at = 0;
            }
            app->setCurrentIndex(at);
        }
        update();
    });
    update();
    if (d.exec() != QDialog::Accepted) return;
    const Rule r = current();
    if (!rules::valid(r)) return;
    if (adding) settings().copyRules << r;
    else settings().copyRules[index] = r;
    saveAndApply();
    refreshRules();
    emit message(adding ? tx("Rule added. It's used for what you copy from now on.") : tx("Rule saved"), "check");
}

void SettingsPage::refreshPinKeys() {
    if (!pinKeysBox_) return;
    QList<quint64> ids;
    for (quint64 id : pinkeys::all())
        if (const EntryPtr e = history_->find(id); e && e->kept()) ids << id;
    if (ids == pinKeysShown_ && !pinKeysBox_->layout()->isEmpty()) {
        for (KeyField* f : pinKeysBox_->findChildren<KeyField*>()) f->setKeys(pinkeys::of(f->property("item").toULongLong()));
        return;
    }
    pinKeysShown_ = ids;
    while (QLayoutItem* old = pinKeysBox_->layout()->takeAt(0)) {
        delete old->widget();
        delete old;
    }
    auto* card = new Card;
    auto* cv = new QVBoxLayout(card);
    cv->setContentsMargins(theme::S4, theme::S1, theme::S4, theme::S1);
    cv->setSpacing(0);
    pinKeysBox_->layout()->addWidget(card);
    if (ids.isEmpty()) {
        cv->addWidget(makeRow(tx("No pinned item has a key yet"),
                              tx("A pinned item can have a key of its own, which pastes it in any app. Right-click it in the list, then choose "
                                 "Give it a key."),
                              nullptr));
        return;
    }
    for (int i = 0; i < ids.size(); ++i) {
        const quint64 id = ids[i];
        const EntryPtr e = history_->find(id);
        if (i) cv->addWidget(hline());
        auto* w = new QWidget;
        auto* h = new QHBoxLayout(w);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(theme::S1);
        auto* field = new KeyField(pinkeys::of(id));
        field->setProperty("item", id);
        const QString what = e->sensitive() ? tx("Hidden: looks like %1").arg(e->why) : e->kind == Kind::Picture ? tx("Picture") : e->line().left(80);
        field->setAccessibleName(tx("Key for %1").arg(what));
        auto* remove = theme::iconButton("close", tx("Remove its key"), 14);
        remove->setAccessibleName(tx("Remove the key for %1").arg(what));
        h->addWidget(field);
        h->addWidget(remove);
        connect(field, &KeyField::listening, this, [this](bool on) { host_->pauseHotkeys(on); });
        connect(field, &KeyField::picked, this, [this, id](const QKeySequence& k) {
            if (const QString why = pinkeys::problem(id, k); !why.isEmpty()) {
                emit message(why, "warning");
            } else if (!pinkeys::set(host_, id, k)) {
                emit message(tx("%1 is taken by Windows or another app. Choose another one.").arg(keymap::text(k)), "warning");
            } else {
                emit message(k.isEmpty() ? tx("The pinned item has no key now") : tx("%1 pastes the pinned item now").arg(keymap::text(k)), "keyboard");
                emit changed();
            }
            QTimer::singleShot(0, this, [this] { refreshPinKeys(); });
        });
        connect(remove, &QToolButton::clicked, this, [this, id] {
            pinkeys::set(host_, id, {});
            emit message(tx("The pinned item has no key now"), "keyboard");
            emit changed();
            QTimer::singleShot(0, this, [this] { refreshPinKeys(); });
        });
        cv->addWidget(makeRow(QFontMetrics(theme::font(theme::Type::Body)).elidedText(what.simplified(), Qt::ElideRight, 320), {}, w));
    }
}

void SettingsPage::refresh() {
    refreshPinKeys();
    const bool ready = history_->state() == History::State::Ready;
    const bool pw = history_->hasPassword();
    if (privacySub_)
        privacySub_->setText(pw ? tx("Your history is encrypted twice, with AES-256 and then ChaCha20, under keys that open only with your password, and only "
                                     "on your Windows account. Nothing you copy ever leaves this PC.")
                                : tx("Your history is encrypted twice, with AES-256 and then ChaCha20, under keys only your Windows account can open. Nothing you "
                                     "copy ever leaves this PC."));
    if (passwordText_)
        passwordText_->setText(pw ? tx("Keepsake asks for it when it starts and after it locks. Nobody can recover it: if it's forgotten, you can only start "
                                       "a new history, so keep it somewhere safe.")
                                  : tx("Ask for a password to see the history. Without it, nobody can read the history, not even someone using your Windows account."));
    if (setPw_) {
        setPw_->setVisible(!pw);
        changePw_->setVisible(pw);
        removePw_->setVisible(pw);
        for (auto* p : {setPw_, changePw_, removePw_}) p->setEnabled(ready && !working_);
        lockAfter_->setEnabled(pw);
        lockWithWindows_->setEnabled(pw);
        eraseAfterTries_->setEnabled(pw);
    }
    if (hello_) {
        const bool on = !settings().helloKey.isEmpty();
        const QSignalBlocker block(hello_);
        hello_->setChecked(on);
        // on can always be turned off, even when Windows Hello went away meanwhile
        hello_->setEnabled(!working_ && ready && (on || (pw && helloAvailable_)));
        helloText_->setText(!pw                ? tx("Your face, fingerprint or PIN opens Keepsake. Set a password first: Windows Hello opens what the password locks.")
                            : !helloAvailable_ && !on ? tx("Windows Hello isn't set up for your account. Set it up in Windows Settings › Accounts › Sign-in options.")
                                                     : tx("Your face, fingerprint or PIN opens Keepsake instead of the password. The password still works, and "
                                                          "your history stays encrypted with it."));
    }
    refreshSealed();
    auto appNames = [](const QStringList& apps, const QString& none) {
        QStringList names;
        for (const QString& a : apps) names << QFileInfo(a).completeBaseName();
        return apps.isEmpty() ? none : apps.size() <= 3 ? names.join(", ") : tx("%1 and %2 more").arg(names.mid(0, 3).join(", ")).arg(apps.size() - 3);
    };
    if (appsText_) appsText_->setText(appNames(settings().ignoredApps, tx("None. Add the apps whose copies should never be kept.")));
    if (plainText_)
        plainText_->setText(appNames(settings().plainApps, tx("None. Apps on this list always get plain text, without fonts or colours.")));
    refreshKeys();
}

void SettingsPage::refreshSealed() {
    if (!sealedBox_) return;
    const QStringList files = history_->sealed();
    if (files == sealedShown_) return;
    sealedShown_ = files;
    QLayout* l = sealedBox_->layout();
    while (QLayoutItem* it = l->takeAt(0)) {
        delete it->widget();
        delete it;
    }
    sealedBox_->setVisible(!files.isEmpty());
    if (files.isEmpty()) return;
    l->addWidget(theme::label(tx("Locked with an old password"), theme::Type::Strong));
    auto* card = new Card;
    auto* cv = new QVBoxLayout(card);
    cv->setContentsMargins(theme::S4, theme::S1, theme::S4, theme::S1);
    cv->setSpacing(0);
    const QLocale loc = i18n::locale();
    for (const QString& f : files) {
        if (f != files.first()) cv->addWidget(hline());
        const QFileInfo info(f);
        auto* buttons = new QWidget;
        auto* bh = new QHBoxLayout(buttons);
        bh->setContentsMargins(0, 0, 0, 0);
        bh->setSpacing(theme::S2);
        auto* open = new QPushButton(theme::icon("unlock"), tx("Open…"));
        auto* erase = new QPushButton(theme::icon("delete", theme::Tint::Bad), tx("Erase…"));
        bh->addWidget(open);
        bh->addWidget(erase);
        const QString title = tx("History of %1").arg(loc.toString(info.lastModified(), tx("d MMMM yyyy, HH:mm")));
        cv->addWidget(makeRow(title, tx("It opens only with the password it had. Its items come back into your history, with their dates and times."), buttons));
        buttons->setAccessibleName(title);
        connect(open, &QPushButton::clicked, this, [this, f] { emit openSealedRequested(f); });
        connect(erase, &QPushButton::clicked, this, [this, f, title] {
            if (!confirm(this, tx("Erase the old history?"),
                         tx("%1 is overwritten and deleted from this PC. Nobody can ever read it again, not even with its password.").arg(title), tx("Erase")))
                return;
            vault::erase(f);
            refreshSealed();
            emit message(tx("The old history was erased for good."), "delete");
        });
    }
    l->addWidget(card);
}

void SettingsPage::choosePassword() {
    const QString pw = newPassword(this, tx("Set a password"),
                                   tx("Keepsake asks for it when it starts and after it locks. Nobody can read the history without it, and it can't be recovered: "
                                      "keep it somewhere safe."),
                                   tx("Set password"));
    if (pw.isEmpty()) return;
    working_ = true;
    refresh();
    QPointer<SettingsPage> self(this);
    history_->setPassword(pw, [self](bool ok) {
        if (!self) return;
        self->working_ = false;
        self->refresh();
        emit self->changed();
        emit self->message(ok ? tx("Password set. The history is encrypted with it now.") : tx("The password couldn't be set. Is the disk full?"), ok ? "lock" : "error");
    });
}

void SettingsPage::verify(const QString& title, const std::function<void(const QString&)>& then, const QString& error) {
    const QString pw = askPassword(this, title, tx("Enter the password you use now."), error);
    if (pw.isEmpty()) return;
    working_ = true;
    refresh();
    QPointer<SettingsPage> self(this);
    history_->checkPassword(pw, this, [self, title, then, pw](bool ok) {
        if (!self) return;
        self->working_ = false;
        self->refresh();
        if (ok) then(pw);
        else self->verify(title, then, tx("That isn't the password."));
    });
}

void SettingsPage::changePassword() {
    verify(tx("Change the password"), [this](const QString&) {
        const QString pw = newPassword(this, tx("Choose a new password"), tx("The history is encrypted again with the new one, with a new key."), tx("Change password"));
        if (pw.isEmpty()) return;
        working_ = true;
        refresh();
        QPointer<SettingsPage> self(this);
        history_->setPassword(pw, [self](bool ok) {
            if (!self) return;
            self->working_ = false;
            self->refresh();
            emit self->changed();
            const bool hello = ok && !settings().helloKey.isEmpty();
            if (hello) forgetHello();
            emit self->message(ok ? (hello ? tx("Password changed. Turn on Windows Hello again in Privacy and security to use it with the new one.") : tx("Password changed"))
                                  : tx("The password couldn't be changed. Is the disk full?"),
                               ok ? "lock" : "error");
        });
    });
}

void SettingsPage::removePassword() {
    if (portable()) {
        emit message(tx("A portable Keepsake keeps its password: only the password goes with it from PC to PC."), "lock");
        return;
    }
    verify(tx("Remove the password"), [this](const QString&) {
        if (!confirm(this, tx("Remove the password?"),
                     tx("The history stays encrypted, and only your Windows account can open it, without a password. Keepsake can't lock any more."),
                     tx("Remove password")))
            return;
        working_ = true;
        refresh();
        QPointer<SettingsPage> self(this);
        history_->setPassword({}, [self](bool ok) {
            if (!self) return;
            self->working_ = false;
            self->refresh();
            emit self->changed();
            if (ok) forgetHello();
            emit self->message(ok ? tx("Password removed") : tx("The password couldn't be removed. Is the disk full?"), ok ? "unlock" : "error");
        });
    });
}

// Windows Hello keeps the password's key, locked with its signature: only the face, finger or PIN that Windows Hello
// knows makes that signature again (crypto::sealWithSignature)
void SettingsPage::setHello(bool on) {
    if (!on) {
        forgetHello();
        refresh();
        emit message(tx("Windows Hello no longer opens Keepsake"), "fingerprint");
        return;
    }
    working_ = true;
    refresh();
    QPointer<SettingsPage> self(this);
    auto done = [self](const QString& text, const QString& icon) {
        if (!self) return;
        self->working_ = false;
        self->refresh();
        if (!text.isEmpty()) emit self->message(text, icon);
    };
    history_->passwordKey(this, [self, done](const QByteArray& key) {
        if (!self) return;
        if (key.isEmpty()) {
            done(tx("Windows Hello can be turned on only while the history is open with a password."), "warning");
            return;
        }
        const QByteArray challenge = crypto::random(32);
        hello::sign(challenge, true, self, [done, key = QByteArray(key), challenge](hello::Result r, const QByteArray& signature) mutable {
            if (r == hello::Result::Ok) {
                settings().helloKey = crypto::sealWithSignature(signature, challenge, key);
                settings().helloChallenge = challenge;
                settings().save();
                done(tx("Windows Hello opens Keepsake now"), "fingerprint");
            } else if (r == hello::Result::Canceled) {
                done({}, {});
            } else {
                hello::forget();
                done(r == hello::Result::Unavailable ? tx("Windows Hello isn't set up for your account. Set it up in Windows Settings › Accounts › Sign-in options.")
                                                     : tx("Windows Hello couldn't be turned on. Try again."),
                     "warning");
            }
            crypto::wipe(key);
        });
    });
}

void SettingsPage::forgetHello() {
    Settings& s = settings();
    if (s.helloKey.isEmpty() && s.helloChallenge.isEmpty()) return;
    crypto::wipe(s.helloKey);
    crypto::wipe(s.helloChallenge);
    s.save();
    hello::forget();
}

void SettingsPage::setUpdateText(const QString& text) {
    if (!updateText_) return;
    const qint64 last = settings().lastUpdateCheck;
    updateText_->setText(!text.isEmpty() ? text
                         : last         ? tx("You have version %1. Last looked for a new one %2.")
                                      .arg(EGCLIP_VERSION, QLocale().toString(QDateTime::fromMSecsSinceEpoch(last), QLocale::ShortFormat))
                                        : tx("You have version %1.").arg(EGCLIP_VERSION));
}

void SettingsPage::setUpdateOffer(const QString& version) {
    offered_ = version;
    if (!checkNow_) return;
    checkNow_->setText(version.isEmpty() ? tx("Check now") : tx("Install %1…").arg(version));
    checkNow_->setIcon(theme::icon(version.isEmpty() ? "refresh" : "download", version.isEmpty() ? theme::Tint::Auto : theme::Tint::OnAccent));
    checkNow_->setProperty("accent", !version.isEmpty());
    checkNow_->style()->unpolish(checkNow_);
    checkNow_->style()->polish(checkNow_);
}

bool SettingsPage::chooseApps(QStringList* target, const QString& title, const QString& text, const QStringList& usualOnes) {
    Dialog d(this, title, text);
    auto* list = new QListWidget;
    list->setMinimumHeight(220);
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setAccessibleName(title);
    for (const QString& a : std::as_const(*target)) list->addItem(a);
    d.body()->addWidget(list);
    auto* row = new QHBoxLayout;
    auto* add = new QPushButton(theme::icon("add"), tx("Add an app…"));
    auto* remove = new QPushButton(theme::icon("delete"), tx("Remove"));
    auto* usual = new QPushButton(tx("The usual ones"));
    usual->setProperty("kind", "link");
    usual->setVisible(!usualOnes.isEmpty());
    row->addWidget(add);
    row->addWidget(remove);
    row->addStretch(1);
    row->addWidget(usual);
    d.body()->addLayout(row);
    auto has = [list](const QString& exe) {
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->text().compare(exe, Qt::CaseInsensitive) == 0) return true;
        return false;
    };
    // the apps things were copied from, to pick from; or any app on the disk
    connect(add, &QPushButton::clicked, &d, [this, &d, add, list, has] {
        auto browse = [&d, list, has] {
            const QStringList files =
                QFileDialog::getOpenFileNames(&d, tx("Choose apps"), QDir::fromNativeSeparators(qEnvironmentVariable("ProgramFiles")), tx("Apps (*.exe)"));
            for (const QString& f : files) {
                const QString exe = QFileInfo(f).fileName();
                if (!has(exe)) list->addItem(exe);
            }
        };
        QHash<QString, QString> seen;  // exe → name
        QStringList order;
        for (const EntryPtr& e : history_->items()) {
            if (e->sourceExe.isEmpty() || has(e->sourceExe) || seen.contains(e->sourceExe.toLower())) continue;
            if (e->sourceExe.compare(QLatin1String("Keepsake.exe"), Qt::CaseInsensitive) == 0) continue;
            seen.insert(e->sourceExe.toLower(), e->source.isEmpty() ? QFileInfo(e->sourceExe).completeBaseName() : e->source);
            order << e->sourceExe;
            if (order.size() >= 12) break;
        }
        if (order.isEmpty()) {
            browse();
            return;
        }
        QMenu m(&d);
        for (const QString& exe : std::as_const(order))
            m.addAction(QStringLiteral("%1  (%2)").arg(seen.value(exe.toLower()), exe), &d, [list, exe] { list->addItem(exe); });
        m.addSeparator();
        m.addAction(theme::icon("folder_open"), tx("Another app…"), &d, browse);
        m.exec(add->mapToGlobal(QPoint(0, add->height() + 2)));
    });
    connect(remove, &QPushButton::clicked, &d, [list] { qDeleteAll(list->selectedItems()); });
    connect(usual, &QPushButton::clicked, &d, [list, has, usualOnes] {
        for (const QString& a : usualOnes)
            if (!has(a)) list->addItem(a);
    });
    remove->setEnabled(false);
    connect(list, &QListWidget::itemSelectionChanged, &d, [list, remove] { remove->setEnabled(!list->selectedItems().isEmpty()); });
    d.addButton(tx("Cancel"));
    d.addButton(tx("Done"), true);
    if (d.exec() != QDialog::Accepted) return false;
    QStringList apps;
    for (int i = 0; i < list->count(); ++i) apps << list->item(i)->text();
    *target = apps;
    return true;
}

// ---------------------------------------------------------------- the languages text is read in
namespace {
bool sameLanguage(const QString& a, const QString& b) {
    const QLocale x(a), y(b);
    return x.language() == y.language() && x.script() == y.script() && x.territory() == y.territory();
}

// "Japanese · 日本語"; with the country or script when the list has the language more than once ("English (United
// Kingdom)", "Serbian (Cyrillic)")
QString languageName(const QString& tag, const QStringList& among, bool native) {
    const QLocale l(tag);
    QString name = QLocale::languageToString(l.language());
    int same = 0;
    for (const QString& t : among) same += QLocale(t).language() == l.language();
    if (same > 1) {
        const bool byScript = l.language() == QLocale::Serbian;
        name += QStringLiteral(" (%1)").arg(byScript ? QLocale::scriptToString(l.script()) : QLocale::territoryToString(l.territory()));
    }
    const QString own = l.nativeLanguageName();
    if (native && !own.isEmpty() && own.compare(QLocale::languageToString(l.language()), Qt::CaseInsensitive) != 0) name += QStringLiteral(" · ") + own;
    return name;
}
}  // namespace

void SettingsPage::refreshLanguages() {
    QPointer<SettingsPage> self(this);
    ocr::languages(this, [self](const QStringList& tags) {
        if (!self) return;
        self->languages_ = tags;
        if (!self->languagesText_ || self->adding_) return;
        QStringList names;
        for (const QString& t : tags) names << languageName(t, tags, false);
        self->languagesText_->setText(names.isEmpty() ? tx("None yet: text on the screen can't be read until Windows has a language for it.")
                                                      : tx("%1. Text in other languages comes out wrong until Windows has them too.")
                                                            .arg(i18n::locale().createSeparatedList(names)));
    });
}

void SettingsPage::chooseLanguages() {
    Dialog d(this, tx("Add languages to read"),
             tx("Windows reads text on the screen only in the languages it has. It downloads these after asking for an administrator's permission."));
    const QStringList offered = ocr::offered();
    QList<QPair<QString, QString>> items;  // name, tag
    for (const QString& tag : offered) {
        bool have = false;
        for (const QString& t : std::as_const(languages_)) have = have || sameLanguage(t, tag);
        if (!have) items.append({languageName(tag, offered, true), tag});
    }
    std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.first.localeAwareCompare(b.first) < 0; });
    auto* list = new QListWidget;
    list->setMinimumHeight(280);
    list->setAccessibleName(tx("Languages"));
    for (const auto& [name, tag] : std::as_const(items)) {
        auto* it = new QListWidgetItem(name, list);
        it->setData(Qt::UserRole, tag);
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Unchecked);
    }
    d.body()->addWidget(list);
    d.addButton(tx("Cancel"));
    QPushButton* add = d.addButton(tx("Add"), true);
    add->setEnabled(false);
    auto checked = [list] {
        QList<QListWidgetItem*> r;
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->checkState() == Qt::Checked) r << list->item(i);
        return r;
    };
    connect(list, &QListWidget::itemChanged, &d, [add, checked] { add->setEnabled(!checked().isEmpty()); });
    // Enter or a double click on a row ticks it, like a click on its box
    connect(list, &QListWidget::itemActivated, &d, [](QListWidgetItem* it) { it->setCheckState(it->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked); });
    if (d.exec() != QDialog::Accepted) return;
    QStringList tags, names;
    for (QListWidgetItem* it : checked()) {
        tags << it->data(Qt::UserRole).toString();
        names << languageName(tags.last(), offered, false);
    }
    if (tags.isEmpty()) return;
    const QString which = i18n::locale().createSeparatedList(names);
    adding_ = true;
    addLanguage_->setEnabled(false);
    languagesText_->setText(tx("Adding %1… Windows asks for permission, then downloads it. This can take a few minutes.").arg(which));
    QPointer<SettingsPage> self(this);
    ocr::add(tags, this, [self, which](ocr::Added r) {
        if (!self) return;
        self->adding_ = false;
        self->addLanguage_->setEnabled(true);
        self->refreshLanguages();
        switch (r) {
        case ocr::Added::Yes: emit self->message(tx("Keepsake reads %1 now").arg(which), "check"); break;
        case ocr::Added::Declined: break;
        case ocr::Added::NotOffered: emit self->message(tx("Windows doesn't offer all of them on this PC. The others were added."), "warning"); break;
        case ocr::Added::Failed:
            emit self->message(tx("Windows couldn't add them. Check the internet connection and try again, or add the language in Windows Settings."), "warning");
            break;
        }
    });
}

// ---------------------------------------------------------------- appearance
QWidget* SettingsPage::appearance() {
    auto* page = new QWidget;
    PageBuilder b(page);
    b.title(tx("Appearance"), tx("How Keepsake looks. Changes show at once."));
    b.card();
    {
        QList<Item> langs = {{tx("As Windows"), QString()}};
        for (const i18n::Language& l : i18n::languages()) langs.append({l.name, l.id});
        auto* language = combo(langs, settings().language, tx("Language"));
        // its width isn't measured from its names: "日本語" and "简体中文" make Qt look through every font Windows has for
        // their letters, a quarter of a second at each start. The list measures them when it's opened
        language->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        language->setMinimumContentsLength(18);
        connect(language, &QComboBox::activated, this, [this, language](int i) {
            const QString id = language->itemData(i).toString();
            if (id == settings().language) return;
            settings().language = id;
            saveAndApply();
            emit message(tx("Keepsake speaks the new language the next time it starts."), "info");
            if (confirm(window(), tx("Start Keepsake again?"), tx("Keepsake speaks the new language when it starts again. What you copy meanwhile is kept."),
                        tx("Start again")))
                emit restartRequested();
        });
        b.row(tx("Language"), tx("The words of Keepsake itself. Translations other than English were drafted with care, and may still have mistakes."),
              language);
    }
    auto* themes = new Segmented;
    for (const theme::ThemeInfo& i : theme::themes()) themes->addOption(tx(i.name), i.id);
    themes->setCurrent(settings().theme);
    connect(themes, &Segmented::picked, this, [this](const QString& id) {
        settings().theme = id;
        motion::restyle([id] { theme::set(id, settings().accent); });
        saveAndApply();
    });
    b.row(tx("Theme"), QString(), themes);

    auto* dots = new QWidget;
    auto* dh = new QHBoxLayout(dots);
    dh->setContentsMargins(0, 0, 0, 0);
    dh->setSpacing(2);
    for (const theme::AccentInfo& a : theme::accents()) {
        auto* d = new AccentDot(a.id, tx(a.name), a.color);
        d->setChecked(a.id == settings().accent);
        connect(d, &QAbstractButton::clicked, this, [this, id = a.id] {
            settings().accent = id;
            theme::set(settings().theme, id);
            saveAndApply();
        });
        dh->addWidget(d);
    }
    dots->setAccessibleName(tx("Accent colour"));
    b.row(tx("Accent colour"), tx("For the chosen item, switches and the main button."), dots);

    auto* top = new ToggleSwitch;
    top->setChecked(settings().onTop);
    connect(top, &ToggleSwitch::toggled, this, [this](bool on) {
        settings().onTop = on;
        saveAndApply();
    });
    b.row(tx("Keep on top"), tx("The window stays in front of other apps."), top);

    b.heading(tx("Easier to see and use"));
    b.card();
    auto* contrast = combo({{tx("As Windows"), "auto"}, {tx("On"), "on"}, {tx("Off"), "off"}}, access::opt().contrast, tx("High contrast"));
    connect(contrast, &QComboBox::activated, this, [this, contrast](int i) {
        access::opt().contrast = contrast->itemData(i).toString();
        motion::restyle([] { access::apply(); });
        saveAndApply();
    });
    b.row(tx("High contrast"), tx("Strong colours and clear edges, easy to tell apart."), contrast);
    auto accessRow = [this, &b](const QString& title, const QString& text, bool now, const std::function<void(bool)>& set) {
        auto* s = new ToggleSwitch;
        s->setChecked(now);
        connect(s, &ToggleSwitch::toggled, this, [this, set](bool on) {
            set(on);
            access::apply();
            saveAndApply();
        });
        b.row(title, text, s);
    };
    accessRow(tx("Less motion"), tx("Things appear and go without moving. Windows' own setting counts as well."), access::opt().reduceMotion, [](bool on) {
        access::opt().reduceMotion = on;
        motion::refresh();
    });
    accessRow(tx("Strong keyboard focus"), tx("A thick frame shows what the keyboard is on."), access::opt().strongFocus, [](bool on) { access::opt().strongFocus = on; });
    accessRow(tx("Messages stay longer"), tx("The short messages at the bottom stay twice as long."), access::opt().messages > 1,
              [](bool on) { access::opt().messages = on ? 2 : 1; });
    b.end();
    return page;
}

// ---------------------------------------------------------------- about
QWidget* SettingsPage::about() {
    auto* page = new QWidget;
    PageBuilder b(page);
    auto* head = new QWidget;
    auto* hh = new QHBoxLayout(head);
    hh->setContentsMargins(0, 0, 0, theme::S2);
    hh->setSpacing(theme::S4);
    auto* icon = new QLabel;
    icon->setPixmap(QApplication::windowIcon().pixmap(QSize(56, 56), devicePixelRatioF()));
    icon->setFixedSize(56, 56);
    hh->addWidget(icon);
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    words->addStretch(1);
    words->addWidget(theme::label("Keepsake", theme::Type::Title));
    words->addWidget(theme::label(tx("Version %1").arg(EGCLIP_VERSION), theme::Type::Body, "dim"));
    words->addStretch(1);
    hh->addLayout(words, 1);
    b.add(head);
    auto* line = theme::label(update::enabled() ? tx("Keeps everything you copy on this PC, encrypted twice, with AES-256 and ChaCha20. Nothing you copy ever "
                                                     "leaves this PC. The only thing Keepsake asks the internet is whether there's a new version, if you let it.")
                                                : tx("Keeps everything you copy on this PC, encrypted twice, with AES-256 and ChaCha20. Nothing is ever sent "
                                                     "anywhere: Keepsake doesn't use the internet."),
                              theme::Type::Body, "dim");
    line->setWordWrap(true);
    b.add(line);
    if (update::enabled()) {
        b.card();
        auto* auto_ = new ToggleSwitch;
        auto_->setChecked(settings().checkUpdates);
        connect(auto_, &ToggleSwitch::toggled, this, [this](bool on) {
            settings().checkUpdates = on;
            saveAndApply();
        });
        b.row(tx("Look for new versions"),
              tx("Once a day, Keepsake asks for the number of the newest version, and nothing else. A new version is installed only when you say so, and "
                 "only if it's signed by Keepsake's maker."),
              auto_);
        checkNow_ = new QPushButton(theme::icon("refresh"), tx("Check now"));
        connect(checkNow_, &QPushButton::clicked, this, [this] { offered_.isEmpty() ? emit checkRequested() : emit installRequested(); });
        b.row(tx("Updates"), QStringLiteral(" "), checkNow_, &updateText_);
        setUpdateText({});
    }
    b.card();
    auto* news = new QPushButton(tx("Show"));
    connect(news, &QPushButton::clicked, this, &SettingsPage::whatsNewRequested);
    b.row(tx("What's new"), tx("Everything new in this version, and what it does."), news);
    auto* open = new QPushButton(theme::icon("folder_open"), tx("Open folder"));
    connect(open, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl::fromLocalFile(dataDir())); });
    QLabel* where = nullptr;
    b.row(tx("Where your history is"), QDir::toNativeSeparators(dataDir()), open, &where);
    if (where) where->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (crash::canReport()) {
        auto* report = new QPushButton(theme::icon("feedback"), tx("Report a problem…"));
        connect(report, &QPushButton::clicked, this, &SettingsPage::reportRequested);
        b.row(tx("Something wrong?"), tx("Opens the page where problems are reported, with Keepsake's version filled in. Nothing is sent until you send it there."),
              report);
    } else {
        auto* reports = new QPushButton(theme::icon("folder_open"), tx("Open folder"));
        connect(reports, &QPushButton::clicked, this, [] {
            QDir().mkpath(crash::folder());
            QDesktopServices::openUrl(QUrl::fromLocalFile(crash::folder()));
        });
        b.row(tx("Crash reports"), tx("If Keepsake ever stops, it keeps a short report of where it was, with nothing you copied in it."), reports);
    }
    auto* licence = new QPushButton(tx("Licence"));
    connect(licence, &QPushButton::clicked, this, [] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QCoreApplication::applicationDirPath() + "/LICENSE.txt"));
    });
    b.row(tx("Keepsake's licence"),
          tx("Keepsake is free software: you may use, change and share it under the GNU General Public License v3.0. It comes "
             "without any warranty."),
          licence);
    auto* licences = new QPushButton(tx("Licences"));
    connect(licences, &QPushButton::clicked, this, [] {
        const QString file = QCoreApplication::applicationDirPath() + "/THIRD-PARTY.txt";
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo::exists(file) ? file : QCoreApplication::applicationDirPath() + "/licenses"));
    });
    b.row(tx("Made with"), tx("The EG Tessel typeface, under the SIL Open Font License 1.1, and Qt 6, under the GNU LGPL 3."), licences);
    b.end();
    return page;
}

// ---------------------------------------------------------------- backups
QWidget* SettingsPage::backups() {
    auto* page = new QWidget;
    PageBuilder b(page);
    b.title(tx("Backups"), tx("A copy of your history in a folder you choose, such as OneDrive or a USB drive. It's locked with a password of its own, "
                              "so it opens on any PC, and only with that password."));
    b.card();
    backupOn_ = new ToggleSwitch;
    backupOn_->setChecked(settings().backup);
    connect(backupOn_, &ToggleSwitch::toggled, this, [this](bool on) {
        if (on == settings().backup) return;
        if (!on) {
            settings().backup = false;
            saveAndApply();
            refreshBackups();
            return;
        }
        // the first time, or the folder or the key went missing: both are asked for
        if (settings().backupFolder.isEmpty() || !QDir(settings().backupFolder).exists() || !backup::openKey(settings().backupKey).valid()) {
            setUpBackups();
            return;
        }
        settings().backup = true;
        saveAndApply();
        refreshBackups();
        emit backupRequested();
    });
    b.row(tx("Back up automatically"), QStringLiteral(" "), backupOn_, &backupText_);

    backupFolder_ = new QPushButton(theme::icon("folder_open"), tx("Change…"));
    connect(backupFolder_, &QPushButton::clicked, this, [this] {
        const QString folder = QFileDialog::getExistingDirectory(window(), tx("Where should backups go?"), settings().backupFolder);
        if (folder.isEmpty()) return;
        settings().backupFolder = QDir::toNativeSeparators(folder);
        saveAndApply();
        refreshBackups();
    });
    b.row(tx("Folder"), QStringLiteral(" "), backupFolder_, &backupFolderText_);

    backupEvery_ = combo({{tx("Every day"), 1}, {tx("Every week"), 7}}, settings().backupDays, tx("How often"));
    connect(backupEvery_, &QComboBox::activated, this, [this](int i) {
        settings().backupDays = backupEvery_->itemData(i).toInt();
        saveAndApply();
        refreshBackups();
    });
    b.row(tx("How often"), tx("While Keepsake runs: a day it's off is made up for when it starts."), backupEvery_);

    backupKeep_ = combo({{tx("The newest 5"), 5}, {tx("The newest 10"), 10}, {tx("The newest 30"), 30}, {tx("The newest 100"), 100}}, settings().backupKeep,
                        tx("Backups kept"));
    connect(backupKeep_, &QComboBox::activated, this, [this](int i) {
        settings().backupKeep = backupKeep_->itemData(i).toInt();
        saveAndApply();
        refreshBackups();
    });
    b.row(tx("Backups kept"), tx("Older ones are deleted from the folder. Only Keepsake's own backups are ever deleted there."), backupKeep_);

    backupPassword_ = new QPushButton(tx("Change…"));
    connect(backupPassword_, &QPushButton::clicked, this, &SettingsPage::changeBackupPassword);
    b.row(tx("Backup password"),
          tx("A backup opens only with it, on this PC or another. Keepsake can't find it out for you: keep it somewhere safe. Backups made before a "
             "change keep the password they were made with."),
          backupPassword_);

    b.card();
    backupNow_ = new QPushButton(theme::icon("cloud"), tx("Back up now"));
    connect(backupNow_, &QPushButton::clicked, this, &SettingsPage::backupRequested);
    b.row(tx("Last backup"), QStringLiteral(" "), backupNow_, &backupLastText_);
    auto* restore = new QPushButton(theme::icon("import"), tx("Restore from a backup…"));
    connect(restore, &QPushButton::clicked, this, &SettingsPage::restoreRequested);
    b.row(tx("Restore"), tx("Brings back what's in a backup, with its dates, pins and tags. What you have now stays: nothing is replaced."), restore);
    b.end();
    refreshBackups();
    return page;
}

void SettingsPage::refreshBackups() {
    if (!backupOn_) return;
    const Settings& s = settings();
    const bool on = s.backup;
    backupOn_->blockSignals(true);
    backupOn_->setChecked(on);
    backupOn_->blockSignals(false);
    const QString folder = QDir::toNativeSeparators(s.backupFolder);
    if (!on) backupText_->setText(tx("Off. Nothing is copied anywhere."));
    else
        backupText_->setText((s.backupDays == 7 ? tx("Every week, to %1. The newest %2 are kept.") : tx("Every day, to %1. The newest %2 are kept."))
                                 .arg(folder)
                                 .arg(s.backupKeep));
    backupFolderText_->setText(folder.isEmpty() ? tx("None chosen yet.") : folder);
    const bool set = !s.backupFolder.isEmpty() && backup::openKey(s.backupKey).valid();
    for (QWidget* w : {static_cast<QWidget*>(backupFolder_), static_cast<QWidget*>(backupEvery_), static_cast<QWidget*>(backupKeep_),
                       static_cast<QWidget*>(backupPassword_)})
        w->setEnabled(set && !working_);
    backupNow_->setEnabled(set && !working_ && history_->state() == History::State::Ready);
    if (!backupProblem_.isEmpty()) {
        backupLastText_->setText(tx("The last one didn't work: %1").arg(backupProblem_));
        backupLastText_->setProperty("role", "bad");
    } else {
        backupLastText_->setProperty("role", "dim");
        if (s.lastBackup <= 0) backupLastText_->setText(set ? tx("None yet.") : tx("None yet. Turn backups on above to choose a folder and a password."));
        else {
            const QStringList there = s.backupFolder.isEmpty() ? QStringList() : backup::existing(s.backupFolder);
            backupLastText_->setText(tx("%1. %2 backups are in the folder.").arg(entry::when(s.lastBackup, true)).arg(there.size()));
        }
    }
    backupLastText_->style()->unpolish(backupLastText_);
    backupLastText_->style()->polish(backupLastText_);
}

void SettingsPage::setBackupProblem(const QString& why) {
    backupProblem_ = why;
    refreshBackups();
}

void SettingsPage::setUpBackups() {
    showPage(Backups);
    auto off = [this] {
        settings().backup = false;
        settings().save();
        refreshBackups();
    };
    // OneDrive, if it's here: a backup there is off this PC as well
    QString suggested = settings().backupFolder;
    if (suggested.isEmpty()) suggested = qEnvironmentVariable("OneDrive");
    if (suggested.isEmpty()) suggested = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString folder = QFileDialog::getExistingDirectory(window(), tx("Where should backups go?"), suggested);
    if (folder.isEmpty()) return off();
    if (QDir::cleanPath(folder).startsWith(QDir::cleanPath(dataDir()), Qt::CaseInsensitive)) {
        emit message(tx("That's where the history itself is. Choose another folder, on another drive if you can."), "warning");
        return off();
    }
    const QString pw = newPassword(window(), tx("A password for your backups"),
                                   tx("Backups open only with it, on any PC. It can be the same as Keepsake's own password, or another. It can't be "
                                      "recovered: keep it somewhere safe."),
                                   tx("Turn on backups"));
    if (pw.isEmpty()) return off();
    settings().backupFolder = QDir::toNativeSeparators(folder);
    keepBackupKey(pw, [this, off](bool ok) {
        if (!ok) {
            emit message(tx("The backup password couldn't be kept on this PC."), "error");
            return off();
        }
        settings().backup = true;
        saveAndApply();
        refreshBackups();
        emit backupRequested();
    });
}

void SettingsPage::changeBackupPassword() {
    const QString pw = newPassword(window(), tx("A new backup password"),
                                   tx("Backups from now on open with it. The ones made before keep the password they were made with."), tx("Change password"));
    if (pw.isEmpty()) return;
    keepBackupKey(pw, [this](bool ok) {
        emit message(ok ? tx("Backup password changed. The next backup uses it.") : tx("The backup password couldn't be kept on this PC."), ok ? "lock" : "error");
        if (ok) emit backupRequested();
    });
}

void SettingsPage::keepBackupKey(const QString& password, std::function<void(bool)> done) {
    working_ = true;
    refreshBackups();
    auto key = std::make_shared<vault::PasswordKey>();
    QThread* t = QThread::create([key, password] { *key = vault::makeKey(password); });
    QPointer<SettingsPage> self(this);
    connect(t, &QThread::finished, this, [self, t, key, done] {
        t->deleteLater();
        if (!self) return;
        self->working_ = false;
        const QByteArray kept = backup::protectKey(*key);
        crypto::wipe(key->kek);
        if (!kept.isEmpty()) {
            settings().backupKey = kept;
            settings().save();
        }
        self->refreshBackups();
        done(!kept.isEmpty());
    });
    t->start();
}
