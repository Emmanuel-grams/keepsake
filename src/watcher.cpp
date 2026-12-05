#include "watcher.h"

#include <QBuffer>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QImageWriter>
#include <QMimeData>
#include <QPointer>
#include <QThreadPool>
#include <QUrl>

#include "history.h"
#include "rules.h"
#include "i18n.h"
#include "sensitive.h"
#include "settings.h"
#include "textops.h"
#include "winsys.h"

Watcher::Watcher(Host* host, History* history, QObject* parent) : QObject(parent), host_(host), history_(history) {
    // apps often change the clipboard several times in a row for one copy: look once it has settled
    settle_.setSingleShot(true);
    settle_.setInterval(40);
    connect(&settle_, &QTimer::timeout, this, &Watcher::look);
    connect(host, &Host::clipboardChanged, this, [this] {
        tries_ = 0;
        settle_.start();
    });
    seen_ = winsys::clipboardNumber();  // what was there before Keepsake started isn't news
    // a look every few seconds, by the clock: a timer alone could be late after the PC slept
    resume_.setInterval(5000);
    connect(&resume_, &QTimer::timeout, this, [this] {
        if (until_ && QDateTime::currentMSecsSinceEpoch() >= until_) setPaused(false);
    });
}

void Watcher::setPaused(bool on) {
    if (!on) {
        resume_.stop();
        until_ = 0;
    }
    if (on == paused_) return;
    paused_ = on;
    if (!on) seen_ = winsys::clipboardNumber();  // what was copied during the pause stays out
    emit pausedChanged(on);
}

void Watcher::pauseFor(int minutes) {
    const bool was = paused_;
    paused_ = true;
    if (minutes > 0) {
        until_ = QDateTime::currentMSecsSinceEpoch() + qint64(minutes) * 60000;
        resume_.start();
    } else {
        until_ = 0;
        resume_.stop();
    }
    if (!was) seen_ = winsys::clipboardNumber();
    emit pausedChanged(true);
}

