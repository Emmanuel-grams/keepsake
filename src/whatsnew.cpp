#include "whatsnew.h"

#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QVersionNumber>

#include "i18n.h"
#include "keymap.h"
#include "settings.h"
#include "theme.h"
#include "version.h"
#include "widgets.h"
#include "winsys.h"

namespace {
using whatsnew::Try;

// one new thing: its icon, its name, a line about it, and its keys or a button that tries it
struct Thing {
    const char* icon;
    QString title, text, keys;
    Try action = Try::Nothing;
    QString button;
};
struct Group {
    QString name;
    QList<Thing> things;
};

// what's new in VERSION, by what people do with it
QList<Group> groups() {
    QList<Thing> settingsThings = {{"search", tx("Find a setting"),
                                    tx("Type a word at the top of Settings. Every setting that fits shows on one page, ready to change, even with a typo."),
                                    {}, Try::FindSetting, tx("Find a setting")}};
    if (!portable())  // the portable one leaves nothing on the PC
        settingsThings << Thing{"monitor", tx("Icon on the desktop"), tx("Settings › General puts Keepsake's icon on your desktop, or takes it away."), {},
                                Try::DesktopIcon, tx("Show me")};
    return {{tx("Settings"), settingsThings}};
}

// what the version before brought: on the page too, below
QList<Group> before() {
    const QString quick = keymap::text(QStringLiteral("quick"));
    return {
        {tx("Pasting"),
         {{"bullets", tx("Numbers in the quick list"),
           quick.isEmpty() ? tx("Give it a key in Settings › Keys. It shows your nine newest items where you type: a number key pastes one, and typing searches.")
                           : tx("Your nine newest items where you type. A number key pastes one, and typing searches."),
           quick},
          {"eye", tx("See it whole before you paste"), tx("Space in the quick list shows all of an item beside it."), winsys::keysText(QKeySequence(Qt::Key_Space))},
          {"pin", tx("Keys for pinned items"), tx("Right-click a pinned item, then choose Give it a key. That key pastes it in any app.")},
          {"form", tx("Fill in a form"), tx("Choose several items, then Fill in a form: they're pasted one after another, with Tab between them.")}}},
        {tx("Finding"),
         {{"search", tx("Search forgives typos"), tx("Close matches show after the exact ones, so a slip of the finger still finds it.")},
          {"image", tx("Text in pictures"), tx("Search finds screenshots by the words in them. Windows reads them on this PC.")},
          {"rename", tx("Names"), tx("Give any item a name that search finds."), keymap::text(QStringLiteral("name"))}}},
        {tx("Keeping"),
         {{"filter", tx("Rules for what you copy"), tx("Tag, hide or pin what comes from an app or a site, or never keep what matches a pattern."), {}, Try::Rules,
           tx("Open rules")},
          {"timer", tx("Erase it later"), tx("In an hour, tomorrow, or once it's pasted. The list says when each item goes.")},
          {"history", tx("Windows' clipboard history"), tx("Bring in what Win+V kept, with the times things were copied."), {}, Try::Windows, tx("Bring it in")}}},
        {tx("Changing and copying"),
         {{"eyedropper", tx("Pick a colour from the screen"), tx("A magnifier shows each pixel. Copy the colour as HEX, RGB or HSL."), {}, Try::Colour,
           tx("Pick a colour")},
          {"files", tx("Copy as a file"), tx("Paste a picture as a PNG, or text as a .txt file, into a folder, a mail or an upload box.")},
          {"math", tx("Sums and units"), tx("Work out a sum, convert between metric and US units, and group long numbers in thousands.")},
          {"code", tx("Markdown, and more changes"), tx("Copy formatted text as Markdown. JSON, Base64 and URL encoding, and extra indentation taken out.")}}},
    };
}

// the card's few: what changes how people work, not the smaller touches
QList<Thing> highlights() {
    QList<Thing> few = groups().first().things;
    for (Thing& t : few) t.action = Try::Nothing;
    return few;
}

QString versionName(const char* version = WhatsNew::VERSION) {  // "1.3": what people call it
    const QVersionNumber v = QVersionNumber::fromString(QLatin1String(version));
    return QStringLiteral("%1.%2").arg(v.majorVersion()).arg(v.minorVersion());
}

// an icon on a soft square of the accent colour, painted with the theme as it is now
class IconTile : public QWidget {
public:
    IconTile(const QString& icon, int size, QWidget* parent = nullptr) : QWidget(parent), icon_(icon) { setFixedSize(size, size); }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const theme::Tokens& k = theme::t();
        const bool big = width() >= 40;
        p.setPen(Qt::NoPen);
        p.setBrush(k.accentSoft);
        p.drawRoundedRect(QRectF(rect()), big ? 12 : 8, big ? 12 : 8);
        const int s = big ? 22 : 16;
        p.drawPixmap((width() - s) / 2, (height() - s) / 2, theme::pixmap(icon_, s, k.accentText, devicePixelRatioF()));
    }
    void changeEvent(QEvent* e) override {
        QWidget::changeEvent(e);
        if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) update();  // another theme
    }

