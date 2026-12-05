#include "welcome.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include "i18n.h"
#include "settings.h"
#include "theme.h"
#include "widgets.h"
#include "winsys.h"

namespace {
// what it is and what it does on the left, its control on the right: as a row of Settings
QWidget* row(const QString& icon, const QString& title, const QString& text, QWidget* control, QLabel** textLabel = nullptr) {
    auto* r = new QWidget;
    auto* h = new QHBoxLayout(r);
    h->setContentsMargins(0, 12, 0, 12);
    h->setSpacing(theme::S4);
    auto* pic = new QLabel;
    pic->setPixmap(theme::icon(icon, theme::Tint::Dim).pixmap(QSize(20, 20), r->devicePixelRatioF()));
    pic->setFixedSize(20, 20);
    h->addWidget(pic, 0, Qt::AlignTop);
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    auto* tl = theme::label(title, theme::Type::Strong);
    tl->setWordWrap(true);
    words->addWidget(tl);
    auto* dl = theme::label(text, theme::Type::Caption, "dim");
    dl->setWordWrap(true);
    words->addWidget(dl);
    h->addLayout(words, 1);
    if (control) {
        h->addWidget(control, 0, Qt::AlignVCenter);
        if (control->accessibleName().isEmpty()) control->setAccessibleName(title);
        control->setAccessibleDescription(text);
    }
    if (textLabel) *textLabel = dl;
    return r;
}

QString keys(const QString& sequence) {
    const QKeySequence k(sequence, QKeySequence::PortableText);
    return k.isEmpty() ? tx("none") : winsys::keysText(k);
}
}  // namespace

Welcome::Welcome(QWidget* parent) : QWidget(parent) {
    setObjectName("content");
    setAttribute(Qt::WA_StyledBackground);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    outer->addWidget(scroll);
    auto* page = new QWidget;
    page->setObjectName("content");
    page->setAttribute(Qt::WA_StyledBackground);
    scroll->setWidget(page);
    // in the middle by stretches, not by alignment: an aligned widget gets the height its words need at their widest, and
    // longer words (German, say) then run into each other or are cut; this way the height follows the real width
    auto* around = new QVBoxLayout(page);
    around->setContentsMargins(theme::S6, theme::S6, theme::S6, theme::S6);
    around->addStretch(1);
    auto* middle = new QHBoxLayout;
    middle->setContentsMargins(0, 0, 0, 0);
    around->addLayout(middle);
    around->addStretch(1);
    auto* col = new QWidget;
    col->setMaximumWidth(600);
    middle->addStretch(1);
    middle->addWidget(col, 100);
    middle->addStretch(1);
    auto* v = new QVBoxLayout(col);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(theme::S2);

    auto* head = new QHBoxLayout;
    head->setSpacing(theme::S4);
    auto* icon = new QLabel;
    icon->setPixmap(QApplication::windowIcon().pixmap(QSize(56, 56), devicePixelRatioF()));
    icon->setFixedSize(56, 56);
    head->addWidget(icon, 0, Qt::AlignVCenter);
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    words->addWidget(theme::label(tx("Welcome to Keepsake"), theme::Type::Title));
    auto* sub = theme::label(tx("Everything you copy is kept here, so nothing is lost. It stays on this PC, encrypted, and is never sent anywhere."),
                             theme::Type::Body, "dim");
    sub->setWordWrap(true);
    words->addWidget(sub);
    head->addLayout(words, 1);
    v->addLayout(head);
    v->addSpacing(theme::S3);

    auto* card = new Card;
    auto* cv = new QVBoxLayout(card);
    cv->setContentsMargins(theme::S4, theme::S1, theme::S4, theme::S1);
    cv->setSpacing(0);
    auto add = [cv](QWidget* r) {
        if (cv->count()) cv->addWidget(hline());
        cv->addWidget(r);
    };
    add(row("keyboard", tx("Open it from any app"), {}, nullptr, &openKeys_));
    add(row("queue", tx("A small list where you type"), {}, nullptr, &quickKeys_));
    // only once it's known that Windows has something to bring in
    windows_ = new QWidget;
    auto* wv = new QVBoxLayout(windows_);
    wv->setContentsMargins(0, 0, 0, 0);
    wv->setSpacing(0);
    wv->addWidget(hline());
    bringIn_ = new QPushButton(tx("Bring in"));
    connect(bringIn_, &QPushButton::clicked, this, [this] {
        bringIn_->setEnabled(false);
        emit windowsHistoryRequested();
    });
    wv->addWidget(row("history", tx("Bring in what Windows kept"), {}, bringIn_, &windowsText_));
    windows_->hide();
    cv->addWidget(windows_);
    if (!portable()) {
        startWithWindows_ = new ToggleSwitch;
        startWithWindows_->setChecked(winsys::startsWithWindows());
        connect(startWithWindows_, &ToggleSwitch::toggled, this, [](bool on) {
            settings().startWithWindows = on;
            winsys::setStartWithWindows(on);
            settings().save();
        });
        add(row("power", tx("Start with Windows"), tx("Keepsake starts quietly when you sign in, so nothing you copy is missed."), startWithWindows_));
    }
    password_ = new QPushButton(tx("Set a password…"));
    connect(password_, &QPushButton::clicked, this, &Welcome::passwordRequested);
    add(row("lock", tx("Lock it with a password"), {}, password_, &passwordText_));
    auto* backup = new QPushButton(tx("Set up…"));
    connect(backup, &QPushButton::clicked, this, [this] {
        emit backupRequested();
    });
    add(row("cloud", tx("Back up your history"),
            tx("Optional, and off for now. A copy in a folder you choose, such as OneDrive, that opens on any PC with its own password."), backup));
    v->addWidget(card);

    auto* note = theme::label(tx("What password managers mark as private is never kept, and what looks like a password is hidden. Everything here can be "
                                 "changed later in Settings."),
                              theme::Type::Caption, "dim");
    note->setWordWrap(true);
    v->addWidget(note);
    v->addSpacing(theme::S2);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    start_ = new QPushButton(tx("Start using Keepsake"));
    start_->setProperty("accent", true);
    start_->setMinimumHeight(theme::H_CONTROL + 2);
    start_->setDefault(true);
    connect(start_, &QPushButton::clicked, this, &Welcome::done);
    buttons->addWidget(start_);
    v->addLayout(buttons);
    refresh(false);
}