void Watcher::look() {
    const quint32 number = winsys::clipboardNumber();
    if (number == seen_) return;
    if (paused_ || handsOff_) {
        seen_ = number;
        return;
    }
    if (winsys::ownsClipboard()) {  // put there by Keepsake itself
        seen_ = number;
        return;
    }
    const Settings& s = settings();
    const winsys::App app = winsys::clipboardOwner();
    // A browser's private window (Incognito, InPrivate) only asks for it not to stay in a clipboard history: as the
    // person chose, it's kept for a while, then erased; or not at all; or like anything else. What password managers
    // mark stays out.
    quint32 flags = 0;
    if (const winsys::Mark mark = winsys::clipboardMark(); mark != winsys::Mark::None) {
        const bool privateWindow = mark == winsys::Mark::NoHistory && winsys::isBrowser(app.exe);
        if (privateWindow && s.privateCopies == u"skip") {
            seen_ = number;
            emit left(tx("Left out: it was copied in a private window."));
            return;
        }
        if (privateWindow) {
            if (s.privateCopies == u"forget") flags |= flag::PrivateWindow;
        } else if (s.respectApps) {
            seen_ = number;
            emit left(tx("Left out: the app marked it as private."));
            return;
        }
    }
    if (s.ignores(app.exe)) {
        seen_ = number;
        emit left(tx("Left out: %1 is on the list of apps to leave out.").arg(app.name));
        return;
    }
    const QMimeData* m = QGuiApplication::clipboard()->mimeData();
    if (!m || m->formats().isEmpty()) {
        // the app that copied may still be holding the clipboard: once more, a little later
        if (++tries_ < 4) settle_.start(60 * tries_);
        else seen_ = number;
        return;
    }
    seen_ = number;

    auto e = std::make_shared<Entry>();
    e->source = app.name;
    e->sourceExe = app.exe;
    e->flags = flags;
    e->time = e->first = QDateTime::currentMSecsSinceEpoch();

    // the person's own rules (rules.h), with the page it came from when a browser says so
    QString site;
    if (!s.copyRules.isEmpty())
        site = rules::siteOf(m->data(QStringLiteral("application/x-qt-windows-mime;value=\"HTML Format\"")), m->hasText() ? m->text() : QString());
    auto ruled = [&](const QString& text) {
        rules::Outcome o;
        if (!s.copyRules.isEmpty()) o = rules::apply(s.copyRules, {app.exe, site, text});
        if (o.skip) emit left(tx("Left out by your rule “%1”.").arg(rules::whenText(s.copyRules[o.skippedBy], app.name)));
        e->tags = o.tags;
        if (o.pin) e->flags |= flag::Pinned;
        if (o.hide) {
            e->flags |= flag::Sensitive;
            e->why = ruleSecret();
        }
        return o;
    };

    // files first: Explorer also offers their names as text
    if (m->hasUrls()) {
        QStringList paths;
        for (const QUrl& u : m->urls())
            if (u.isLocalFile()) paths << QDir::toNativeSeparators(u.toLocalFile());
        if (!paths.isEmpty() && paths.size() == m->urls().size()) {
            if (!s.recordFiles) return;
            e->kind = Kind::Files;
            e->text = paths.join('\n');
            const rules::Outcome o = ruled(e->text);
            if (o.skip) return;
            e->hash = entry::hashText(e->text);
            emit kept(keep(e, o));
            return;
        }
    }
    // A picture, unless real text came with it (Word and Excel add a picture of the text). A browser's "Copy image" adds
    // the picture's address, which Qt also offers as text: that's only kept when the picture isn't.
    if (m->hasImage() && s.recordPictures && !m->hasFormat(QStringLiteral("text/plain"))) {
        if (const QImage img = qvariant_cast<QImage>(m->imageData()); !img.isNull()) {
            const rules::Outcome o = ruled({});
            if (!o.skip) keepPicture(img, app.name, app.exe, e->flags, o);
            return;
        }
    }
    if (m->hasText() && !m->text().isEmpty()) {
        QString text = m->text();
        if (text.size() > qsizetype(s.maxTextKB) * 1024) {
            emit left(tx("Left out: the text is longer than %1 KB.").arg(s.maxTextKB));
            return;
        }
        const rules::Outcome o = ruled(text);
        if (o.skip) return;
        if (s.secrets != "keep" && !e->sensitive()) {
            if (const QString why = sensitive::check(text); !why.isEmpty()) {
                if (s.secrets == "skip") {
                    emit left(tx("Left out: it looks like %1.").arg(why));
                    return;
                }
                e->flags |= flag::Sensitive;
                e->why = why;
            }
        }
        e->kind = entry::kindOfText(text);
        // a link without the parts that only track who clicked it, here and on the clipboard
        bool cleaned = false;
        if (e->kind == Kind::Link && s.cleanLinks && !e->sensitive()) {
            int gone = 0;
            const QString clean = textops::cleanLink(text, &gone);
            if (gone > 0) {
                text = clean;
                cleaned = true;
            }
        }
        if (!cleaned && s.recordFormatting && !o.plain && !e->sensitive() && m->hasHtml()) {
            const QString html = m->html();
            if (html.size() < text.size() * 8 + 65536) {
                e->html = html;
                e->flags |= flag::Formatted;
            }
        }
        e->text = std::move(text);
        e->hash = entry::hashText(e->text);
        const EntryPtr added = keep(e, o);
        if (cleaned) put(added, true);
        emit kept(added);
        return;
    }
    if (m->hasImage() && s.recordPictures) {  // with text that turned out empty
        if (const QImage img = qvariant_cast<QImage>(m->imageData()); !img.isNull()) {
            e->flags = flags;
            if (const rules::Outcome o = ruled({}); !o.skip) keepPicture(img, app.name, app.exe, e->flags, o);
        }
    }
}

QString Watcher::ruleSecret() { return tx("a secret (your rule)"); }

// into the history; when it was there already, what the rules give it is added to what it has
EntryPtr Watcher::keep(const EntryPtr& e, const rules::Outcome& o, const QByteArray& png) {
    const EntryPtr added = history_->add(e, png);
    if (added != e) {
        for (const QString& t : o.tags) history_->addTag({added->id}, t, true);
        if (o.pin && !added->pinned()) history_->setPinned({added->id}, true);
    }
    return added;
}