private:
    QString icon_;
};
}  // namespace

int whatsnew::count() {
    int n = 0;
    for (const Group& g : groups()) n += int(g.things.size());
    return n;
}

// ---------------------------------------------------------------- the card above the history
WhatsNew::WhatsNew(QWidget* parent) : QWidget(parent) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(theme::S3, 0, theme::S3, theme::S2);
    auto* card = new Card;
    outer->addWidget(card);
    auto* g = new QGridLayout(card);
    g->setContentsMargins(theme::S4, theme::S3, theme::S3, theme::S3);
    g->setHorizontalSpacing(theme::S3);
    g->setVerticalSpacing(theme::S2);

    title_ = theme::label({}, theme::Type::Strong);
    more_ = new QPushButton;
    more_->setAutoDefault(false);
    connect(more_, &QPushButton::clicked, this, &WhatsNew::more);
    auto* got = new QPushButton(tx("Got it"));
    got->setAutoDefault(false);
    got->setAccessibleDescription(tx("Puts this note away. Settings › About shows what's new again."));
    connect(got, &QPushButton::clicked, this, &WhatsNew::done);
    auto* head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 0, theme::S1);
    head->setSpacing(theme::S2);
    head->addWidget(title_, 1);
    head->addWidget(more_);
    head->addWidget(got);
    g->addLayout(head, 0, 0, 1, 2);
    const int n = int(highlights().size());
    for (int i = 0; i < n; ++i) {
        auto* icon = new QLabel;
        icon->setFixedSize(16, 18);
        icon->setAlignment(Qt::AlignCenter);
        auto* row = new QLabel;
        row->setWordWrap(true);
        row->setTextFormat(Qt::RichText);  // (made here, from our own words, each escaped)
        g->addWidget(icon, i + 1, 0, Qt::AlignTop);
        g->addWidget(row, i + 1, 1);
        icons_ << icon;
        rows_ << row;
    }
    g->setColumnStretch(1, 1);
    refresh();
}

bool WhatsNew::due() {
    if (!settings().welcomed) return false;  // a new install: the welcome comes first, and says it all
    const QVersionNumber seen = QVersionNumber::fromString(settings().seenVersion);
    return seen.isNull() || seen < QVersionNumber::fromString(QLatin1String(VERSION));
}

void WhatsNew::seen() {
    settings().seenVersion = QStringLiteral(EGCLIP_VERSION);
    settings().save();
}

void WhatsNew::refresh() {
    title_->setText(tx("New in Keepsake %1").arg(versionName()));
    setAccessibleName(title_->text());
    const int all = whatsnew::count();
    if (all > rows_.size()) {
        more_->setText(tx("See all %1").arg(all));
        more_->setAccessibleName(tx("See all %1 new things").arg(all));
    } else {  // the card says it all: the page has the version before as well
        more_->setText(tx("See more"));
        more_->setAccessibleName(tx("See what's new, with what came before"));
    }
    const theme::Tokens& k = theme::t();
    const QList<Thing> few = highlights();
    for (int i = 0; i < rows_.size() && i < few.size(); ++i) {
        icons_[i]->setPixmap(theme::pixmap(QLatin1String(few[i].icon), 16, k.accentText, devicePixelRatioF()));
        rows_[i]->setText(QStringLiteral("<span style='font-weight:600; color:%1'>%2</span>&nbsp;&nbsp;<span style='color:%3'>%4</span>")
                              .arg(k.text.name(), few[i].title.toHtmlEscaped(), k.text2.name(), few[i].text.toHtmlEscaped()));
    }
}

