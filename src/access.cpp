// The accessibility options of the EG apps, as far as Keepsake has use for them.
#include "access.h"

#include <QAbstractButton>
#include <QAccessible>
#include <QAccessibleWidget>
#include <QApplication>
#include <QSettings>
#include <cmath>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "motion.h"
#include "theme.h"

namespace access {
Options& opt() {
    static Options o;
    return o;
}

void load(QSettings* q) {
    Options& o = opt();
    o = Options();
    auto num = [q](const char* k, int& v, int lo, int hi) { v = qBound(lo, q->value(QLatin1String("access/") + QLatin1String(k), v).toInt(), hi); };
    auto flag = [q](const char* k, bool& v) { v = q->value(QLatin1String("access/") + QLatin1String(k), v).toBool(); };
    auto word = [q](const char* k, QString& v, std::initializer_list<const char*> allowed) {
        const QString s = q->value(QLatin1String("access/") + QLatin1String(k), v).toString();
        for (auto a : allowed)
            if (s == QLatin1String(a)) v = s;
    };
    num("scale", o.scale, 0, 300);
    word("contrast", o.contrast, {"auto", "on", "off"});
    word("contrastTheme", o.contrastTheme, {"contrast", "contrast_light"});
    word("colors", o.colors, {"", "redgreen", "blueyellow"});
    flag("reduceMotion", o.reduceMotion);
    flag("strongFocus", o.strongFocus);
    flag("tabButtons", o.tabButtons);
    flag("bigTargets", o.bigTargets);
    num("messages", o.messages, 1, 3);
    flag("sounds", o.sounds);
    flag("announce", o.announce);
    num("pace", o.pace, 25, 300);
}

void save(QSettings* q) {
    const Options &o = opt(), d{};
    auto put = [q](const char* k, const auto& v, const auto& usual) {
        const QString key = QLatin1String("access/") + QLatin1String(k);
        if (v == usual) q->remove(key);
        else q->setValue(key, v);
    };
    put("scale", o.scale, d.scale);
    put("contrast", o.contrast, d.contrast);
    put("contrastTheme", o.contrastTheme, d.contrastTheme);
    put("colors", o.colors, d.colors);
    put("reduceMotion", o.reduceMotion, d.reduceMotion);
    put("strongFocus", o.strongFocus, d.strongFocus);
    put("tabButtons", o.tabButtons, d.tabButtons);
    put("bigTargets", o.bigTargets, d.bigTargets);
    put("messages", o.messages, d.messages);
    put("sounds", o.sounds, d.sounds);
    put("announce", o.announce, d.announce);
    put("pace", o.pace, d.pace);
}

void apply() {
    const Options& o = opt();
    theme::setOverride(o.contrast == "on" || (o.contrast == "auto" && windowsContrast()) ? o.contrastTheme : QString());
    motion::refresh();
    theme::refresh();
}

int windowsTextScale() {
    const QSettings s(R"(HKEY_CURRENT_USER\Software\Microsoft\Accessibility)", QSettings::NativeFormat);
    return qBound(100, s.value("TextScaleFactor", 100).toInt(), 225);
}

int scaleAtStart() { return 100; }  // Qt follows Windows' display scaling by itself

bool windowsContrast() {
    HIGHCONTRASTW h{};
    h.cbSize = sizeof(h);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(h), &h, 0) && (h.dwFlags & HCF_HIGHCONTRASTON);
}

bool motion() {
    if (opt().reduceMotion) return false;
    BOOL on = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on;
}

int toastTime(int usual) { return opt().messages == 1 ? usual : opt().messages == 2 ? usual * 3 : 0; }

void announce(const QString& text, QWidget* where, bool important) {
    if (!opt().announce || text.isEmpty() || !QAccessible::isActive()) return;
    if (!where) where = QApplication::activeWindow();
    if (!where) return;
    QAccessibleAnnouncementEvent e(where, text);
    e.setPoliteness(important ? QAccessible::AnnouncementPoliteness::Assertive : QAccessible::AnnouncementPoliteness::Polite);
    QAccessible::updateAccessibility(&e);
}

void failed() {
    if (opt().sounds) MessageBeep(MB_ICONHAND);
}

QStringList readingFonts() { return {}; }

double lineExtra(double) { return 0; }

namespace {
// A switch says whether it is on.
class SwitchInterface : public QAccessibleWidget {
public:
    explicit SwitchInterface(QWidget* w) : QAccessibleWidget(w, QAccessible::CheckBox) {}
    QAccessible::State state() const override {
        QAccessible::State s = QAccessibleWidget::state();
        auto* b = static_cast<QAbstractButton*>(widget());
        s.checkable = true;
        s.checked = b->isChecked();
        return s;
    }
    QString text(QAccessible::Text t) const override {
        const QString s = QAccessibleWidget::text(t);
        return t == QAccessible::Name && s.isEmpty() ? widget()->toolTip() : s;
    }
    QStringList actionNames() const override { return {pressAction(), toggleAction()}; }
    void doAction(const QString& a) override {
        if (a == pressAction() || a == toggleAction()) static_cast<QAbstractButton*>(widget())->click();
        else QAccessibleWidget::doAction(a);
    }
};

QAccessibleInterface* factory(const QString& cls, QObject* o) {
    if (!o || !o->isWidgetType()) return nullptr;
    if (cls == "ToggleSwitch") return new SwitchInterface(static_cast<QWidget*>(o));
    return nullptr;
}
}  // namespace

void installInterfaces() { QAccessible::installFactory(factory); }
}  // namespace access