// a picture is made into a PNG and a thumbnail in another thread, then kept
void Watcher::keepPicture(const QImage& img, const QString& source, const QString& exe, quint32 flags, const rules::Outcome& o) {
    QPointer<Watcher> self(this);
    const int limit = settings().maxPictureMB;
    const qint64 at = QDateTime::currentMSecsSinceEpoch();
    QThreadPool::globalInstance()->start([self, img, source, exe, flags, limit, at, o] {
        QImage pic = img.hasAlphaChannel() ? img.convertToFormat(QImage::Format_ARGB32) : img.convertToFormat(QImage::Format_RGB32);
        const quint64 hash = entry::hashBytes(QByteArray::fromRawData(reinterpret_cast<const char*>(pic.constBits()), qsizetype(pic.sizeInBytes())));
        QByteArray png;
        {
            QBuffer b(&png);
            b.open(QIODevice::WriteOnly);
            QImageWriter w(&b, "png");
            w.setQuality(60);  // zlib level 3: quick, and still small (Qt reads "compression" as 0 to 100 now)
            w.write(pic);
        }
        QByteArray thumb;
        {
            const QImage small = pic.scaled(96, 96, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            QBuffer b(&thumb);
            b.open(QIODevice::WriteOnly);
            small.save(&b, "PNG");
        }
        QMetaObject::invokeMethod(qApp, [self, png, thumb, hash, size = pic.size(), source, exe, flags, limit, at, o] {
            if (!self) return;
            if (png.size() > qint64(limit) * 1024 * 1024) {
                emit self->left(tx("Left out: the picture is bigger than %1 MB.").arg(limit));
                return;
            }
            auto e = std::make_shared<Entry>();
            e->kind = Kind::Picture;
            e->flags = flags;
            e->time = e->first = at;
            e->source = source;
            e->sourceExe = exe;
            e->pictureSize = size;
            e->pictureBytes = png.size();
            e->thumb = thumb;
            e->hash = hash;
            e->tags = o.tags;
            if (e->sensitive()) e->why = ruleSecret();
            emit self->kept(self->keep(e, o, png));
        }, Qt::QueuedConnection);
    });
}

bool Watcher::putFiles(const QStringList& paths) {
    if (handsOff_ || paths.isEmpty()) return false;
    QList<QUrl> urls;
    for (const QString& p : paths) urls << QUrl::fromLocalFile(p);
    auto* m = new QMimeData;
    m->setUrls(urls);
    // copied, not moved, when they're pasted (Explorer asks)
    const char copy[4] = {1, 0, 0, 0};
    m->setData(QStringLiteral("application/x-qt-windows-mime;value=\"Preferred DropEffect\""), QByteArray(copy, 4));
    QGuiApplication::clipboard()->setMimeData(m);
    return true;
}

void Watcher::put(const EntryPtr& e, bool plain, std::function<void(bool)> done) {
    if (handsOff_) {
        if (done) done(false);
        return;
    }
    const bool secret = e->sensitive() || e->forgetOnce();  // not to stay anywhere after it's pasted
    const int clearAfter = settings().clearClipboardSec;
    auto finish = [secret, clearAfter, done](QMimeData* m) {
        if (secret) winsys::markPrivate(m);  // nor Windows' clipboard history, nor any other app that listens, keeps it
        QGuiApplication::clipboard()->setMimeData(m);
        const quint32 number = winsys::clipboardNumber();
        if (secret && clearAfter > 0)
            QTimer::singleShot(clearAfter * 1000, qApp, [number] {
                if (winsys::clipboardNumber() == number) QGuiApplication::clipboard()->clear();  // only if it's still there
            });
        if (done) done(true);
    };
    auto* m = new QMimeData;
    switch (e->kind) {
    case Kind::Text:
    case Kind::Link:
    case Kind::Color:
        m->setText(e->text);
        if (!plain && !e->html.isEmpty()) m->setHtml(e->html);
        finish(m);
        return;
    case Kind::Files: {
        QList<QUrl> urls;
        for (const QString& f : e->files()) urls << QUrl::fromLocalFile(f);
        if (!plain) m->setUrls(urls);
        m->setText(e->text);
        finish(m);
        return;
    }
    case Kind::Picture:
        history_->picture(e->id, this, [m, finish, done](const QByteArray& png) {
            QImage img;
            if (png.isEmpty() || !img.loadFromData(png, "PNG")) {
                delete m;
                if (done) done(false);
                return;
            }
            m->setImageData(img);  // Qt offers it as a bitmap and as PNG, with its transparency
            finish(m);
        });
        return;
    }
    delete m;
}