void WhatsNew::changeEvent(QEvent* e) {
    QWidget::changeEvent(e);
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::StyleChange) refresh();  // another theme
}

// ---------------------------------------------------------------- the page with all of it
WhatsNewPage::WhatsNewPage(QWidget* parent) : QWidget(parent) {
    setObjectName("content");
    setAttribute(Qt::WA_StyledBackground);
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    scroll_ = new QScrollArea;
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setAccessibleName(tx("What's new"));
    v->addWidget(scroll_);
    setFocusProxy(scroll_);
    refresh();
}

void WhatsNewPage::refresh() {
    auto* page = new QWidget;
    page->setObjectName("settingsPage");  // Settings' look: the same background, cards and rows
    page->setAttribute(Qt::WA_StyledBackground);
    auto* outer = new QHBoxLayout(page);
    outer->setContentsMargins(theme::S8, theme::S6, theme::S8, theme::S8);
    auto* column = new QWidget;
    column->setMaximumWidth(680);
    auto* col = new QVBoxLayout(column);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(theme::S3);
    outer->addStretch(1);
    outer->addWidget(column, 100);
    outer->addStretch(1);

    // its title: a mark, the version, and a line about what's below
    auto* hero = new QHBoxLayout;
    hero->setSpacing(theme::S4);
    hero->addWidget(new IconTile(QStringLiteral("star"), 48));
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    words->addStretch(1);
    words->addWidget(theme::label(tx("New in Keepsake %1").arg(versionName()), theme::Type::Title));
    QLabel* sub = theme::label(tx("%1 new things, grouped by what you do. Some can be tried right here.").arg(whatsnew::count()), theme::Type::Body, "dim");
    sub->setWordWrap(true);
    words->addWidget(sub);
    words->addStretch(1);
    hero->addLayout(words, 1);
    col->addLayout(hero);
    col->addSpacing(theme::S1);

    QList<Group> all = groups();
    const int newer = int(all.size());
    all << before();
    for (int gi = 0; gi < all.size(); ++gi) {
        const Group& g = all[gi];
        if (gi == newer) {  // the version before
            col->addSpacing(theme::S6);
            col->addWidget(theme::label(tx("New in Keepsake %1").arg(QStringLiteral("1.2")), theme::Type::Subtitle));
        }
        col->addSpacing(theme::S2);
        col->addWidget(theme::label(g.name, theme::Type::Strong));
        auto* card = new Card;
        auto* cv = new QVBoxLayout(card);
        cv->setContentsMargins(theme::S4, theme::S1, theme::S4, theme::S1);
        cv->setSpacing(0);
        for (int i = 0; i < g.things.size(); ++i) {
            const Thing& t = g.things[i];
            if (i) cv->addWidget(hline());
            auto* row = new QWidget;
            auto* h = new QHBoxLayout(row);
            h->setContentsMargins(0, 10, 0, 10);
            h->setSpacing(theme::S3);
            h->addWidget(new IconTile(QLatin1String(t.icon), 32), 0, Qt::AlignTop);
            auto* lines = new QVBoxLayout;
            lines->setSpacing(2);
            QLabel* name = theme::label(t.title, theme::Type::Strong);
            name->setWordWrap(true);
            QLabel* about = theme::label(t.text, theme::Type::Caption, "dim");
            about->setWordWrap(true);
            lines->addWidget(name);
            lines->addWidget(about);
            h->addLayout(lines, 1);
            if (t.action != Try::Nothing) {
                auto* b = new QPushButton(t.button);
                b->setAutoDefault(false);
                b->setAccessibleDescription(t.title);
                const Try what = t.action;
                connect(b, &QPushButton::clicked, this, [this, what] { emit tryIt(what); });
                h->addWidget(b, 0, Qt::AlignVCenter);
            } else if (!t.keys.isEmpty()) {
                auto* caps = new KeyCaps(t.keys);
                caps->setAccessibleName(t.keys);
                h->addWidget(caps, 0, Qt::AlignVCenter);
            }
            row->setAccessibleName(t.title);
            row->setAccessibleDescription(t.keys.isEmpty() ? t.text : t.text + u' ' + t.keys);
            cv->addWidget(row);
        }
        col->addWidget(card);
    }
    col->addStretch(1);
    delete scroll_->takeWidget();  // the page as it was: made anew
    scroll_->setWidget(page);
}
