// Finding a setting. What fits is shown with its own controls: the rows are borrowed from their pages while something is
// typed, and go back afterwards. (As Freepad's Settings do it.)
#include <QAbstractButton>
#include <QComboBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <algorithm>

#include "access.h"
#include "i18n.h"
#include "motion.h"
#include "settingsdialog.h"
#include "theme.h"
#include "widgets.h"
#include "winsys.h"

using settingssearch::plain;
using theme::t;

namespace {
constexpr int MOST = 40;

// Shows where something is: the row lights up and fades again.
class Flash : public QWidget {
public:
    explicit Flash(QWidget* row) : QWidget(row->parentWidget()) {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setGeometry(row->geometry().adjusted(-10, 3, 10, -3));
        lower();
        show();
        if (motion::on()) {
            auto* a = new QVariantAnimation(this);
            a->setStartValue(1.0);
            a->setKeyValueAt(.35, 1.0);
            a->setEndValue(0.0);
            a->setDuration(1600);
            connect(a, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
                strength_ = v.toDouble();
                update();
            });
            connect(a, &QVariantAnimation::finished, this, &QObject::deleteLater);
            a->start();
        } else {
            QTimer::singleShot(1600, this, &QObject::deleteLater);
        }
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setOpacity(strength_);
        QColor c = t().accent;
        c.setAlphaF(t().dark ? .22f : .16f);
        p.setBrush(theme::highContrast() ? QBrush(Qt::NoBrush) : QBrush(c));
        p.setPen(theme::highContrast() ? QPen(t().accent, 2) : QPen(Qt::NoPen));
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 8, 8);
    }

private:
    double strength_ = 1;
};

// what's shown, and its English if it's in another language: English words find it too
QString together(const QString& shown) {
    const QString a = plain(shown), b = plain(i18n::english(shown));
    return b.isEmpty() || a == b ? a : a + "\n" + b;
}
}  // namespace

QStringList SettingsPage::found() const {
    QStringList l;
    for (int i : shown_) l << findable_[i].titleShown;
    return l;
}

// ---------------------------------------------------------------- what there is
void SettingsPage::addSetting(QWidget* row, QVBoxLayout* home, const QString& group, const QString& title, const QString& text, QLabel* titleLabel,
                              QLabel* textLabel) {
    findable_.append(Setting{row, home, building_, group, title, text, titleLabel, textLabel});
}

void SettingsPage::addDoor(int page, QWidget* target, const QString& title, const QString& text) {
    if (!doors_) {
        doors_ = new QWidget(this);
        doors_->hide();
        new QVBoxLayout(doors_);
    }
    auto* home = static_cast<QVBoxLayout*>(doors_->layout());
    auto* b = new QPushButton(tx("Show"));
    b->setAccessibleName(tx("Show") + ": " + title);
    connect(b, &QPushButton::clicked, this, [this, target = QPointer<QWidget>(target), page] {
        if (target) go(target, page);
    });
    auto* row = new QWidget;
    auto* h = new QHBoxLayout(row);
    h->setContentsMargins(0, 10, 0, 10);
    h->setSpacing(theme::S4);
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    QLabel* tl = theme::label(title, theme::Type::Body);
    tl->setWordWrap(true);
    words->addWidget(tl);
    QLabel* dl = theme::label(text, theme::Type::Caption, "dim");
    dl->setWordWrap(true);
    words->addWidget(dl);
    h->addLayout(words, 1);
    h->addWidget(b, 0, Qt::AlignVCenter);
    home->addWidget(row);
    findable_.append(Setting{row, home, page, QString(), title, text, tl, dl, target});
}

void SettingsPage::index() {
    for (auto& s : findable_) {
        if (!s.row) continue;
        s.titleShown = s.titleLabel ? s.titleLabel->text() : s.title;
        s.textShown = s.textLabel ? s.textLabel->text().trimmed() : QString();
        auto& w = s.words;
        w.title = together(s.titleShown);
        w.text = together(s.textShown);
        w.group = together(s.group);
        w.page = together(nav_->item(s.page)->text());
        QString also = settingssearch::synonyms(i18n::english(s.titleShown));
        QStringList o;
        for (auto* k : s.row->findChildren<KeyField*>())
            if (!k->keys().isEmpty()) also += ", " + winsys::keysText(k->keys());
        auto say = [&o](const QString& x) {
            o << plain(x);
            const QString e = i18n::english(x);
            if (e != x) o << plain(e);
        };
        for (auto* b : s.row->findChildren<QAbstractButton*>())
            if (!qobject_cast<KeyField*>(b)) say(b->text().isEmpty() ? b->accessibleName() : b->text());
        for (auto* c : s.row->findChildren<QComboBox*>())
            if (!c->isEditable())
                for (int i = 0; i < qMin(60, c->count()); ++i) say(c->itemText(i));
        o.removeAll(QString());
        w.also = plain(also);
        w.options = o.join('\n');
    }
}