void Welcome::setWindowsHistory(int n) {
    if (!bringIn_->isEnabled() && windows_->isVisible()) return;  // being brought in, or done
    windows_->setVisible(n > 0);
    windowsText_->setText(n == 1 ? tx("Windows' clipboard history has 1 item. Bring it in, with its date and time.")
                                 : tx("Windows' clipboard history has %1 items. Bring them in, with their dates and times.").arg(n));
    bringIn_->setAccessibleDescription(windowsText_->text());
}

void Welcome::windowsHistoryDone(bool ok) {
    if (!ok) {
        bringIn_->setEnabled(true);
        return;
    }
    windowsText_->setText(tx("Done. What Windows kept is in your history now, with its dates and times."));
    bringIn_->setText(tx("Done"));
    bringIn_->setEnabled(false);
}

void Welcome::refresh(bool hasPassword) {
    openKeys_->setText(tx("Press %1, find what you copied, and Enter pastes it where you were. Or click Keepsake's icon by the clock.")
                           .arg(keys(settings().hotkey)));
    quickKeys_->setText(tx("%1 shows your nine newest items at the text cursor. Press a number to paste one, or type to search.")
                            .arg(keys(settings().quickHotkey)));
    if (hasPassword) {
        passwordText_->setText(tx("Done. Keepsake asks for it when it starts and after it locks."));
        password_->setText(tx("Set"));
        password_->setEnabled(false);
    } else if (portable()) {
        passwordText_->setText(tx("Needed for a portable Keepsake: only the password goes with it from PC to PC. It can't be recovered."));
    } else {
        passwordText_->setText(tx("Optional. Without one, anyone signed in to your Windows account can open your history."));
    }
    // a portable one starts only with its password
    start_->setEnabled(hasPassword || !portable());
    start_->setToolTip(start_->isEnabled() ? QString() : tx("Set a password first"));
    if (startWithWindows_) startWithWindows_->setChecked(winsys::startsWithWindows());
}
