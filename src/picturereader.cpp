#include "picturereader.h"

#include <QImage>

#include "history.h"
#include "sensitive.h"
#include "settings.h"
#include "winrt.h"

namespace {
constexpr int AFTER_START = 20000;  // Keepsake opens first, with nothing slowing it
constexpr int AFTER_COPY = 1500;
constexpr int BETWEEN = 800;        // one picture after another, and the PC still the person's own
constexpr int LONGEST = 20000;      // of the text in a picture, the start is kept

bool unread(const EntryPtr& e) { return e->kind == Kind::Picture && !(e->flags & flag::Read) && !e->privateWindow(); }
}  // namespace

PictureReader::PictureReader(History* history, QObject* parent) : QObject(parent), h_(history), on_(settings().readPictures) {
    later_.setSingleShot(true);
    connect(&later_, &QTimer::timeout, this, &PictureReader::next);
    connect(h_, &History::stateChanged, this, [this] {
        if (h_->state() == History::State::Ready) soon(AFTER_START);
        else later_.stop();
    });
    connect(h_, &History::inserted, this, [this](int at) {
        if (const EntryPtr e = h_->items().value(at); e && unread(e)) soon(AFTER_COPY);
    });
    if (h_->state() == History::State::Ready) soon(AFTER_START);
}

void PictureReader::soon(int ms) {
    if (!settings().readPictures || unreadable_ || reading_) return;  // after the one being read, the next is found anyway
    if (!later_.isActive() || later_.remainingTime() > ms) later_.start(ms);
}

void PictureReader::apply() {
    if (settings().readPictures == on_) return;
    on_ = settings().readPictures;
    if (on_) {
        soon(BETWEEN);
    } else {
        later_.stop();
        if (h_->state() == History::State::Ready) h_->forgetSeen();
    }
}

void PictureReader::next() {
    if (reading_ || !settings().readPictures || unreadable_ || h_->state() != History::State::Ready) return;
    const auto& items = h_->items();
    const auto it = std::find_if(items.cbegin(), items.cend(), unread);  // the newest first
    if (it == items.cend()) return;  // all read
    const quint64 id = (*it)->id;
    reading_ = id;
    h_->picture(id, this, [this, id](const QByteArray& png) {
        QImage img;
        if (png.isEmpty() || !img.loadFromData(png, "PNG")) return done(id, {});  // not tried again
        ocr::read(std::move(img), this, [this, id](bool ok, const QString& text) {
            if (ok) return done(id, text);
            reading_ = 0;  // no language Windows reads text in: Settings › General can add one
            unreadable_ = true;
        });
    });
}

void PictureReader::done(quint64 id, QString text) {
    reading_ = 0;
    if (!settings().readPictures || h_->state() != History::State::Ready || !h_->find(id)) return soon(BETWEEN);
    text = text.trimmed().left(LONGEST);
    if (!sensitive::check(text).isEmpty()) text.clear();  // a password or a key in a screenshot isn't kept as text
    h_->setSeen(id, text);
    soon(BETWEEN);
}