// ---------------------------------------------------------------- borrowing rows
void SettingsPage::take(QWidget* row, QVBoxLayout* home, QVBoxLayout* to) {
    taken_ << Taken{row, home, home->indexOf(row)};
    home->removeWidget(row);
    to->addWidget(row);
    row->show();
}

void SettingsPage::giveBack() {
    while (!taken_.isEmpty()) {  // the last one first, so that each finds its place
        const Taken x = taken_.takeLast();
        if (x.row) x.home->insertWidget(x.at, x.row);
    }
    for (int i : std::as_const(shown_)) {
        auto& s = findable_[i];
        // the words without the marks; what changed meanwhile (a password was set there, say) stays as it is now
        auto back = [](QLabel* l, const QString& text) {
            if (!l) return;
            const bool marked = l->text() == l->property("marked").toString();
            l->setTextFormat(Qt::AutoText);
            if (marked) l->setText(text);
            l->setProperty("marked", {});
        };
        back(s.titleLabel, s.titleShown);
        back(s.textLabel, s.textShown);
    }
}

void SettingsPage::mark() {
    const QString style = theme::highContrast() ? QString("color:%1;background-color:%2").arg(t().onAccent.name(), t().accent.name())
                                                : QString("color:%1;background-color:rgba(%2,%3,%4,%5)")
                                                      .arg(t().accentText.name())
                                                      .arg(t().accentSoft.red())
                                                      .arg(t().accentSoft.green())
                                                      .arg(t().accentSoft.blue())
                                                      .arg(t().accentSoft.alpha());
    for (int i : std::as_const(shown_)) {
        auto& s = findable_[i];
        auto show = [&](QLabel* l, QString& text) {
            if (!l) return;
            if (l->text() != l->property("marked").toString()) text = l->text();  // changed since it was marked
            const QString html = settingssearch::marked(text, query_, style);
            l->setTextFormat(html.isEmpty() ? Qt::AutoText : Qt::RichText);
            l->setText(html.isEmpty() ? text : html);
            l->setProperty("marked", l->text());
        };
        show(s.titleLabel, s.titleShown);
        show(s.textLabel, s.textShown);
    }
}

// ---------------------------------------------------------------- searching
void SettingsPage::find(const QString& text) {
    const QStringList q = settingssearch::words(text);
    if (q.isEmpty()) {
        if (searching_) endSearch(true);
        return;
    }
    if (!searching_) {
        before_ = qMax(0, nav_->currentRow());
        index();
        searching_ = true;
        const QSignalBlocker b(nav_);
        nav_->setCurrentRow(-1);
    }
    const bool first = stack_->currentWidget() != results_;
    results_->setUpdatesEnabled(false);
    fill(q);
    results_->verticalScrollBar()->setValue(0);
    results_->setUpdatesEnabled(true);
    if (first && isVisible()) motion::switchTo(stack_, results_, motion::Way::Fade);
    else stack_->setCurrentWidget(results_);
}

void SettingsPage::endSearch(bool back) {
    if (!searching_) return;
    searching_ = false;
    say_->stop();
    giveBack();
    shown_.clear();
    blocks_.clear();
    if (QWidget* old = results_->takeWidget()) {
        old->hide();
        old->deleteLater();
    }
    for (int i = 0; i < nav_->count(); ++i) {
        nav_->item(i)->setData(Qt::UserRole + 1, {});
        nav_->item(i)->setData(Qt::AccessibleTextRole, {});
    }
    field_->clear();
    if (back) nav_->setCurrentRow(before_);
}

bool SettingsPage::endFinding() {
    if (!searching_ && field_->text().isEmpty()) return false;
    if (searching_) endSearch(true);
    else field_->clear();
    return true;
}

void SettingsPage::findSetting() {
    field_->setFocus(Qt::ShortcutFocusReason);
    field_->selectAll();
}

void SettingsPage::fill(const QStringList& query) {
    giveBack();
    shown_.clear();
    blocks_.clear();
    query_ = query;
    if (QWidget* old = results_->takeWidget()) {
        old->hide();
        old->deleteLater();
    }

    // only what can be seen on its page (what's for a password, say, while there's none, is still there)
    auto seen = [this](const Setting& s) {
        if (!s.row) return false;
        if (s.target) return true;
        auto* area = qobject_cast<QScrollArea*>(stack_->widget(s.page));
        return area && area->widget() && s.row->isVisibleTo(area->widget());
    };
    // what fits; if nothing does, what nearly does
    QVector<int> hits;
    auto mode = settingssearch::All;
    for (auto m : {settingssearch::All, settingssearch::Typos, settingssearch::Any}) {
        if (m == settingssearch::Any && query.size() < 2) break;
        mode = m;
        for (int i = 0; i < findable_.size(); ++i) {
            auto& s = findable_[i];
            s.score = seen(s) ? settingssearch::score(s.words, query, m) : 0;
            if (s.score) hits << i;
        }
        if (!hits.isEmpty()) break;
    }

    // by where they are, the best place first
    struct Group {
        int page;
        QString title;
        int best = 0;
        QVector<int> items;
    };
    QVector<Group> groups;
    QVector<int> perPage(nav_->count(), 0);
    for (int i : std::as_const(hits)) {
        const auto& s = findable_[i];
        ++perPage[s.page];
        auto g = std::find_if(groups.begin(), groups.end(), [&](const Group& x) { return x.page == s.page && x.title == s.group; });
        if (g == groups.end()) {
            groups.append({s.page, s.group, 0, {}});
            g = groups.end() - 1;
        }
        g->best = qMax(g->best, s.score);
        g->items << i;
    }
    std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return a.best > b.best; });
    for (auto& g : groups) std::stable_sort(g.items.begin(), g.items.end(), [this](int a, int b) { return findable_[a].score > findable_[b].score; });

    // the page of results
    auto* page = new QWidget;
    page->setObjectName("settingsPage");
    page->setAttribute(Qt::WA_StyledBackground);
    results_->setWidget(page);
    page->hide();  // laid out once, when it is complete
    auto* outer = new QHBoxLayout(page);
    outer->setContentsMargins(theme::S8, theme::S6, theme::S8, theme::S8);
    auto* col = new QWidget;
    col->setMaximumWidth(720);
    auto* v = new QVBoxLayout(col);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(theme::S2);
    outer->addWidget(col, 1);
    const int letters = int(query.join(QString()).size());
    const int most = letters < 2 ? 15 : letters < 3 ? 25 : MOST;  // who types one letter isn't done yet
    int total = 0;
    if (hits.isEmpty()) {
        v->addWidget(new EmptyState("search", tx("No setting found"), tx("Try another word, or a shorter one.")), 1);
        said_ = tx("No setting found");
    } else {
        auto* title = theme::label(QString(), theme::Type::Title);
        v->addWidget(title);
        if (mode != settingssearch::All) {
            auto* l = theme::label(tx("Nothing fits exactly. These come close."), theme::Type::Body, "dim");
            l->setWordWrap(true);
            v->addWidget(l);
        }
        v->addSpacing(theme::S1);
        int count = 0;
        for (const auto& g : std::as_const(groups)) {
            if (count >= most) break;
            const QString pageName = nav_->item(g.page)->text();
            auto* head = new QPushButton(g.title.isEmpty() ? pageName : pageName + "  ›  " + g.title);
            head->setIcon(theme::icon(nav_->item(g.page)->data(Qt::UserRole).toString(), theme::Tint::Dim));
            head->setIconSize(QSize(14, 14));
            head->setProperty("kind", "heading");
            head->setAutoDefault(false);
            head->setCursor(Qt::PointingHandCursor);
            head->setToolTip(tx("Show it on its page"));
            head->setFont(theme::font(theme::Type::Strong));
            const Setting& first = findable_[g.items.first()];
            QPointer<QWidget> target = first.target ? first.target : first.row;
            connect(head, &QPushButton::clicked, this, [this, target, at = g.page] {
                if (target) go(target, at);
                else showPage(at);
            });
            v->addSpacing(blocks_.isEmpty() ? 0 : theme::S2);
            v->addWidget(head, 0, Qt::AlignLeft);
            blocks_ << head;
            auto* c = new Card;
            auto* cv = new QVBoxLayout(c);
            cv->setContentsMargins(theme::S4, theme::S1, theme::S4, theme::S1);
            cv->setSpacing(0);
            v->addWidget(c);
            for (int i : g.items) {
                if (count >= most) break;
                ++count;
                auto& s = findable_[i];
                if (cv->count()) cv->addWidget(hline());
                take(s.row, s.home, cv);
                blocks_ << s.row;
                shown_ << i;
            }
        }
        total = int(hits.size());
        said_ = total == 1 ? tx("1 setting found") : tx("%1 settings found").arg(total);
        title->setText(said_);
        if (mode != settingssearch::All) said_ = tx("Nothing fits exactly. These come close.") + " " + said_;
        v->addStretch(1);
    }
    for (int i = 0; i < nav_->count(); ++i) {
        auto* it = nav_->item(i);
        it->setData(Qt::UserRole + 1, perPage[i]);
        it->setData(Qt::AccessibleTextRole, it->text() + ", " + QString::number(perPage[i]));
    }
    mark();
    page->show();
    say_->start();
}

// ---------------------------------------------------------------- going there
void SettingsPage::go(QWidget* row, int page) {
    endSearch(false);
    nav_->setCurrentRow(page);
    if (stack_->currentIndex() != page) stack_->setCurrentIndex(page);
    auto* area = qobject_cast<QScrollArea*>(stack_->widget(page));
    QTimer::singleShot(0, row, [this, row, area] {
        if (!area) return;
        if (area->widget() && area->widget()->layout()) area->widget()->layout()->activate();
        area->ensureWidgetVisible(row, 0, 90);
        new Flash(row);
        if (nav_->hasFocus()) return;
        for (auto* w : row->findChildren<QWidget*>())
            if ((w->focusPolicy() & Qt::TabFocus) && w->isVisible() && w->isEnabled()) return w->setFocus(Qt::OtherFocusReason);
    });
}

// ---------------------------------------------------------------- keys
// The rows were made page by page, so their own order isn't the one they are seen in.
QList<QWidget*> SettingsPage::reachable() const {
    QList<QWidget*> out;
    for (const auto& b : blocks_) {
        if (!b) continue;
        QList<QWidget*> in = b->findChildren<QWidget*>();
        in.prepend(b);
        QList<QWidget*> here;
        for (auto* w : std::as_const(in))
            if ((w->focusPolicy() & Qt::TabFocus) == Qt::TabFocus && w->isEnabled() && w->isVisibleTo(results_) && !w->focusProxy()) here << w;
        std::stable_sort(here.begin(), here.end(), [&](QWidget* x, QWidget* y) { return x->mapTo(b.data(), QPoint()).x() < y->mapTo(b.data(), QPoint()).x(); });
        out << here;
    }
    return out;
}

bool SettingsPage::focusNextPrevChild(bool next) {
    if (!searching_) return QWidget::focusNextPrevChild(next);
    QList<QWidget*> l = reachable();
    l.prepend(nav_);
    l.prepend(field_);
    int at = -1;
    for (QWidget* w = focusWidget(); w && at < 0; w = w->parentWidget()) at = int(l.indexOf(w));
    if (at < 0) return QWidget::focusNextPrevChild(next);
    QWidget* to = l[(at + (next ? 1 : -1) + l.size()) % l.size()];
    to->setFocus(next ? Qt::TabFocusReason : Qt::BacktabFocusReason);
    if (results_->isAncestorOf(to)) results_->ensureWidgetVisible(to, 0, 60);
    return true;
}

bool SettingsPage::eventFilter(QObject* o, QEvent* e) {
    if (o == field_ && e->type() == QEvent::KeyPress) {
        const int k = static_cast<QKeyEvent*>(e)->key();
        if (k == Qt::Key_Down || k == Qt::Key_Return || k == Qt::Key_Enter) {
            if (!searching_) {
                if (k == Qt::Key_Down) nav_->setFocus(Qt::TabFocusReason);
                return true;
            }
            for (auto* w : reachable())
                if (w->property("kind").toString() != "heading") {  // the first one that can be changed
                    w->setFocus(Qt::TabFocusReason);
                    results_->ensureWidgetVisible(w, 0, 60);
                    break;
                }
            return true;
        }
    }
    return QWidget::eventFilter(o, e);
}
