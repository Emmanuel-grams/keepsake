// Keepsake's tests: encryption, the file format, the history on the disk, locking, import and export, and what
// counts as a secret. Run with: .\build.ps1 -Test
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QtTest>

#include <QApplication>
#include <QBuffer>
#include <QElapsedTimer>
#include <QPainter>
#include <QImage>
#include <QMimeData>
#include <QMenu>
#include <QPushButton>
#include <QLabel>
#include <QTextDocument>
#include <QToolButton>
#include <QToolTip>
#include <QComboBox>
#include <QListWidget>
#include <QScrollArea>
#include <QLineEdit>
#include <QVBoxLayout>

#include "crypto.h"
#include "dialogs.h"
#include "settingsdialog.h"
#include "widgets.h"
#include "theme.h"
#include "winsys.h"
#include "entry.h"
#include "history.h"
#include "keymap.h"
#include "mainwindow.h"
#include "watcher.h"
#include "qrcode.h"
#include "textops.h"
#include "historymodel.h"
#include "sensitive.h"
#include "settings.h"
#include "backup.h"
#include "crashreport.h"
#include "i18n.h"
#include "snippets.h"
#include "search.h"
#include "picturereader.h"
#include "quicklist.h"
#include "rules.h"
#include "screentext.h"
#include "pinkeys.h"
#include "whatsnew.h"
#include "version.h"
#include <QListView>
#include <QListWidget>
#include <QStackedWidget>
#include <QPlainTextEdit>
#include <QScrollBar>
#include "transfer.h"
#include "update.h"
#include "vault.h"
#include "winrt.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// after windows.h
#include <bcrypt.h>
#include <psapi.h>

namespace {
EntryPtr textEntry(const QString& s, qint64 time = 0) {
    auto e = std::make_shared<Entry>();
    e->kind = entry::kindOfText(s);
    e->text = s;
    e->hash = entry::hashText(s);
    e->time = time;
    e->first = time;
    e->source = "Tests";
    return e;
}

QStringList texts(const QList<EntryPtr>& items) {
    QStringList r;
    for (const EntryPtr& e : items) r << e->text;
    return r;
}

void writeFile(const QString& path, const QByteArray& data) {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
}
}  // namespace

class Tests : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;
    QString path(const QString& name) const { return dir_.filePath(name); }

private slots:
    void initTestCase() {
        QVERIFY(dir_.isValid());
        qputenv("EGCLIP_DATA", dir_.filePath("data").toUtf8());
        settings().eraseAtOnce = true;
        // EGCLIP_TEST_CRASHES=folder: Keepsake's own crash reports, for a test that fails now and then
        if (const QString f = qEnvironmentVariable("EGCLIP_TEST_CRASHES"); !f.isEmpty()) crash::install(f);
    }

    // ---------------------------------------------------------------- crypto
    void gcmRoundTrip() {
        const QByteArray key = crypto::random(crypto::KEY), nonce = crypto::random(crypto::NONCE);
        crypto::Gcm g(key);
        QVERIFY(g.valid());
        QByteArray sealed, plain;
        QVERIFY(g.seal(nonce, "extra", "hello, clipboard", &sealed));
        QCOMPARE(sealed.size(), 16 + crypto::TAG);
        QVERIFY(!sealed.contains("hello"));
        QVERIFY(g.open(nonce, "extra", sealed, &plain));
        QCOMPARE(plain, QByteArray("hello, clipboard"));
        // anything changed is noticed: the text, the extra data, the nonce
        QByteArray bad = sealed;
        bad[3] = char(bad[3] ^ 1);
        QVERIFY(!g.open(nonce, "extra", bad, &plain));
        QVERIFY(!g.open(nonce, "other", sealed, &plain));
        QVERIFY(!g.open(crypto::random(crypto::NONCE), "extra", sealed, &plain));
        crypto::Gcm other(crypto::random(crypto::KEY));
        QVERIFY(!other.open(nonce, "extra", sealed, &plain));
    }

    void deriveIsStable() {
        const QByteArray salt = crypto::random(16);
        const QByteArray a = crypto::derive("correct horse", salt, 1000), b = crypto::derive("correct horse", salt, 1000);
        QCOMPARE(a.size(), crypto::KEY);
        QCOMPARE(a, b);
        QVERIFY(crypto::derive("correct horse", crypto::random(16), 1000) != a);
        QVERIFY(crypto::derive("correct hors", salt, 1000) != a);
        QCOMPARE(crypto::sha256("abc").toHex(), QByteArray("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    }

    void accountProtection() {
        const QByteArray secret = crypto::random(32), entropy = crypto::random(16);
        const QByteArray blob = crypto::protectForAccount(secret, entropy);
        QVERIFY(!blob.isEmpty());
        QByteArray back;
        QVERIFY(crypto::unprotectForAccount(blob, entropy, &back));
        QCOMPARE(back, secret);
        QVERIFY(!crypto::unprotectForAccount(blob, crypto::random(16), &back));
    }

    // the published test vectors: what the RFCs say, byte for byte
    void blake2bVectors() {
        QCOMPARE(crypto::blake2b("abc").toHex(), QByteArray("ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d17d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923"));
        QCOMPARE(crypto::blake2b({}).toHex(), QByteArray("786a02f742015903c6c6fd852552d272912f4740e15847618a86e217f71f5419d25e1031afee585313896444934eb04b903a685b1448b755d56f701afe9be2ce"));
        QCOMPARE(crypto::blake2b(QByteArray(128, 0)).toHex(), QByteArray("865939e120e6805438478841afb739ae4250cf372653078a065cdcfffca4caf798e6d462b65d658fc165782640eded70963449ae1500fb0f24981d7727e22c41"));
        QByteArray twice;
        for (int i = 0; i < 512; ++i) twice.append(char(i & 0xff));
        QCOMPARE(crypto::blake2b(twice).toHex(), QByteArray("c59ab1095ca4579525338b6b74689ff234bc3fe9765fe26dfb04ddceaee0ab84dfd8967594cb261fcd88687f4454d80f718116c1b3c32f9f7e169357468cbe67"));
        QCOMPARE(crypto::blake2b("abc", 32).toHex(), QByteArray("bddd813c634239723171ef3fee98579b94964e3bb1cb3e427262c8c068d52319"));
    }

    void argon2idVector() {
        // RFC 9106, 5.3
        const QByteArray tag = crypto::argon2id(QByteArray(32, 1), QByteArray(16, 2), 3, 32, 4, 32, QByteArray(8, 3), QByteArray(12, 4));
        QCOMPARE(tag.toHex(), QByteArray("0d640df58d78766c08c037a34a8b53c9d01ef0452d75b65eb52520e96b01e659"));
        // what Keepsake uses: 128 MB, and different for every salt and password
        QElapsedTimer t;
        t.start();
        const QByteArray salt = crypto::random(16);
        const QByteArray a = crypto::argon2id("correct horse", salt, crypto::ARGON_PASSES, crypto::ARGON_MEMORY, crypto::ARGON_LANES, 32);
        qInfo("Argon2id, %u MB, %u passes: %lld ms", crypto::ARGON_MEMORY / 1024, crypto::ARGON_PASSES, t.elapsed());
        QCOMPARE(a.size(), 32);
        QCOMPARE(crypto::argon2id("correct horse", salt, crypto::ARGON_PASSES, crypto::ARGON_MEMORY, crypto::ARGON_LANES, 32), a);
        QVERIFY(crypto::argon2id("correct horsf", salt, crypto::ARGON_PASSES, crypto::ARGON_MEMORY, crypto::ARGON_LANES, 32) != a);
        QVERIFY(crypto::argon2id("correct horse", crypto::random(16), crypto::ARGON_PASSES, crypto::ARGON_MEMORY, crypto::ARGON_LANES, 32) != a);
    }

    void chachaVectors() {
        auto hex = [](const char* s) { return QByteArray::fromHex(s); };
        // RFC 8439, 2.3.2: one block of key stream
        QByteArray key;
        for (int i = 0; i < 32; ++i) key.append(char(i));
        QByteArray block(64, 0);
        crypto::chacha20(key, 1, hex("000000090000004a00000000"), reinterpret_cast<unsigned char*>(block.data()), 64);
        QCOMPARE(block.toHex(), QByteArray("10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4ed2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e"));
        // 2.5.2: Poly1305
        QCOMPARE(crypto::poly1305(hex("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b"), "Cryptographic Forum Research Group").toHex(),
                 QByteArray("a8061dc1305136c6c22b8baf0c0127a9"));
        // 2.8.2: the whole AEAD
        QByteArray k2;
        for (int i = 0x80; i < 0xa0; ++i) k2.append(char(i));
        crypto::ChaCha c;
        QVERIFY(c.setKey(k2));
        const QByteArray plain = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
        QByteArray sealed, back;
        QVERIFY(c.seal(hex("070000004041424344454647"), hex("50515253c0c1c2c3c4c5c6c7"), plain, &sealed));
        QCOMPARE(sealed.right(16).toHex(), QByteArray("1ae10b594f09e26a7e902ecbd0600691"));
        QCOMPARE(sealed.left(plain.size()).toHex(),
                 QByteArray("d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b"
                            "8c9803aee328091b58fab324e4fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b6116"));
        QVERIFY(c.open(hex("070000004041424344454647"), hex("50515253c0c1c2c3c4c5c6c7"), sealed, &back));
        QCOMPARE(back, plain);
        sealed[5] = char(sealed[5] ^ 1);
        QVERIFY(!c.open(hex("070000004041424344454647"), hex("50515253c0c1c2c3c4c5c6c7"), sealed, &back));
    }

    // where this Windows has ChaCha20-Poly1305 of its own, both must agree, for every length
    void chachaAgreesWithWindows() {
        BCRYPT_ALG_HANDLE alg = nullptr;
        if (BCryptOpenAlgorithmProvider(&alg, L"CHACHA20_POLY1305", nullptr, 0) < 0) QSKIP("This Windows has no ChaCha20-Poly1305 of its own");
        for (int n : {0, 1, 15, 16, 17, 63, 64, 65, 200, 1000, 4097}) {
            const QByteArray key = crypto::random(32), nonce = crypto::random(12), aad = crypto::random(n % 37), plain = crypto::random(n);
            crypto::ChaCha mine;
            QVERIFY(mine.setKey(key));
            QByteArray ours;
            QVERIFY(mine.seal(nonce, aad, plain, &ours));
            BCRYPT_KEY_HANDLE h = nullptr;
            QVERIFY(BCryptGenerateSymmetricKey(alg, &h, nullptr, 0, PUCHAR(key.constData()), 32, 0) >= 0);
            QByteArray theirs(n, 0), tag(16, 0);
            BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
            BCRYPT_INIT_AUTH_MODE_INFO(info);
            info.pbNonce = PUCHAR(nonce.constData());
            info.cbNonce = 12;
            info.pbAuthData = PUCHAR(aad.constData());
            info.cbAuthData = ULONG(aad.size());
            info.pbTag = PUCHAR(tag.data());
            info.cbTag = 16;
            ULONG got = 0;
            QVERIFY(BCryptEncrypt(h, PUCHAR(plain.constData()), ULONG(n), &info, nullptr, 0, PUCHAR(theirs.data()), ULONG(n), &got, 0) >= 0);
            BCryptDestroyKey(h);
            QCOMPARE(ours, theirs + tag);
        }
        BCryptCloseAlgorithmProvider(alg, 0);
    }

    void twoLayers() {
        const QByteArray keys = crypto::random(crypto::Cascade::KEYS);
        crypto::Cascade c;
        QVERIFY(c.setKeys(keys));
        QByteArray sealed, plain;
        QVERIFY(c.seal("where", "the secret text", &sealed));
        QCOMPARE(sealed.size(), 15 + crypto::Cascade::OVERHEAD);
        QVERIFY(c.open("where", sealed, &plain));
        QCOMPARE(plain, QByteArray("the secret text"));
        // taking off the outer layer leaves the inner one: still nothing readable
        crypto::ChaCha outer;
        QVERIFY(outer.setKey(keys.mid(32)));
        QByteArray inner;
        QVERIFY(outer.open(sealed.mid(12, 12), "where", sealed.mid(24), &inner));
        QVERIFY(!inner.contains("secret"));
        // and either key alone is no use
        crypto::Cascade wrongInner, wrongOuter;
        QVERIFY(wrongInner.setKeys(crypto::random(32) + keys.mid(32)));
        QVERIFY(wrongOuter.setKeys(keys.left(32) + crypto::random(32)));
        QVERIFY(!wrongInner.open("where", sealed, &plain));
        QVERIFY(!wrongOuter.open("where", sealed, &plain));
        // anything changed anywhere is noticed
        for (int i = 0; i < sealed.size(); i += 7) {
            QByteArray bad = sealed;
            bad[i] = char(bad[i] ^ 0x10);
            QVERIFY(!c.open("where", bad, &plain));
        }
        QVERIFY(!c.open("elsewhere", sealed, &plain));

        crypto::Hidden kept;
        kept.set(keys);
        QCOMPARE(kept.get(), keys);
        kept.clear();
        QVERIFY(kept.get().isEmpty());
    }

    // ---------------------------------------------------------------- the file format
    void vaultWithPassword() {
        const QString p = path("password.keepsake");
        {
            QSaveFile out(p);
            QVERIFY(out.open(QIODevice::WriteOnly));
            vault::File f;
            QCOMPARE(f.create(&out, vault::Purpose::Export, vault::Lock::Password, "pass word 1"), vault::Status::Ok);
            for (const char* s : {"one", "two", "three"}) QVERIFY(f.append(s));
            QVERIFY(out.commit());
        }
        QByteArray raw;
        {
            QFile f(p);
            QVERIFY(f.open(QIODevice::ReadOnly));
            raw = f.readAll();
        }
        QVERIFY(raw.startsWith(vault::magic()));
        QVERIFY(!raw.contains("three"));  // nothing readable inside

        vault::Header h;
        QCOMPARE(vault::File::peek(p, &h), vault::Status::Ok);
        QCOMPARE(h.purpose, vault::Purpose::Export);
        QCOMPARE(h.lock, vault::Lock::Password);
        QCOMPARE(h.version, vault::VERSION);
        QCOMPARE(h.suite, quint8(2));
        QCOMPARE(h.kdf, vault::Kdf::Argon2id);
        QCOMPARE(h.memory, crypto::ARGON_MEMORY);

        vault::File f;
        QCOMPARE(f.open(p), vault::Status::NeedPassword);
        QCOMPARE(f.open(p, "wrong"), vault::Status::WrongPassword);
        QCOMPARE(f.open(p, "pass word 1"), vault::Status::Ok);
        QVERIFY(!f.outdated());
        QByteArray plain;
        QStringList got;
        while (f.next(&plain)) got << QString::fromUtf8(plain);
        QCOMPARE(got, QStringList({"one", "two", "three"}));
        QVERIFY(!f.damaged());
    }

    // files of Keepsake 1.0 (one layer, PBKDF2) still open
    void vaultVersionOne() {
        const QString p = path("old.keepsake");
        {
            QSaveFile out(p);
            QVERIFY(out.open(QIODevice::WriteOnly));
            vault::File f;
            QCOMPARE(f.create(&out, vault::Purpose::Export, vault::Lock::Both, "old password", nullptr, 1), vault::Status::Ok);
            QVERIFY(f.append("from before"));
            QVERIFY(out.commit());
        }
        vault::Header h;
        QCOMPARE(vault::File::peek(p, &h), vault::Status::Ok);
        QCOMPARE(h.version, quint16(1));
        QCOMPARE(h.kdf, vault::Kdf::Pbkdf2);
        vault::File f;
        QCOMPARE(f.open(p, "not it"), vault::Status::WrongPassword);
        QCOMPARE(f.open(p, "old password"), vault::Status::Ok);
        QVERIFY(f.outdated());
        QByteArray plain;
        QVERIFY(f.next(&plain));
        QCOMPARE(plain, QByteArray("from before"));
        QVERIFY(!f.next(&plain));
        QVERIFY(!f.damaged());
    }

    void vaultNoticesTampering() {
        const QString p = path("tamper.keepsake");
        {
            QSaveFile out(p);
            QVERIFY(out.open(QIODevice::WriteOnly));
            vault::File f;
            QCOMPARE(f.create(&out, vault::Purpose::Export, vault::Lock::Account), vault::Status::Ok);
            QVERIFY(f.append("first record"));
            QVERIFY(f.append("second record"));
            QVERIFY(out.commit());
        }
        QFile file(p);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QByteArray all = file.readAll();
        all[all.size() - 20] = char(all[all.size() - 20] ^ 0x40);  // a bit in the last record
        file.seek(0);
        file.write(all);
        file.close();

        vault::File f;
        QCOMPARE(f.open(p), vault::Status::Ok);  // the Windows account opens it without a password
        QByteArray plain;
        QVERIFY(f.next(&plain));
        QCOMPARE(plain, QByteArray("first record"));
        QVERIFY(!f.next(&plain));
        QVERIFY(f.damaged());

        writeFile(path("other.keepsake"), "this is not a vault at all, just some text");
        vault::File g;
        QCOMPARE(g.open(path("other.keepsake")), vault::Status::NotOurs);
        QCOMPARE(g.open(path("missing.keepsake")), vault::Status::Missing);
    }

    // ---------------------------------------------------------------- the history on the disk
    void historyKeepsWhatIsCopied() {
        const QString p = path("h1.egvault");
        {
            History h(p);
            h.open();
            QTRY_COMPARE(h.state(), History::State::Ready);
            h.add(textEntry("first"));
            h.add(textEntry("https://example.com/page"));
            const EntryPtr third = h.add(textEntry("#ff7a3d"));
            QCOMPARE(third->kind, Kind::Color);
            QCOMPARE(h.items().size(), 3);
            QCOMPARE(h.items().first()->text, QString("#ff7a3d"));
            h.add(textEntry("first"));  // again: to the top, not twice
            QCOMPARE(h.items().size(), 3);
            QCOMPARE(h.items().first()->text, QString("first"));
            QCOMPARE(h.items().first()->uses, 2);
            h.setPinned({h.items().last()->id}, true);
            h.remove({h.find(third->id)->id});
            QCOMPARE(h.items().size(), 2);
            QVERIFY(h.undoRemove());
            QCOMPARE(h.items().size(), 3);
            h.remove({third->id});
            h.commitRemovals();
        }
        History again(p);
        again.open();
        QTRY_COMPARE(again.state(), History::State::Ready);
        QCOMPARE(texts(again.items()), QStringList({"first", "https://example.com/page"}));
        QVERIFY(again.items().last()->pinned());
        QCOMPARE(again.items().first()->uses, 2);
        QCOMPARE(again.lock(), vault::Lock::Account);
    }

    void historyWithPassword() {
        const QString p = path("h2.egvault");
        {
            History h(p);
            h.open();
            QTRY_COMPARE_WITH_TIMEOUT(h.state(), History::State::Ready, 30000);  // Argon2, on a busy PC too
            h.add(textEntry("kept under a password"));
            bool done = false, ok = false;
            h.setPassword("a good password", [&](bool r) {
                done = true;
                ok = r;
            });
            QTRY_VERIFY(done);
            QVERIFY(ok);
            QVERIFY(h.hasPassword());

            // locked again: the list leaves memory, and comes back with the password
            h.relock();
            QCOMPARE(h.state(), History::State::Locked);
            QVERIFY(h.items().isEmpty());
            h.add(textEntry("copied while locked"));
            QCOMPARE(h.waiting(), 1);
            QSignalSpy failed(&h, &History::unlockFailed);
            h.unlock("not it");
            QTRY_COMPARE(failed.count(), 1);
            QCOMPARE(h.state(), History::State::Locked);
            h.unlock("a good password");
            QTRY_COMPARE_WITH_TIMEOUT(h.state(), History::State::Ready, 30000);  // Argon2, on a busy PC too
            QCOMPARE(texts(h.items()), QStringList({"copied while locked", "kept under a password"}));

            bool checked = false, right = true;
            h.checkPassword("wrong", &h, [&](bool r) {
                checked = true;
                right = r;
            });
            QTRY_VERIFY(checked);
            QVERIFY(!right);
        }
        QFile raw(p);
        QVERIFY(raw.open(QIODevice::ReadOnly));
        QVERIFY(!raw.readAll().contains("password"));
        raw.close();

        History again(p);
        again.open();
        QTRY_COMPARE(again.state(), History::State::Locked);
        again.unlock("a good password");
        QTRY_COMPARE(again.state(), History::State::Ready);
        QCOMPARE(again.items().size(), 2);

        // and back to the Windows account alone
        bool done = false;
        again.setPassword({}, [&](bool) { done = true; });
        QTRY_VERIFY(done);
        QCOMPARE(again.lock(), vault::Lock::Account);
    }

    // a history of Keepsake 1.0 opens, and is written anew with both layers and Argon2id at once
    void historyUpgrades() {
        QTemporaryDir d;
        const QString p = d.filePath("history.egvault");
        {
            QSaveFile out(p);
            QVERIFY(out.open(QIODevice::WriteOnly));
            vault::File f;
            QCOMPARE(f.create(&out, vault::Purpose::History, vault::Lock::Both, "old one", nullptr, 1), vault::Status::Ok);
            const EntryPtr e = textEntry("from version one", 1700000000000);
            e->id = 1;
            QVERIFY(f.append(QByteArray(1, char(vault::Add)) + e->save()));
            QVERIFY(out.commit());
        }
        {
            History h(p);
            h.open();
            QTRY_COMPARE(h.state(), History::State::Locked);
            h.unlock("old one");
            QTRY_COMPARE_WITH_TIMEOUT(h.state(), History::State::Ready, 30000);  // Argon2, on a busy PC too
            QCOMPARE(texts(h.items()), QStringList({"from version one"}));
            QCOMPARE(h.items().first()->time, qint64(1700000000000));
            vault::Header head;
            QCOMPARE(vault::File::peek(p, &head), vault::Status::Ok);
            QCOMPARE(head.version, vault::VERSION);
            QCOMPARE(head.kdf, vault::Kdf::Argon2id);
            QCOMPARE(head.lock, vault::Lock::Both);
            h.add(textEntry("after the upgrade"));
        }
        History again(p);
        again.open();
        QTRY_COMPARE(again.state(), History::State::Locked);
        again.unlock("old one");
        QTRY_COMPARE(again.state(), History::State::Ready);
        QCOMPARE(texts(again.items()), QStringList({"after the upgrade", "from version one"}));
    }

    // a history with a password, locked: what resetPassword() starts from
    void lockedHistory(History& h, const QString& password) {
        h.open();
        QTRY_COMPARE_WITH_TIMEOUT(h.state(), History::State::Ready, 30000);  // Argon2, on a busy PC too
        h.add(textEntry("an old secret"));
        bool done = false;
        h.setPassword(password, [&](bool) { done = true; });
        QTRY_VERIFY(done);
        h.relock();
        QCOMPARE(h.state(), History::State::Locked);
    }

    // forgot the password, and the old history is kept: locked with the old password, and only that one opens it
    void resetKeepsTheOldOneLocked() {
        QTemporaryDir d;
        const QString p = d.filePath("history.egvault");
        History h(p);
        lockedHistory(h, "old password");
        h.add(textEntry("copied while locked"));
        bool done = false, ok = false;
        h.resetPassword("new password", false, [&](bool r) {
            done = true;
            ok = r;
        });
        QTRY_VERIFY(done);
        QVERIFY(ok);
        QCOMPARE(h.state(), History::State::Ready);
        QVERIFY(h.hasPassword());
        QCOMPARE(texts(h.items()), QStringList({"copied while locked"}));  // nothing of the old one

        const QStringList sealed = h.sealed();
        QCOMPARE(sealed.size(), 1);
        QVERIFY(History::isSealed(sealed.first()));
        QCOMPARE(transfer::read(sealed.first(), "new password").status, vault::Status::WrongPassword);
        QCOMPARE(transfer::read(sealed.first()).status, vault::Status::NeedPassword);
        const transfer::Loaded old = transfer::read(sealed.first(), "old password");
        QCOMPARE(old.status, vault::Status::Ok);
        QCOMPARE(texts(old.items), QStringList({"an old secret"}));

        // and the new history opens with the new password only
        h.relock();
        QSignalSpy failed(&h, &History::unlockFailed);
        h.unlock("old password");
        QTRY_COMPARE(failed.count(), 1);
        h.unlock("new password");
        QTRY_COMPARE(h.state(), History::State::Ready);
        h.importItems(old.items, old.pictures);
        QCOMPARE(texts(h.items()), QStringList({"copied while locked", "an old secret"}));
    }

    // or it is erased: nothing of it is left, not even for the old password
    void resetErasesTheOldOne() {
        QTemporaryDir d;
        const QString p = d.filePath("history.egvault");
        History h(p);
        lockedHistory(h, "old password");
        bool done = false, ok = false;
        h.resetPassword("new password", true, [&](bool r) {
            done = true;
            ok = r;
        });
        QTRY_VERIFY(done);
        QVERIFY(ok);
        QCOMPARE(h.state(), History::State::Ready);
        QVERIFY(h.items().isEmpty());
        QVERIFY(h.sealed().isEmpty());
        QCOMPARE(QDir(d.path()).entryList(QDir::Files), QStringList({"history.egvault"}));
        QCOMPARE(transfer::read(p, "old password").status, vault::Status::WrongPassword);
        QCOMPARE(transfer::read(p, "new password").status, vault::Status::Ok);

        // and with no new password, the Windows account alone (after too many wrong passwords)
        h.relock();
        done = false;
        h.resetPassword({}, true, [&](bool r) {
            done = true;
            ok = r;
        });
        QTRY_VERIFY(done);
        QVERIFY(ok);
        QCOMPARE(h.lock(), vault::Lock::Account);
        QCOMPARE(h.state(), History::State::Ready);
    }

    void exportWithoutPassword() {
        const QString p = path("h5.egvault"), out = path("open.keepsake");
        History h(p);
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        h.add(textEntry("anyone can open this"));
        bool done = false;
        vault::Status status = vault::Status::CantWrite;
        h.exportTo(out, vault::Lock::Open, {}, h.items(), true, &h, [&](vault::Status s) {
            done = true;
            status = s;
        });
        QTRY_VERIFY(done);
        QCOMPARE(status, vault::Status::Ok);
        vault::Header head;
        QCOMPARE(vault::File::peek(out, &head), vault::Status::Ok);
        QCOMPARE(head.lock, vault::Lock::Open);
        const transfer::Loaded l = transfer::read(out);  // no password asked
        QCOMPARE(l.status, vault::Status::Ok);
        QCOMPARE(l.items.size(), 1);
        QCOMPARE(l.items.first()->text, QString("anyone can open this"));

        // a history never goes without a lock: it isn't written so, and a file that says so is taken for a damaged one
        QSaveFile f(path("open.egvault"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        vault::File v;
        QCOMPARE(v.create(&f, vault::Purpose::History, vault::Lock::Open), vault::Status::CantWrite);
        f.cancelWriting();
        QFile raw(out);
        QVERIFY(raw.open(QIODevice::ReadOnly));
        QByteArray bytes = raw.readAll();
        raw.close();
        bytes[vault::magic().size() + 2] = char(vault::Purpose::History);  // the purpose, after the version
        const QString changed = path("open-history.egvault");
        QFile w(changed);
        QVERIFY(w.open(QIODevice::WriteOnly));
        w.write(bytes);
        w.close();
        QCOMPARE(vault::File::peek(changed, &head), vault::Status::Damaged);
    }

    // ---------------------------------------------------------------- keys
    void keysCanBeChanged() {
        Settings& s = settings();
        const Settings was = s;
        s.keys.clear();
        QCOMPARE(keymap::of("pin"), QKeySequence("Ctrl+P"));
        QVERIFY(!keymap::changed("pin"));
        keymap::set("pin", QKeySequence("Ctrl+K"));
        QVERIFY(keymap::changed("pin"));
        QCOMPARE(keymap::text("pin"), QString("Ctrl+K"));
        keymap::set("pin", QKeySequence("Ctrl+P"));  // its own again: nothing is kept for it
        QVERIFY(!s.keys.contains("pin"));
        keymap::set("pin", {});
        QVERIFY(keymap::of("pin").isEmpty());
        QVERIFY(keymap::changed("pin"));
        QCOMPARE(keymap::text("paste"), QString("Enter"));
        QCOMPARE(keymap::text("open"), QString("Win+Alt+V"));

        // who has a key already
        QCOMPARE(keymap::owner("search", QKeySequence("Ctrl+L")), QString("lock"));
        QCOMPARE(keymap::owner("search", QKeySequence("Ctrl+5")), QString("first"));  // Ctrl with a number: one of the first nine
        QCOMPARE(keymap::owner("first", QKeySequence("Ctrl+Alt+1")), QString());
        QCOMPARE(keymap::owner("lock", QKeySequence("Meta+Alt+V")), QString("open"));
        QCOMPARE(keymap::owner("lock", QKeySequence("Ctrl+K")), QString());
        QCOMPARE(keymap::owner("lock", QKeySequence()), QString());

        // keys that can't be: for typing, moving, copying, or Windows'
        for (const char* k : {"A", "Shift+A", "Ctrl+C", "Ctrl+V", "Down", "Tab", "Alt+F4", "Ctrl+Esc", "Meta+K"})
            QVERIFY2(!keymap::problem("search", QKeySequence(QString::fromLatin1(k))).isEmpty(), k);
        for (const char* k : {"F3", "Ctrl+K", "Alt+S", "Ctrl+Shift+C", "Esc", "Del"})
            QVERIFY2(keymap::problem("search", QKeySequence(QString::fromLatin1(k))).isEmpty(), k);
        QVERIFY(!keymap::problem("open", QKeySequence("F9")).isEmpty());  // anywhere: only with Win, Ctrl or Alt
        QVERIFY(!keymap::problem("open", QKeySequence("Meta+L")).isEmpty());
        QVERIFY(keymap::problem("open", QKeySequence("Ctrl+Alt+K")).isEmpty());
        QVERIFY(!keymap::problem("first", QKeySequence("Shift+1")).isEmpty());
        QVERIFY(keymap::problem("first", QKeySequence("Alt+1")).isEmpty());

        // the first nine, with Alt
        keymap::set("first", QKeySequence("Alt+1"));
        QCOMPARE(keymap::firstMods(), Qt::KeyboardModifiers(Qt::AltModifier));
        QCOMPARE(keymap::firstHold(), Qt::Key_Alt);
        QCOMPARE(keymap::text("first"), QString("Alt+1…9"));

        // what's pressed
        QKeyEvent pad(QEvent::KeyPress, Qt::Key_Enter, Qt::KeypadModifier);
        QVERIFY(keymap::matches("paste", &pad));  // the number pad's Enter as well
        QKeyEvent shiftEnter(QEvent::KeyPress, Qt::Key_Return, Qt::ShiftModifier);
        QVERIFY(keymap::matches("plain", &shiftEnter));
        QVERIFY(!keymap::matches("paste", &shiftEnter));

        // kept in settings.ini
        s.save();
        Settings again;
        again.load();
        QCOMPARE(again.keys.value("first"), QString("Alt+1"));
        QVERIFY(again.keys.contains("pin") && again.keys.value("pin").isEmpty());
        s = was;
        s.save();
    }

    // the export's list: what's ticked at first, the buttons that tick, and what a file of each kind leaves out
    void exportDialogTicks() {
        History h(path("h6.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        for (const char* s : {"pinned one", "for work", "for code"}) h.add(textEntry(s));
        EntryPtr secret = textEntry("hidden one");
        secret->flags |= flag::Sensitive;
        h.add(secret);
        auto idOf = [&](const QString& t) {
            for (const EntryPtr& e : h.items())
                if (e->text == t) return e->id;
            return quint64(0);
        };
        h.setPinned({idOf("pinned one")}, true);
        h.addTag({idOf("for work")}, "work", true);
        h.addTag({idOf("for code")}, "code", true);
        auto texts = [](const QList<EntryPtr>& l) {
            QStringList r;
            for (const EntryPtr& e : l) r << e->text;
            r.sort();
            return r;
        };
        // in the dialog, once it's up: a button by its name, a choice by its id, the main button by its words
        auto press = [](const QStringList& steps) {
            QTimer::singleShot(0, [steps] {
                QWidget* d = QApplication::activeModalWidget();
                QVERIFY(d);
                for (const QString& s : steps) {
                    bool done = false;
                    for (QToolButton* b : d->findChildren<QToolButton*>())
                        if (!done && (b->accessibleName() == s || b->property("id").toString() == s)) {
                            b->click();
                            done = true;
                        }
                    for (QMenu* m : d->findChildren<QMenu*>())
                        for (QAction* a : m->actions())
                            if (!done && a->data().toString() == s) {
                                a->trigger();
                                done = true;
                            }
                    for (QPushButton* b : d->findChildren<QPushButton*>())
                        if (!done && b->text() == s) {
                            QVERIFY2(b->isEnabled(), qPrintable(s));
                            b->click();
                            done = true;
                        }
                    QVERIFY2(done, qPrintable(s));
                }
            });
        };
        const QString lockWas = settings().exportLock, formatWas = settings().exportFormat;
        settings().exportFormat = "keepsake";

        // no password: the pinned one left out by its button, the hidden one by itself
        ExportChoice c;
        press({"Leave out pinned", "open", "Export without password…"});
        QVERIFY(askExport(nullptr, h.items(), {}, &c));
        QCOMPARE(c.lock, vault::Lock::Open);
        QVERIFY(c.password.isEmpty());
        QCOMPARE(texts(c.items), QStringList({"for code", "for work"}));

        // only one tag, as JSON
        press({"work", "json", "Export…"});
        QVERIFY(askExport(nullptr, h.items(), {}, &c));
        QCOMPARE(c.format, ExportChoice::Json);
        QCOMPARE(texts(c.items), QStringList({"for work"}));

        // from the item's menu: only that one ticked; only this account can open it, and the hidden one may go in
        EntryPtr hidden;
        for (const EntryPtr& e : h.items())
            if (e->sensitive()) hidden = e;
        press({"keepsake", "account", "Export…"});
        QVERIFY(askExport(nullptr, h.items(), {hidden}, &c));
        QCOMPARE(c.lock, vault::Lock::Account);
        QCOMPARE(texts(c.items), QStringList({"hidden one"}));

        // nothing ticked: nothing to export
        press({"None", "Cancel"});
        QVERIFY(!askExport(nullptr, h.items(), {}, &c));
        settings().exportLock = lockWas;
        settings().exportFormat = formatWas;
    }

    // Settings › Keys: a key that another one has moves when the person says so, and they all come back
    void keysPage() {
        History h(path("h7.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        Host host;
        settings().keys.clear();
        SettingsPage page(&h, &host);
        KeyField* pin = nullptr;
        for (KeyField* f : page.findChildren<KeyField*>())
            if (f->accessibleName() == "Pin or unpin") pin = f;
        QVERIFY(pin);
        emit pin->picked(QKeySequence("Ctrl+K"));
        QCOMPARE(keymap::of("pin"), QKeySequence("Ctrl+K"));
        QCOMPARE(pin->keys(), QKeySequence("Ctrl+K"));
        emit pin->picked(QKeySequence("A"));  // for typing: not taken
        QCOMPARE(keymap::of("pin"), QKeySequence("Ctrl+K"));
        QTimer::singleShot(0, [] {  // Ctrl+L locks: "Use it here"
            QWidget* d = QApplication::activeModalWidget();
            QVERIFY(d);
            for (QPushButton* b : d->findChildren<QPushButton*>())
                if (b->text() == "Use it here") b->click();
        });
        emit pin->picked(QKeySequence("Ctrl+L"));
        QCOMPARE(keymap::of("pin"), QKeySequence("Ctrl+L"));
        QVERIFY(keymap::of("lock").isEmpty());
        QPushButton* reset = nullptr;
        for (QPushButton* b : page.findChildren<QPushButton*>())
            if (b->text() == "Reset all keys") reset = b;
        QVERIFY(reset && reset->isEnabled());
        reset->click();
        QCOMPARE(keymap::of("pin"), QKeySequence("Ctrl+P"));
        QCOMPARE(keymap::of("lock"), QKeySequence("Ctrl+L"));
        QVERIFY(settings().keys.isEmpty());
        QVERIFY(!reset->isEnabled());
    }

    void exportAndImportEgclip() {
        const QString p = path("h3.egvault"), out = path("export.keepsake");
        History h(p);
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        const qint64 t1 = QDateTime(QDate(2024, 3, 5), QTime(14, 30), QTimeZone::UTC).toMSecsSinceEpoch();
        h.add(textEntry("from March", t1));
        h.add(textEntry("from today"));
        bool done = false;
        vault::Status status = vault::Status::CantWrite;
        h.exportTo(out, vault::Lock::Password, "export pw", h.items(), true, &h, [&](vault::Status s) {
            done = true;
            status = s;
        });
        QTRY_VERIFY(done);
        QCOMPARE(status, vault::Status::Ok);

        transfer::Loaded l = transfer::read(out);
        QCOMPARE(l.status, vault::Status::NeedPassword);
        l = transfer::read(out, "nope");
        QCOMPARE(l.status, vault::Status::WrongPassword);
        l = transfer::read(out, "export pw");
        QCOMPARE(l.status, vault::Status::Ok);
        QCOMPARE(l.items.size(), 2);
        bool found = false;
        for (const EntryPtr& e : l.items)
            if (e->text == "from March") found = e->time == t1;
        QVERIFY(found);  // with its date and time

        // into another history: what is there already isn't there twice
        History other(path("h4.egvault"));
        other.open();
        QTRY_COMPARE(other.state(), History::State::Ready);
        other.add(textEntry("from today"));
        const History::Imported r = other.importItems(l.items, l.pictures);
        QCOMPARE(r.added, 1);
        QCOMPARE(r.same, 1);
        QCOMPARE(other.items().size(), 2);
        QVERIFY(other.find(r.ids.first())->flags & flag::Imported);
        QCOMPARE(other.items().last()->time, t1);  // older, so further down
    }

    // ---------------------------------------------------------------- plain files, with their times
    void importJson() {
        QJsonArray a;
        a.append(QJsonObject{{"text", "json one"}, {"timestamp", "2023-11-02T08:15:00Z"}, {"pinned", true}});
        a.append(QJsonObject{{"content", "json two"}, {"time", 1700000000}});
        writeFile(path("in.json"), QJsonDocument(QJsonObject{{"items", a}}).toJson());
        const transfer::Loaded l = transfer::read(path("in.json"));
        QCOMPARE(l.items.size(), 2);
        QCOMPARE(l.items[0]->text, QString("json one"));
        QCOMPARE(l.items[0]->time, QDateTime(QDate(2023, 11, 2), QTime(8, 15), QTimeZone::UTC).toMSecsSinceEpoch());
        QVERIFY(l.items[0]->pinned());
        QCOMPARE(l.items[1]->time, 1700000000000ll);
    }

    void importCsv() {
        writeFile(path("in.csv"), "\xEF\xBB\xBFtime,text,app\n2022-01-15 09:00:00,\"hello, \"\"world\"\"\",Notepad\n2022-01-16 10:30,\"two\nlines\",Word\n");
        const transfer::Loaded l = transfer::read(path("in.csv"));
        QCOMPARE(l.items.size(), 2);
        QCOMPARE(l.items[0]->text, QString("hello, \"world\""));
        QCOMPARE(l.items[0]->source, QString("Notepad"));
        QCOMPARE(QDateTime::fromMSecsSinceEpoch(l.items[0]->time).date(), QDate(2022, 1, 15));
        QCOMPARE(l.items[1]->text, QString("two\nlines"));
    }

    void importText() {
        writeFile(path("in.txt"), "[2021-06-01 12:00:00] stamped line\nplain line\n2021-06-02T13:45:00Z\ttab separated\n");
        const transfer::Loaded l = transfer::read(path("in.txt"));
        QCOMPARE(l.items.size(), 3);
        QCOMPARE(l.items[0]->text, QString("stamped line"));
        QCOMPARE(QDateTime::fromMSecsSinceEpoch(l.items[0]->time).date(), QDate(2021, 6, 1));
        QCOMPARE(l.items[1]->text, QString("plain line"));
        QCOMPARE(l.items[2]->text, QString("tab separated"));
        QCOMPARE(l.items[2]->time, QDateTime(QDate(2021, 6, 2), QTime(13, 45), QTimeZone::UTC).toMSecsSinceEpoch());
    }

    void plainExportLeavesSecretsOut() {
        QList<EntryPtr> items = {textEntry("visible", 1700000000000ll), textEntry("hunter2-secret", 1700000001000ll)};
        items[1]->flags |= flag::Sensitive;
        QVERIFY(transfer::writePlain(path("out.json"), items, true).isEmpty());
        const transfer::Loaded back = transfer::read(path("out.json"));
        QCOMPARE(texts(back.items), QStringList({"visible"}));
        QCOMPARE(back.items[0]->time, 1700000000000ll);
        QVERIFY(transfer::writePlain(path("out.csv"), items, false).isEmpty());
        const transfer::Loaded csv = transfer::read(path("out.csv"));
        QCOMPARE(texts(csv.items), QStringList({"visible"}));
    }

    void times() {
        QCOMPARE(transfer::parseTime("1700000000"), 1700000000000ll);
        QCOMPARE(transfer::parseTime("1700000000123"), 1700000000123ll);
        QVERIFY(transfer::parseTime("2024-02-29T10:00:00+02:00") > 0);
        QVERIFY(transfer::parseTime("29.02.2024 10:00") > 0);
        QCOMPARE(transfer::parseTime("not a time"), 0ll);
        QCOMPARE(transfer::parseTime("42"), 0ll);
    }

    // ---------------------------------------------------------------- secrets
    void secrets_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("secret");
        QTest::newRow("private key") << "-----BEGIN OPENSSH PRIVATE KEY-----\nb3BlbnNzaC1rZXktdjEAAAAABG5vbmUAAAAEbm9uZQ\n-----END OPENSSH PRIVATE KEY-----" << true;
        QTest::newRow("aws") << "AKIAIOSFODNN7EXAMPLE" << true;
        QTest::newRow("github") << "ghp_1234567890abcdefghijklmnopqrstuvwxyzAB" << true;
        QTest::newRow("card") << "4111 1111 1111 1111" << true;
        QTest::newRow("password field") << "password=Tr0ub4dor&3" << true;
        QTest::newRow("password-like") << "x7#Kq!9vR2@mZ" << true;
        QTest::newRow("sentence") << "Let's meet on Tuesday at 10 in the small room." << false;
        QTest::newRow("link") << "https://learn.microsoft.com/windows/win32/dataxchg/clipboard" << false;
        QTest::newRow("number") << "1234 5678" << false;
        QTest::newRow("not luhn") << "4111 1111 1111 1112" << false;
        QTest::newRow("word") << "Clipboard" << false;
    }
    void secrets() {
        QFETCH(QString, text);
        QFETCH(bool, secret);
        QCOMPARE(!sensitive::check(text).isEmpty(), secret);
    }

    void luhn() {
        QVERIFY(sensitive::luhn("4111111111111111"));
        QVERIFY(sensitive::luhn("5500005555555559"));
        QVERIFY(!sensitive::luhn("4111111111111112"));
        QVERIFY(!sensitive::luhn("79927398713"));  // passes the sum, but no card is that short
    }

    // which reading of the screen is kept, when Windows reads in more than one language
    void readingInLanguages() {
        // Russian read by a Russian reader, and the Latin letters an English reader makes of it
        QVERIFY(ocr::fit(QString::fromUtf8("Привет, мир"), "Cyrl") > ocr::fit("Npnaer, mnp", "Latn"));
        // English read by both: the English reading stays
        QVERIFY(ocr::fit("Hello world", "Latn") > ocr::fit("Hello world", "Cyrl"));
        // Japanese, and what an English reader makes of it (longer, but only letters)
        QVERIFY(ocr::fit(QString::fromUtf8("東京都の天気"), "Jpan") > ocr::fit("Ilt;?3jx#$O)7rn", "Latn"));
        // English read by a Japanese reader: a tie at best, and the first reader (the account's language) wins ties
        QVERIFY(ocr::fit("Total due", "Latn") >= ocr::fit("Total due", "Jpan"));
        // French with its accents beats the same without
        QVERIFY(ocr::fit(QString::fromUtf8("Café à côté"), "Latn") > ocr::fit("Cafe a cote", "Latn"));
        // the spaces Windows puts between Chinese and Japanese signs go; others stay
        QCOMPARE(ocr::joinSigns(QString::fromUtf8("東 京 都 の 天 気")), QString::fromUtf8("東京都の天気"));
        QCOMPARE(ocr::joinSigns(QString::fromUtf8("Windows 11 で 東 京")), QString::fromUtf8("Windows 11 で東京"));
        QCOMPARE(ocr::joinSigns(QString::fromUtf8("안녕 하세요")), QString::fromUtf8("안녕 하세요"));  // Korean keeps its spaces
        QVERIFY(ocr::offered().contains("ja-JP"));
    }

    // a private window's copies are erased like hidden items; copied again where they may stay, they stay
    void privateWindowCopies() {
        QTemporaryDir dir;
        const QString p = dir.filePath("h.egvault");
        History h(p);
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        EntryPtr e = textEntry("copied in Incognito");
        e->flags |= flag::PrivateWindow;
        e = h.add(e);
        QVERIFY(e->privateWindow());
        QVERIFY(e->passing());
        h.add(textEntry("copied in Incognito"));  // the same, from a normal window
        QVERIFY(!h.items().first()->privateWindow());
        const EntryPtr back = Entry::load(e->save());
        QCOMPARE(back->flags & flag::PrivateWindow, 0u);
    }

    void kinds() {
        QCOMPARE(entry::kindOfText("https://example.com"), Kind::Link);
        QCOMPARE(entry::kindOfText("#1a2b3c"), Kind::Color);
        QCOMPARE(entry::kindOfText("rgb(255, 122, 61)"), Kind::Color);
        QCOMPARE(entry::kindOfText("just words"), Kind::Text);
        const EntryPtr e = textEntry("round trip");
        e->flags = flag::Pinned;
        e->html = "<b>round</b> trip";
        const EntryPtr back = Entry::load(e->save());
        QVERIFY(back);
        QCOMPARE(back->text, e->text);
        QCOMPARE(back->html, e->html);
        QVERIFY(back->pinned());
    }

    // ================================================================ the newer features
    // ---------------------------------------------------------------- snippets and templates
    void snippetFields() {
        QCOMPARE(snippets::fields("Hi {name}, about {Subject} and {NAME} on {date} at {time}: {{literal}} {not a field!} {clipboard}"),
                 QStringList({"name", "Subject"}));
        QVERIFY(snippets::isTemplate("Dear {name}"));
        QVERIFY(snippets::isTemplate("Today: {date}"));
        QVERIFY(!snippets::isTemplate("a {{brace}} and {a sentence, not a field}"));
        const QHash<QString, QString> v{{"NAME", "Ada"}, {"subject", "keys"}};
        QCOMPARE(snippets::fill("Hi {name}, about {Subject}. {clipboard} {{x}} {unknown}", v, "copied"), QString("Hi Ada, about keys. copied {x} "));
        const QString d = snippets::fill("{date}", {}, {});
        QVERIFY(!d.isEmpty() && !d.contains(u'{'));
    }

    // ---------------------------------------------------------------- items: tags and names, and the format before them
    void entryFormats() {
        Entry e;
        e.id = 7;
        e.time = e.first = 1700000000000;
        e.flags = flag::Snippet;
        e.text = "Hi {name}";
        e.title = "Greeting";
        e.tags = {"work", "mail"};
        e.hash = entry::hashText(e.text);
        const EntryPtr back = Entry::load(e.save());
        QVERIFY(back);
        QCOMPARE(back->title, QString("Greeting"));
        QCOMPARE(back->tags, QStringList({"work", "mail"}));
        QVERIFY(back->snippet() && back->kept());
        QVERIFY(back->matches("greeting"));
        QVERIFY(back->matches("#work"));
        QVERIFY(back->matches("#wor"));
        QVERIFY(!back->matches("#home"));

        // what Keepsake 1.0 wrote: no tags, no name
        QByteArray old;
        QDataStream d(&old, QIODevice::WriteOnly);
        d.setVersion(QDataStream::Qt_6_5);
        d << quint8(1) << quint64(3) << qint64(1) << qint64(1) << quint8(Kind::Text) << quint32(0) << qint32(1) << QString("App") << QString("app.exe")
          << QString("old text") << QString() << QSize() << qint64(0) << QByteArray() << quint64(5) << QString();
        const EntryPtr v1 = Entry::load(old);
        QVERIFY(v1);
        QCOMPARE(v1->text, QString("old text"));
        QVERIFY(v1->tags.isEmpty() && v1->title.isEmpty());
    }

    // ---------------------------------------------------------------- search: accents, typos, where to show them
    void searchFolds() {
        QCOMPARE(search::fold(u"Résumé"), QString("resume"));
        QCOMPARE(search::fold(u"ＡＢＣ１"), QString("abc1"));
        QCOMPARE(search::fold(u"été"), QString("ete"));  // accents typed apart
        QCOMPARE(search::fold(u"Ελληνικά"), QString("ελληνικα"));
        QCOMPARE(search::fold(u"Йод"), QString("йод"));  // Cyrillic letters keep their marks
        QCOMPARE(search::fold(u"会議"), QString("会議"));
        QVERIFY(search::contains(u"My Résumé (final)", "resume"));
        QVERIFY(search::contains(u"plain ASCII text", "ascii"));
        QVERIFY(!search::contains(u"plain ASCII text", "asci i"));

        QCOMPARE(search::slackFor("cat"), 0);
        QCOMPARE(search::slackFor("cart"), 0);
        QCOMPARE(search::slackFor("meeting"), 1);
        QCOMPARE(search::slackFor("restaurants"), 2);
        QCOMPARE(search::slackFor("e-mail"), 0);
        QCOMPARE(search::slackFor("#project"), 0);
        QCOMPARE(search::slackFor("会議の議事録です"), 0);
        const search::Query q = search::parse("  Meetnig   CAFÉ ");
        QCOMPARE(q.words, QStringList({"meetnig", "cafe"}));
        QCOMPARE(q.slack, QList<int>({1, 0}));
        QVERIFY(q.forgiving());
        QVERIFY(!search::parse("cat dog").forgiving());
        QVERIFY(search::parse("   ").empty());
    }

    void searchForgivesTypos() {
        QCOMPARE(search::prefixDistance(u"invoice", u"invoices", 1), 0);      // the start of a longer word
        QCOMPARE(search::prefixDistance(u"invoce", u"invoice", 1), 1);        // one missing
        QCOMPARE(search::prefixDistance(u"invoicce", u"invoice", 1), 1);      // one extra
        QCOMPARE(search::prefixDistance(u"invoise", u"invoice", 1), 1);       // one wrong
        QCOMPARE(search::prefixDistance(u"recieve", u"received", 1), 1);      // two swapped
        QCOMPARE(search::prefixDistance(u"meetnig", u"meeting", 1), 1);
        QVERIFY(search::prefixDistance(u"kitten", u"sitting", 1) > 1);
        QVERIFY(search::prefixDistance(u"thursday", u"tuesday", 1) > 1);
        QCOMPARE(search::prefixDistance(u"restuarant", u"restaurants", 2), 1);

        QVERIFY(search::close(u"We received the parcel", "recieve", 1));
        QVERIFY(search::close(u"Notes from the MEETING.", "meetnig", 1));
        QVERIFY(!search::close(u"Notes from the meeting", "meetnig", 0));
        QVERIFY(!search::close(u"a cart", "cat", search::slackFor("cat")));  // short words get no slack
        QVERIFY(!search::close(u"Tuesday at noon", "thursday", 1));
        QVERIFY(search::close(u"Le café du coin", "cafes", 1));

        const EntryPtr e = textEntry("Notes from Thursday's meeting with the restaurant");
        QVERIFY(e->matches("meeting thursday"));
        QVERIFY(!e->nearly(search::parse("meeting thursday")));  // found as typed: not a close match
        QVERIFY(!e->matches("meetnig"));
        QVERIFY(e->nearly(search::parse("meetnig thursday")));
        QVERIFY(e->nearly(search::parse("restuarant")));
        QVERIFY(!e->nearly(search::parse("meetnig friday")));  // every word, or close to it
        e->flags = flag::Sensitive;
        QVERIFY(!e->nearly(search::parse("meetnig")));  // what's hidden isn't searched
        e->flags = 0;
        e->tags = {"accounting"};
        QVERIFY(e->nearly(search::parse("acounting")));
    }

    void searchShowsWhere() {
        auto at = [](const QString& text, const QString& typed) {
            QStringList out;
            for (const search::Span& s : search::spans(text, search::parse(typed))) out << text.mid(s.start, s.length);
            return out;
        };
        QCOMPARE(at("My Résumé (final)", "resume"), QStringList({"Résumé"}));
        QCOMPARE(at("We recieved it on time", "received time"), QStringList({"recieved", "time"}));
        QCOMPARE(at("été 2026", "ete"), QStringList({"été"}));
        QCOMPARE(at("tagged", "#tag"), QStringList({"tag"}));
        QVERIFY(at("nothing here", "zebra").isEmpty());

        // close matches after the others, and only when there's nothing better to show
        QTemporaryDir dir;
        History h(dir.filePath("search.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        h.add(textEntry("the meeting notes", 1000));
        h.add(textEntry("meeting room booked", 2000));
        h.add(textEntry("about the meetnig", 3000));
        h.add(textEntry("lunch", 4000));
        HistoryModel m(&h);
        m.setSearch("meetnig");
        QCOMPARE(m.rowCount(), 3);
        QCOMPARE(m.at(0)->text, QString("about the meetnig"));  // as typed, first
        QCOMPARE(m.closeFrom(), 1);
        QVERIFY(!m.isClose(0) && m.isClose(1) && m.isClose(2));
        QCOMPARE(m.at(1)->text, QString("meeting room booked"));  // then the close ones, newest first
        h.add(textEntry("another meetnig", 5000));
        QCOMPARE(m.rowCount(), 4);
        QCOMPARE(m.closeFrom(), 2);
        QCOMPARE(m.at(0)->text, QString("another meetnig"));
        h.add(textEntry("meeting moved", 6000));
        QCOMPARE(m.rowCount(), 5);
        QCOMPARE(m.closeFrom(), 2);
        QCOMPARE(m.at(2)->text, QString("meeting moved"));
        m.setSearch("meeting");
        QCOMPARE(m.rowCount(), 5);
        QCOMPARE(m.closeFrom(), 3);  // the typos kept in the history are found too, after the rest
        m.setSearch("lunch");
        QCOMPARE(m.rowCount(), 1);
        QCOMPARE(m.closeFrom(), -1);

        // typing a letter at a time narrows what's listed: the same as searching anew
        h.add(textEntry("Meeting on Thursday, the restaurant", 7000));
        h.add(textEntry("Thursday's meeting at the restuarant", 8000));
        h.add(textEntry("meetings and more meetings", 9000));
        auto rows = [](const HistoryModel& model) {
            QStringList out;
            for (int r = 0; r < model.rowCount(); ++r) out << (model.isClose(r) ? "~" : "") + model.at(r)->text;
            return out;
        };
        for (const QString& typed : {QStringLiteral("meetnig thursdya restaurant"), QStringLiteral("restuarants meet")}) {
            m.setSearch({});
            for (int n = 1; n <= typed.size(); ++n) {
                m.setSearch(typed.left(n));
                HistoryModel fresh(&h);
                fresh.setSearch(typed.left(n));
                QCOMPARE(rows(m), rows(fresh));
            }
        }
    }

    // ---------------------------------------------------------------- the text in pictures, read for search
    void picturesAreRead() {
        // kept with the item, in the newer format only when there is some
        Entry pic;
        pic.id = 4;
        pic.kind = Kind::Picture;
        pic.flags = flag::Read;
        QVERIFY(Entry::load(pic.save()));
        QCOMPARE(quint8(pic.save().at(0)), quint8(2));  // nothing read: what Keepsake 1.1 can open
        pic.seen = "Invoice 4471";
        QCOMPARE(quint8(pic.save().at(0)), quint8(3));
        QCOMPARE(Entry::load(pic.save())->seen, QString("Invoice 4471"));
        QVERIFY(Entry::load(pic.save())->matches("invoice"));

        QTemporaryDir dir;
        const QString file = dir.filePath("pictures.egvault");
        History h(file);
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        QImage img(900, 260, QImage::Format_RGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        QFont f("Segoe UI");
        f.setPixelSize(56);
        p.setFont(f);
        p.setPen(Qt::black);
        p.drawText(img.rect(), Qt::AlignCenter, "Northwind invoice 4471");
        p.end();
        QByteArray png;
        QBuffer b(&png);
        b.open(QIODevice::WriteOnly);
        img.save(&b, "PNG");
        auto e = std::make_shared<Entry>();
        e->kind = Kind::Picture;
        e->hash = entry::hashBytes(png);
        e->pictureSize = img.size();
        e->pictureBytes = png.size();
        const EntryPtr added = h.add(e, png);
        auto priv = std::make_shared<Entry>(*e);  // from a private window: never read
        priv->hash ^= 1;
        priv->flags = flag::PrivateWindow;
        const EntryPtr secret = h.add(priv, png);

        settings().readPictures = true;
        PictureReader reader(&h);
        reader.readNow();
        QTRY_VERIFY_WITH_TIMEOUT(!reader.reading(), 30000);
        if (!(added->flags & flag::Read)) QSKIP("Windows reads no text on this PC");
        QVERIFY2(added->seen.contains("Northwind", Qt::CaseInsensitive), qPrintable(added->seen));
        reader.readNow();  // nothing else to read: the private one stays as it was
        QVERIFY(!reader.reading());
        QVERIFY(!(secret->flags & flag::Read) && secret->seen.isEmpty());

        HistoryModel m(&h);
        m.setSearch("northwind");
        QCOMPARE(m.rowCount(), 1);
        QCOMPARE(m.at(0)->id, added->id);
        m.setSearch("nortwind 4471");
        QCOMPARE(m.rowCount(), 1);
        QVERIFY(m.isClose(0));
        h.flush();
        {
            History again(file);
            again.open();
            QTRY_COMPARE(again.state(), History::State::Ready);
            QVERIFY(again.find(added->id)->seen.contains("Northwind", Qt::CaseInsensitive));
            QVERIFY(again.find(added->id)->flags & flag::Read);
        }

        // turned off: what was read is forgotten
        settings().readPictures = false;
        reader.apply();
        QVERIFY(added->seen.isEmpty());
        QVERIFY(!(added->flags & flag::Read));
        m.setSearch("northwind");
        QCOMPARE(m.rowCount(), 0);
        settings().readPictures = true;
    }

    // ---------------------------------------------------------------- what's new, and pinned items' keys
    // What's new: after an update only, until it's put away; its page says the quick list's key as it is now
    void whatsNew() {
        const bool welcomedWas = settings().welcomed;
        const QString seenWas = settings().seenVersion;
        settings().welcomed = false;
        settings().seenVersion.clear();
        QVERIFY(!WhatsNew::due());  // a new install: the welcome instead
        settings().welcomed = true;
        QVERIFY(WhatsNew::due());   // from a version that had no note
        settings().seenVersion = "1.1.0";
        QVERIFY(WhatsNew::due());
        settings().seenVersion = "1.2.0";  // the first version published
        QVERIFY(WhatsNew::due());
        settings().seenVersion = "1.10.0";  // newer than 1.3.0, not older
        QVERIFY(!WhatsNew::due());
        settings().seenVersion = "1.1.9";
        QVERIFY(WhatsNew::due());

        WhatsNew w;
        QSignalSpy done(&w, &WhatsNew::done);
        QSignalSpy more(&w, &WhatsNew::more);
        WhatsNewPage page;
        bool saysKey = false;
        for (KeyCaps* k : page.findChildren<KeyCaps*>()) saysKey = saysKey || k->accessibleName() == keymap::text(QStringLiteral("quick"));
        QVERIFY(saysKey);
        // a new thing can be tried from its row
        QSignalSpy tried(&page, &WhatsNewPage::tryIt);
        for (QPushButton* b : page.findChildren<QPushButton*>())
            if (b->text() == "Open rules") b->click();
        QCOMPARE(tried.size(), 1);
        QCOMPARE(tried.first().first().value<whatsnew::Try>(), whatsnew::Try::Rules);  // 1.2's, still there
        for (QPushButton* b : page.findChildren<QPushButton*>())
            if (b->text() == "Find a setting") b->click();
        QCOMPARE(tried.size(), 2);
        QCOMPARE(tried.last().first().value<whatsnew::Try>(), whatsnew::Try::FindSetting);
        QPushButton* all = nullptr;
        QPushButton* got = nullptr;
        for (QPushButton* b : w.findChildren<QPushButton*>())
            if (b->text() == "See more") all = b;  // the card has all of 1.3; the page has 1.2 as well
        QVERIFY(all);
        all->click();
        QCOMPARE(more.size(), 1);
        for (QPushButton* b : w.findChildren<QPushButton*>())
            if (b->text() == "Got it") got = b;
        QVERIFY(got);
        got->click();
        QCOMPARE(done.size(), 1);
        WhatsNew::seen();
        QVERIFY(!WhatsNew::due());
        QCOMPARE(settings().seenVersion, QString(EGCLIP_VERSION));
        settings().welcomed = welcomedWas;
        settings().seenVersion = seenWas;
    }

    // a pinned item's own key: never Windows' or Keepsake's, from Windows, and gone when it's unpinned or deleted
    void pinKeys() {
        QTemporaryDir dir;
        History h(dir.filePath("pinkeys.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        h.add(textEntry("first", 1000));
        h.add(textEntry("second", 2000));
        h.addSnippet("A snippet", "kept too");
        const EntryPtr a = h.find(h.items().at(2)->id), b = h.find(h.items().at(1)->id), s = h.items().at(0);
        QCOMPARE(a->text, QString("first"));
        h.setPinned({a->id, b->id}, true);
        const QMap<quint64, QString> was = settings().pinKeys;
        settings().pinKeys.clear();
        Host host;
        const QKeySequence k("Ctrl+Alt+Shift+F9"), k2("Ctrl+Alt+Shift+F10"), k3("Ctrl+Alt+Shift+F11");
        QVERIFY(!pinkeys::problem(a->id, QKeySequence("A")).isEmpty());           // for typing
        QVERIFY(!pinkeys::problem(a->id, QKeySequence("Meta+3")).isEmpty());      // the taskbar's
        QVERIFY(!pinkeys::problem(a->id, QKeySequence("Ctrl+Alt+E")).isEmpty());  // € with AltGr
        QVERIFY(!pinkeys::problem(a->id, keymap::of("quick")).isEmpty());         // Keepsake's own, anywhere
        QVERIFY(!pinkeys::problem(a->id, keymap::of("pin")).isEmpty());           // and in its window
        QVERIFY(pinkeys::problem(a->id, k).isEmpty());
        QVERIFY(pinkeys::set(&host, a->id, k));
        QCOMPARE(pinkeys::of(a->id), k);
        QCOMPARE(pinkeys::text(a->id), keymap::text(k));
        QVERIFY(host.pinHotkeyWorks(a->id));
        QVERIFY(!pinkeys::problem(b->id, k).isEmpty());  // another pinned item has it
        QVERIFY(pinkeys::problem(a->id, k).isEmpty());   // its own
        QVERIFY(pinkeys::set(&host, b->id, k2));
        QVERIFY(pinkeys::set(&host, s->id, k3));         // a snippet can have one too
        QCOMPARE(pinkeys::all().size(), 3);
        pinkeys::sync(&host, h, true);                    // nothing changed: all three stay
        QCOMPARE(pinkeys::all().size(), 3);
        QVERIFY(host.pinHotkeyWorks(s->id));

        h.setPinned({a->id}, false);  // unpinned: its key goes
        pinkeys::sync(&host, h, false);
        QVERIFY(pinkeys::of(a->id).isEmpty());
        QVERIFY(!host.pinHotkeys().contains(a->id));
        QVERIFY(pinkeys::problem(b->id, k).isEmpty());   // free again

        h.remove({b->id});  // deleted: Windows has the key back, and it's kept while the item can come back
        pinkeys::sync(&host, h, false);
        QCOMPARE(pinkeys::of(b->id), k2);
        QVERIFY(!host.pinHotkeys().contains(b->id));
        QVERIFY(h.undoRemove());
        pinkeys::sync(&host, h, false);
        QVERIFY(host.pinHotkeyWorks(b->id));
        h.remove({b->id});
        pinkeys::sync(&host, h, true);  // gone for good
        QVERIFY(pinkeys::of(b->id).isEmpty());

        QVERIFY(pinkeys::set(&host, s->id, {}));  // no key
        QVERIFY(pinkeys::all().isEmpty());
        QVERIFY(host.pinHotkeys().isEmpty());
        settings().pinKeys = was;
    }

    // the quick list: a number pastes one of the nine newest; typing searches them all, in the same place
    // the quick list's preview: short text, code or not, fits without a scroll bar; long text has one
    void quickPreviewFits() {
        QTemporaryDir dir;
        History h(dir.filePath("preview.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        QStringList many;
        for (int i = 0; i < 80; ++i) many << QString("line %1").arg(i);
        h.add(textEntry("#ff7a3d", 500));
        h.add(textEntry(many.join('\n'), 1000));
        h.add(textEntry("int main() {\n    int a = 1;\n    return a;\n}", 2000));
        h.add(textEntry("Minutes from the meeting: colours agreed, icons next week.", 3000));
        settings().quickPreview = false;
        theme::set("dark", "orange");  // with the style sheet, as in the app
        QuickList m(&h);
        auto* list = m.findChild<QListView*>();
        m.popUp(QRect(20, 200, 1, 18));
        m.setPreview(true);  // turned on while it's open
        // a colour first, then closed: as in the pictures of the screens, where the code had a scroll bar it didn't need
        for (int i = 0; i < 3; ++i) QTest::keyClick(list, Qt::Key_Down);
        QTest::keyClick(list, Qt::Key_Escape);
        settings().quickPreview = false;
        m.popUp(QRect(20, 200, 1, 18));
        m.setPreview(true);
        QWidget* preview = m.previewWindow();
        QVERIFY(preview->isVisible());
        auto* all = preview->findChild<QPlainTextEdit*>();
        QCoreApplication::processEvents();
        QVERIFY(!all->verticalScrollBar()->isVisible());
        QTest::keyClick(list, Qt::Key_Down);  // code: a fixed-width font, not wrapped
        QCoreApplication::processEvents();
        QCOMPARE(all->toPlainText().left(10), QString("int main()"));
        QCOMPARE(all->verticalScrollBar()->maximum(), 0);
        QVERIFY(!all->verticalScrollBar()->isVisible());
        QTest::keyClick(list, Qt::Key_Down);
        QCoreApplication::processEvents();
        QVERIFY(m.isVisible());  // the preview, shown, didn't take the list's place as the active window
        QVERIFY(preview->isVisible());
        QVERIFY(all->verticalScrollBar()->isVisible());
        QTest::keyClick(list, Qt::Key_Up);
        QCoreApplication::processEvents();
        QVERIFY(!all->verticalScrollBar()->isVisible());
        m.dismiss();
        settings().quickPreview = false;
    }

    // ---------------------------------------------------------------- Windows' own clipboard history, brought in
    void windowsHistory() {
        // HTML as Windows keeps it: a header with the places in bytes of UTF-8 (é is two), the marks taken out
        const auto cf = [](const QString& before, const QString& fragment, const QString& after, bool noHtml = false) {
            const QString head = QStringLiteral("Version:0.9\r\nStartHTML:%1\r\nEndHTML:%2\r\nStartFragment:%3\r\nEndFragment:%4\r\n");
            const int headSize = head.arg(0, 10, 10, QChar('0')).arg(0, 10, 10, QChar('0')).arg(0, 10, 10, QChar('0')).arg(0, 10, 10, QChar('0')).toUtf8().size();
            const QByteArray b = before.toUtf8(), f = QString("<!--StartFragment-->" + fragment + "<!--EndFragment-->").toUtf8(), a = after.toUtf8();
            const int fs = headSize + b.size() + 20, fe = headSize + b.size() + f.size() - 18;
            const int hs = noHtml ? -1 : headSize, he = noHtml ? -1 : headSize + b.size() + f.size() + a.size();
            return head.arg(hs, 10, 10, QChar('0')).arg(he, 10, 10, QChar('0')).arg(fs, 10, 10, QChar('0')).arg(fe, 10, 10, QChar('0')) + before +
                   "<!--StartFragment-->" + fragment + "<!--EndFragment-->" + after;
        };
        const QString html = cf("<html><body>\r\n", "<b>bold</b> and <i>é</i>", "\r\n</body></html>");
        QCOMPARE(transfer::htmlOfClipboard(html), QString("<html><body>\r\n<b>bold</b> and <i>é</i>\r\n</body></html>"));
        QCOMPARE(transfer::htmlOfClipboard(cf("", "<p>only this</p>", "", true)), QString("<p>only this</p>"));  // no HTML around it
        QCOMPARE(transfer::htmlOfClipboard("<p>just HTML</p>"), QString("<p>just HTML</p>"));

        Settings s;
        s.maxTextKB = 1;
        QImage red(40, 30, QImage::Format_RGB32);
        red.fill(QColor(255, 0, 0));
        QByteArray bmp;
        QBuffer buffer(&bmp);
        buffer.open(QIODevice::WriteOnly);
        red.save(&buffer, "BMP");
        QList<winclip::Item> clips;
        clips << winclip::Item{1700000000000, "bold and é", html, {}};
        clips << winclip::Item{1700000001000, "ghp_8f3Kq2LmX9vR7tY1wZ4nB6cD0eF5gH2jK8pQ", {}, {}};  // hidden, as when it's copied
        clips << winclip::Item{1700000002000, QString(2000, 'x'), {}, {}};                        // longer than 1 KB: left out
        clips << winclip::Item{1700000003000, {}, {}, bmp};
        clips << winclip::Item{1700000004000, {}, {}, QByteArray("not a picture")};                 // left out
        clips << winclip::Item{1700000005000, "https://example.com/a?utm_source=news&id=4", {}, {}};  // cleaned, as when it's copied
        const transfer::FromWindows l = transfer::fromWindows(clips, s);
        QCOMPARE(l.items.size(), 4);
        QCOMPARE(l.hidden, 1);
        QCOMPARE(l.left, 2);
        QCOMPARE(l.items[0]->time, 1700000000000);
        QVERIFY(l.items[0]->flags & flag::Formatted);
        QVERIFY(l.items[0]->html.contains("<b>bold</b>"));
        QVERIFY(l.items[1]->sensitive());
        QVERIFY(l.items[1]->html.isEmpty());
        const EntryPtr pic = l.items[2];
        QCOMPARE(pic->kind, Kind::Picture);
        QCOMPARE(pic->pictureSize, QSize(40, 30));
        QVERIFY(!pic->thumb.isEmpty());
        QVERIFY(l.pictures.contains(pic->id));
        QCOMPARE(pic->hash, entry::hashBytes(QByteArray::fromRawData(reinterpret_cast<const char*>(red.constBits()), red.sizeInBytes())));  // as the watcher's
        QCOMPARE(l.items[3]->kind, Kind::Link);
        QCOMPARE(l.items[3]->text, QString("https://example.com/a?id=4"));
        s.recordPictures = false;
        s.secrets = "skip";
        const transfer::FromWindows less = transfer::fromWindows(clips, s);
        QCOMPARE(less.items.size(), 2);
        QCOMPARE(less.left, 4);

        // into a history, with their times; and not twice
        QTemporaryDir dir;
        History h(dir.filePath("windows.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        h.add(textEntry("bold and é"));
        History::Imported r = h.importItems(l.items, l.pictures);
        QCOMPARE(r.added, 3);
        QCOMPARE(r.same, 1);  // copied with Keepsake running too
        Settings again;
        again.maxTextKB = 1;
        r = h.importItems(transfer::fromWindows(clips, again).items, {});
        QCOMPARE(r.added, 0);
        QByteArray png;
        quint64 picId = 0;
        for (const EntryPtr& e : h.items())
            if (e->kind == Kind::Picture) picId = e->id;
        QVERIFY(picId);
        h.picture(picId, this, [&png](const QByteArray& p) { png = p; });
        QTRY_VERIFY(!png.isEmpty());

        // and Windows answers whether it keeps a history, through the same interfaces (on, or off, as it's set)
        bool answered = false;
        winclip::State state = winclip::State::Failed;
        winclip::count(this, [&](winclip::State st, int) {
            answered = true;
            state = st;
        });
        QTRY_VERIFY_WITH_TIMEOUT(answered, 10000);
        QVERIFY(state != winclip::State::Failed);
        qInfo("Windows' clipboard history: %s", state == winclip::State::Ok ? "on" : state == winclip::State::Off ? "off" : "denied");
    }

    void quickList() {
        QTemporaryDir dir;
        History h(dir.filePath("quick.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        for (int i = 1; i <= 12; ++i) h.add(textEntry(QStringLiteral("item %1").arg(i), i * 1000));
        h.add(textEntry("meeting notes 2024", 13000));
        h.add(textEntry("newest of all", 14000));
        h.addSnippet("A snippet", "never in it");
        // the snippet is first: "item 9" and "item 3"
        h.setPinned({h.items().at(6)->id, h.items().at(12)->id}, true);

        QuickList m(&h);
        QSignalSpy chosen(&m, &QuickList::chosen), dismissed(&m, &QuickList::dismissed);
        auto* list = m.findChild<QListView*>();
        auto* search = m.findChild<SearchField*>();
        QVERIFY(list && search);
        m.popUp(QRect(200, 200, 1, 18));
        QCOMPARE(m.rows(), 9);  // the newest nine, of fourteen
        QCOMPARE(m.at(0)->text, QString("newest of all"));
        QVERIFY(!m.at(9));
        QVERIFY(!search->isVisible());
        QTest::keyClick(list, Qt::Key_3);
        QCOMPARE(chosen.size(), 1);
        QCOMPARE(chosen[0][0].value<EntryPtr>()->text, QString("item 12"));
        QCOMPARE(chosen[0][1].toBool(), false);
        QTRY_VERIFY(!m.isVisible());

        m.popUp(QRect(200, 200, 1, 18));
        QTest::keyClick(list, Qt::Key_2, Qt::ShiftModifier);  // as plain text
        QCOMPARE(chosen.size(), 2);
        QCOMPARE(chosen[1][0].value<EntryPtr>()->text, QString("meeting notes 2024"));
        QCOMPARE(chosen[1][1].toBool(), true);

        m.popUp(QRect(200, 200, 1, 18));
        QVERIFY(!m.showsPinned());  // the newest each time
        QTest::keyClick(list, Qt::Key_Down);
        QTest::keyClick(list, Qt::Key_Down);
        QTest::keyClick(list, Qt::Key_Return);
        QCOMPARE(chosen.size(), 3);
        QCOMPARE(chosen[2][0].value<EntryPtr>()->text, QString("item 12"));

        m.popUp(QRect(200, 200, 1, 18));
        const int tall = m.height();
        QTest::keyClick(list, Qt::Key_Tab);  // the pinned items
        QVERIFY(m.showsPinned());
        QCOMPARE(m.rows(), 2);
        QVERIFY(m.height() < tall);  // smaller, for two
        QTest::keyClick(list, Qt::Key_7);  // there isn't a seventh: nothing
        QCOMPARE(chosen.size(), 3);
        QTest::keyClick(list, Qt::Key_2);
        QCOMPARE(chosen.size(), 4);
        QCOMPARE(chosen[3][0].value<EntryPtr>()->text, QString("item 3"));

        // a letter: the search, in place of the tabs, the same height; then numbers are typed in it
        m.popUp(QRect(200, 200, 1, 18));
        const int before = m.height();
        QTest::keyClick(list, Qt::Key_M);
        QVERIFY(m.searching());
        QVERIFY(search->isVisible());
        QCOMPARE(search->text(), QString("m"));
        QCOMPARE(m.focusWidget(), static_cast<QWidget*>(search));
        QTest::keyClicks(search, "eeting 20");
        QCOMPARE(search->text(), QString("meeting 20"));
        QCOMPARE(chosen.size(), 4);  // the numbers went into the search
        QCOMPARE(m.rows(), 1);
        QCOMPARE(m.at(0)->text, QString("meeting notes 2024"));
        QVERIFY(m.height() < before);
        QTest::keyClick(search, Qt::Key_Escape);  // back to the newest, not closed
        QVERIFY(m.isVisible());
        QVERIFY(!m.searching());
        QCOMPARE(m.rows(), 9);
        QCOMPARE(m.height(), before);

        QTest::keyClick(list, Qt::Key_I);  // the search everywhere: the pinned items too
        QTest::keyClicks(search, "tem 3");
        QCOMPARE(m.at(0)->text, QString("item 3"));
        QTest::keyClick(search, Qt::Key_1, Qt::ControlModifier);  // the keys held for the first nine choose
        QCOMPARE(chosen.size(), 5);
        QCOMPARE(chosen[4][0].value<EntryPtr>()->text, QString("item 3"));

        m.popUp(QRect(200, 200, 1, 18));
        QVERIFY(!m.searching());  // each time without the search
        QTest::keyClick(list, Qt::Key_Z);
        QTest::keyClicks(search, "zzzq");
        QCOMPARE(m.rows(), 0);  // nothing, and it says so
        QTest::keyClick(search, Qt::Key_Return);
        QCOMPARE(chosen.size(), 5);
        for (int i = 0; i < 5; ++i) QTest::keyClick(search, Qt::Key_Backspace);
        QVERIFY(m.searching());  // empty, still the search
        QTest::keyClick(search, Qt::Key_Backspace);  // and once more: the newest
        QVERIFY(!m.searching());
        // Space doesn't start the search: it shows the whole of the chosen item beside the list, and follows it
        settings().quickPreview = false;
        QWidget* preview = m.previewWindow();
        QVERIFY(preview && !preview->isVisible());
        QTest::keyClick(list, Qt::Key_Space);
        QVERIFY(!m.searching());
        QVERIFY(m.previewing());
        QVERIFY(preview->isVisible());
        auto* all = preview->findChild<QPlainTextEdit*>();
        QVERIFY(all);
        QCOMPARE(all->toPlainText(), QString("newest of all"));
        QCOMPARE(m.focusWidget(), static_cast<QWidget*>(list));  // the keys stay in the list
        QTest::keyClick(list, Qt::Key_Down);
        QCOMPARE(all->toPlainText(), QString("meeting notes 2024"));
        QTest::keyClick(list, Qt::Key_Escape);  // it goes with the list, and comes back with it
        QVERIFY(!m.isVisible());
        QVERIFY(!preview->isVisible());
        QCOMPARE(dismissed.size(), 1);
        m.popUp(QRect(20, 200, 1, 18));
        QVERIFY(preview->isVisible());
        QCOMPARE(all->toPlainText(), QString("newest of all"));
        QCOMPARE(preview->geometry().left(), m.geometry().right() + 1 - 2 * FloatingPanel::SHADOW + 8);  // on its right
        QCOMPARE(preview->geometry().top(), m.geometry().top());
        QTest::keyClick(list, Qt::Key_I);  // in the search, a space is typed, and the preview shows what's found
        QTest::keyClicks(search, "tem 1 ");
        QCOMPARE(search->text(), QString("item 1 "));
        QVERIFY(preview->isVisible());
        QCOMPARE(all->toPlainText(), m.at(0)->text);
        QTest::keyClick(search, Qt::Key_Escape);
        QTest::keyClick(list, Qt::Key_Space);  // and off again
        QVERIFY(!m.previewing());
        QVERIFY(!preview->isVisible());
        QTest::keyClick(list, Qt::Key_Escape);
        QVERIFY(!m.isVisible());
        QCOMPARE(dismissed.size(), 2);
        QCOMPARE(chosen.size(), 5);
    }

    // ---------------------------------------------------------------- edits, tags and snippets are kept, and found
    void historyEditsTagsAndSnippets() {
        QTemporaryDir dir;
        const QString p = dir.filePath("history.egvault");
        quint64 edited = 0, other = 0, snip = 0;
        {
            History h(p);
            h.open();
            QTRY_COMPARE(h.state(), History::State::Ready);
            const EntryPtr a = h.add(textEntry("teh first draft"));
            const EntryPtr b = h.add(textEntry("https://example.com"));
            edited = a->id;
            other = b->id;
            h.edit(a->id, "the first draft");
            QCOMPARE(a->text, QString("the first draft"));
            h.setTags({a->id, b->id}, {"work", "#Work", "  read   later "});
            QCOMPARE(a->tags, QStringList({"work", "read later"}));
            h.addTag({b->id}, "links", true);
            h.addTag({a->id}, "WORK", false);
            QCOMPARE(a->tags, QStringList({"read later"}));
            const EntryPtr s = h.addSnippet("Greeting", "Hi {name}", {"mail"});
            snip = s->id;
            h.editSnippet(s->id, "Hello", "Hello {name}, {date}");
            QCOMPARE(h.allTags().first(), QString("read later"));  // the most used
            QCOMPARE(h.allApps(), QStringList({"Tests"}));          // snippets come from nowhere
            h.add(textEntry("Hello {name}, {date}"));               // the snippet's text, copied: a copy of its own
            QCOMPARE(h.items().size(), 4);
        }
        History again(p);
        again.open();
        QTRY_COMPARE(again.state(), History::State::Ready);
        QCOMPARE(again.items().size(), 4);
        const EntryPtr a = again.find(edited), s = again.find(snip);
        QVERIFY(a && s);
        QCOMPARE(a->text, QString("the first draft"));
        QCOMPARE(a->tags, QStringList({"read later"}));
        QCOMPARE(again.find(other)->tags, QStringList({"work", "read later", "links"}));
        QCOMPARE(s->title, QString("Hello"));
        QCOMPARE(s->text, QString("Hello {name}, {date}"));
        QCOMPARE(s->tags, QStringList({"mail"}));
        QVERIFY(s->snippet());

        // what the list shows
        HistoryModel m(&again);
        QCOMPARE(m.rowCount(), 3);  // the history, without the snippet
        m.setFilter(HistoryModel::Snippets);
        QCOMPARE(m.rowCount(), 1);
        m.setFilter(HistoryModel::All);
        HistoryModel::Narrow n;
        n.tag = "LINKS";
        m.setNarrow(n);
        QCOMPARE(m.rowCount(), 1);
        QCOMPARE(m.at(0)->id, other);
        n = {};
        n.app = "Somewhere else";
        m.setNarrow(n);
        QCOMPARE(m.rowCount(), 0);
        n = {};
        n.days = 0;
        m.setNarrow(n);
        QCOMPARE(m.rowCount(), 3);  // all copied today
        m.setNarrow({});
        m.setSearch("#later");
        QCOMPARE(m.rowCount(), 2);

        // written anew with a password: still all there
        bool done = false;
        again.setPassword("pw for edits", [&](bool) { done = true; });
        QTRY_VERIFY(done);
        again.relock();
        again.unlock("pw for edits");
        QTRY_COMPARE(again.state(), History::State::Ready);
        QCOMPARE(again.find(edited)->text, QString("the first draft"));
        QCOMPARE(again.find(snip)->title, QString("Hello"));

        // the limits don't count snippets, Clear keeps them, Erase everything doesn't
        const int most = settings().maxItems;
        settings().maxItems = 1;
        again.applyLimits();
        settings().maxItems = most;
        QCOMPARE(again.items().size(), 2);
        QVERIFY(again.find(snip));
        again.clear(true);
        QCOMPARE(again.items().size(), 1);
        QVERIFY(again.items().first()->snippet());
        again.clear(false);
        QVERIFY(again.items().isEmpty());
    }

    // ---------------------------------------------------------------- Windows Hello: what it keeps, and what opens with it
    void helloSeal() {
        const QByteArray sig = crypto::random(256), challenge = crypto::random(32), secret = crypto::random(32);
        const QByteArray sealed = crypto::sealWithSignature(sig, challenge, secret);
        QVERIFY(!sealed.isEmpty());
        QVERIFY(!sealed.contains(secret));
        QByteArray out;
        QVERIFY(crypto::openWithSignature(sig, challenge, sealed, &out));
        QCOMPARE(out, secret);
        QByteArray wrong = sig;
        wrong[10] = char(wrong[10] ^ 1);
        QVERIFY(!crypto::openWithSignature(wrong, challenge, sealed, &out));
        QVERIFY(!crypto::openWithSignature(sig, crypto::random(32), sealed, &out));
        QByteArray tampered = sealed;
        tampered[tampered.size() / 2] = char(tampered[tampered.size() / 2] ^ 1);
        QVERIFY(!crypto::openWithSignature(sig, challenge, tampered, &out));
    }

    void unlockWithTheKey() {
        QTemporaryDir dir;
        History h(dir.filePath("history.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        h.add(textEntry("opened by a face"));
        bool done = false;
        h.setPassword("the password", [&](bool) { done = true; });
        QTRY_VERIFY(done);
        QByteArray key;
        bool got = false;
        h.passwordKey(&h, [&](const QByteArray& k) {
            key = k;
            got = true;
        });
        QTRY_VERIFY(got);
        QVERIFY(key.size() >= 32);
        h.clear(true);  // written anew with a new data key: the password's key stays the same
        h.add(textEntry("after it was written anew"));
        h.relock();
        QSignalSpy failed(&h, &History::unlockFailed);
        h.unlockWithKey(crypto::random(int(key.size())));
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(h.state(), History::State::Locked);
        h.unlockWithKey(key);
        QTRY_COMPARE(h.state(), History::State::Ready);
        QCOMPARE(texts(h.items()), QStringList({"after it was written anew"}));
    }

    // ---------------------------------------------------------------- updates: only what the release key signed
    void updateSignature() {
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_KEY_HANDLE key = nullptr;
        QCOMPARE(BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0), 0);
        QCOMPARE(BCryptGenerateKeyPair(alg, &key, 256, 0), 0);
        QCOMPARE(BCryptFinalizeKeyPair(key, 0), 0);
        ULONG n = 0;
        QCOMPARE(BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, nullptr, 0, &n, 0), 0);
        QByteArray blob(int(n), 0);
        QCOMPARE(BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, reinterpret_cast<PUCHAR>(blob.data()), n, &n, 0), 0);
        const QByteArray pub = blob.mid(8, 64);  // as tools/update-key.ps1 writes it: X and Y
        const QByteArray manifest = QByteArray("{\"app\":\"Keepsake\",\"version\":\"1.2.0\",\"url\":\"https://example.com/Keepsake-Setup-1.2.0.exe\","
                                               "\"size\":1234,\"sha256\":\"") +
                                    QByteArray(64, 'a') + "\",\"notes\":\"New things\"}";
        QByteArray hash = crypto::sha256(manifest);
        QByteArray sig(64, 0);
        ULONG len = 0;
        QCOMPARE(BCryptSignHash(key, nullptr, reinterpret_cast<PUCHAR>(hash.data()), ULONG(hash.size()), reinterpret_cast<PUCHAR>(sig.data()), 64, &len, 0), 0);
        BCryptDestroyKey(key);
        BCryptCloseAlgorithmProvider(alg, 0);

        QVERIFY(update::verify(manifest, sig.toBase64(), pub));
        QVERIFY(update::verify(manifest, sig, pub));
        QVERIFY(!update::verify(QByteArray(manifest).replace("1.2.0", "9.2.0"), sig.toBase64(), pub));
        QByteArray bad = sig;
        bad[5] = char(bad[5] ^ 1);
        QVERIFY(!update::verify(manifest, bad, pub));
        QVERIFY(!update::verify(manifest, sig, crypto::random(64)));
        QVERIFY(!update::verify(manifest, {}, pub));

        update::Release r;
        QVERIFY(update::parse(manifest, &r));
        QCOMPARE(r.version, QString("1.2.0"));
        QCOMPARE(r.size, qint64(1234));
        QCOMPARE(r.sha256, QByteArray(32, char(0xaa)));
        QVERIFY(!update::parse(QByteArray(manifest).replace("Keepsake", "Something else"), &r));  // not ours
        QVERIFY(!update::parse(QByteArray(manifest).replace("https://example.com", "http://example.com"), &r));  // not https
        QVERIFY(update::safeAddress("http://127.0.0.1:8765/update.json"));
        QVERIFY(!update::safeAddress("http://example.com/update.json"));
        QVERIFY(!update::safeAddress("file:///C:/update.json"));
        QVERIFY(update::compare("1.10.0", "1.9.3") > 0);
        QVERIFY(update::compare("1.0.0", "1.0.0") == 0);
        QVERIFY(update::compare("1.0", "1.0.1") < 0);
    }

    // with a release made by tools/update-key.ps1, served on this PC: EGCLIP_TEST_UPDATE_URL and EGCLIP_TEST_UPDATE_KEY
    void updateEndToEnd() {
        const QString url = qEnvironmentVariable("EGCLIP_TEST_UPDATE_URL");
        if (url.isEmpty()) QSKIP("EGCLIP_TEST_UPDATE_URL isn't set");
        const QByteArray pub = QByteArray::fromBase64(qgetenv("EGCLIP_TEST_UPDATE_KEY").trimmed());
        QObject ctx;
        bool done = false;
        update::Found found = update::Found::Failed;
        update::Release rel;
        QString error;
        auto check = [&](const QByteArray& key, const QString& current) {
            done = false;
            update::check(url, key, current, &ctx, [&](update::Found f, const update::Release& r, const QString& e) {
                found = f;
                rel = r;
                error = e;
                done = true;
            });
            QTRY_VERIFY_WITH_TIMEOUT(done, 20000);
        };
        check(pub, "1.0.0");
        QVERIFY2(found == update::Found::Newer, qPrintable(error));
        const update::Release newer = rel;
        check(pub, newer.version);
        QVERIFY(found == update::Found::Nothing);
        check(crypto::random(64), "1.0.0");  // another key: not believed
        QVERIFY(found == update::Found::Failed);

        bool got = false;
        QString path;
        update::download(newer, &ctx, [](int) {}, [&](const QString& p, const QString& e) {
            path = p;
            error = e;
            got = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(got, 60000);
        QVERIFY2(!path.isEmpty(), qPrintable(error));
        QCOMPARE(QFileInfo(path).size(), newer.size);
        QDir(QFileInfo(path).absolutePath()).removeRecursively();

        update::Release lie = newer;  // announced as something else: not used
        lie.sha256[0] = char(lie.sha256[0] ^ 1);
        got = false;
        update::download(lie, &ctx, [](int) {}, [&](const QString& p, const QString& e) {
            path = p;
            error = e;
            got = true;
        });
        QTRY_VERIFY_WITH_TIMEOUT(got, 60000);
        QVERIFY(path.isEmpty());
    }
    // ---------------------------------------------------------------- text changes, links, comparing
    void textChanges() {
        using textops::Change;
        QCOMPARE(textops::apply(Change::Upper, "Hello, world"), QString("HELLO, WORLD"));
        QCOMPARE(textops::apply(Change::Lower, "Hello, WORLD"), QString("hello, world"));
        QCOMPARE(textops::apply(Change::Title, "hello WORLD, it's me-too"), QString("Hello World, It's Me-Too"));
        QCOMPARE(textops::apply(Change::Sentence, "HELLO THERE. how are you? i am fine\nnew line"), QString("Hello there. How are you? I am fine\nNew line"));
        QCOMPARE(textops::apply(Change::Tidy, "  a   b \r\n\n\n  c\t d  \n"), QString("a b\n\nc d"));
        QCOMPARE(textops::apply(Change::Join, "one\ntwo \n\n three\nfour\n"), QString("one two\n\nthree four"));
        QCOMPARE(textops::apply(Change::Sort, "b\na10\na2\n\nC"), QString("a2\na10\nb\nC"));
        QCOMPARE(textops::apply(Change::Unique, "x\ny\nx\n\nz\ny\n"), QString("x\ny\n\nz\n"));
        QCOMPARE(textops::join({"a\nb", " c "}, textops::Join::Spaces), QString("a b c"));
        QCOMPARE(textops::join({"a\nb", " c "}, textops::Join::Commas), QString("a b, c"));
        QCOMPARE(textops::join({"a", "b"}, textops::Join::Paragraphs), QString("a\n\nb"));

        // JSON: its keys in their order, its strings and numbers as written; an empty {} stays one
        const QString json = "  {\"b\": 1, \"a\": [1, 2.50, {}], \"s\": \"x, \\\"{y}\\\": z\", \"e\": []} ";
        QCOMPARE(textops::apply(Change::FormatJson, json),
                 QString("{\n  \"b\": 1,\n  \"a\": [\n    1,\n    2.50,\n    {}\n  ],\n  \"s\": \"x, \\\"{y}\\\": z\",\n  \"e\": []\n}"));
        QCOMPARE(textops::apply(Change::CompactJson, textops::apply(Change::FormatJson, json)), QString("{\"b\":1,\"a\":[1,2.50,{}],\"s\":\"x, \\\"{y}\\\": z\",\"e\":[]}"));
        QCOMPARE(textops::apply(Change::FormatJson, "{\"a\": 1,}"), QString("{\"a\": 1,}"));  // not JSON: as it was
        QCOMPARE(textops::apply(Change::FormatJson, "42"), QString("42"));
        // the indent all lines share, not the one some have more of; blank lines don't count
        QCOMPARE(textops::apply(Change::Dedent, "    if (a) {\n        b();\n\n    }"), QString("if (a) {\n    b();\n\n}"));
        QCOMPARE(textops::apply(Change::Dedent, "a\n  b"), QString("a\n  b"));
        QCOMPARE(textops::apply(Change::Dedent, "\tx\n\ty"), QString("x\ny"));
        // the web's encodings, there and back
        const QString odd = "a b&c=d/é?€";
        QCOMPARE(textops::apply(Change::UrlEncode, odd), QString("a%20b%26c%3Dd%2F%C3%A9%3F%E2%82%AC"));
        QCOMPARE(textops::apply(Change::UrlDecode, textops::apply(Change::UrlEncode, odd)), odd);
        QCOMPARE(textops::apply(Change::UrlDecode, "100% sure"), QString("100% sure"));
        QCOMPARE(textops::apply(Change::Base64Encode, odd), QString("YSBiJmM9ZC/DqT/igqw="));
        QCOMPARE(textops::apply(Change::Base64Decode, "YSBiJmM9ZC/DqT/igqw="), odd);
        QCOMPARE(textops::apply(Change::Base64Decode, "YSBiJmM9ZC_DqT_igqw"), odd);  // the URL form, without its =
        QCOMPARE(textops::apply(Change::Base64Decode, "Hello"), QString("Hello"));     // a word, not Base64 of text
        QCOMPARE(textops::apply(Change::Base64Decode, "AAEC"), QString("AAEC"));       // bytes, not text
        // the menu: the code changes and the decodings only where they fit
        int fitting = 0;
        for (const textops::ChangeInfo& c : textops::changes()) fitting += c.onlyFitting;
        QCOMPARE(fitting, 10);

        // Markdown from formatting as a browser gives it
        const QString md = textops::markdownOf(
            "<html><body><!--StartFragment--><h2>Plan</h2><p>Some <b>bold</b> and <a href=\"https://example.com\">a link</a>.</p>"
            "<ul><li>one</li><li>two</li></ul><table><tr><th>A</th><th>B</th></tr><tr><td>1</td><td>2</td></tr></table><!--EndFragment--></body></html>");
        QVERIFY2(md.contains("## Plan"), qPrintable(md));
        QVERIFY2(md.contains("**bold**"), qPrintable(md));
        QVERIFY2(md.contains("[a link](https://example.com)"), qPrintable(md));
        QVERIFY2(md.contains("- one") || md.contains("* one"), qPrintable(md));
        QVERIFY2(md.contains("|A|B|") || md.contains("| A | B |") || md.contains("|A |B |"), qPrintable(md));
        QVERIFY(!md.endsWith('\n'));
    }

    // ---------------------------------------------------------------- numbers: sums, units, digits
    void numbersInText() {
        using textops::Change;
        const QLocale english(QLocale::English, QLocale::UnitedStates), german(QLocale::German, QLocale::Germany);
        textops::setNumberLocale(&english);
        QCOMPARE(textops::apply(Change::Calculate, "12*4.5+3"), QString("57"));
        QCOMPARE(textops::apply(Change::Calculate, " (1 + 2) \u00d7 3 ="), QString("9"));
        QCOMPARE(textops::apply(Change::Calculate, "2^10 - 1"), QString("1023"));
        QCOMPARE(textops::apply(Change::Calculate, "-2^2"), QString("-4"));
        QCOMPARE(textops::apply(Change::Calculate, "200 * 15%"), QString("30"));
        QCOMPARE(textops::apply(Change::Calculate, "50 + 10%"), QString("55"));
        QCOMPARE(textops::apply(Change::Calculate, "80 - 25%"), QString("60"));
        QCOMPARE(textops::apply(Change::Calculate, "1/3"), QString("0.333333333333"));
        QCOMPARE(textops::apply(Change::Calculate, "0.1 + 0.2"), QString("0.3"));
        QCOMPARE(textops::apply(Change::Calculate, "sqrt 2 * sqrt 2"), QString("2"));
        QCOMPARE(textops::apply(Change::Calculate, "1,200 x 3"), QString("3600"));
        QCOMPARE(textops::apply(Change::Calculate, "10 \u00f7 4"), QString("2.5"));
        QCOMPARE(textops::apply(Change::AddResult, "12*4.5+3 ="), QString("12*4.5+3 = 57"));
        // what isn't a sum stays as it is, so the menu doesn't offer it
        for (const char* not_ : {"42", "2026-12-05", "+1 555-0100", "555-0100", "1/0", "2 +", "hello + 1", "(1 + 2", "12:30"})
            QCOMPARE(textops::apply(Change::Calculate, QString::fromUtf8(not_)), QString::fromUtf8(not_));
        QCOMPARE(textops::apply(Change::Calculate, "10 - 4"), QString("6"));  // one minus between numbers is a sum

        // units, both ways, where they are in the text
        QCOMPARE(textops::apply(Change::Units, "The trail is 12 km long"), QString("The trail is 7.46 mi long"));
        QCOMPARE(textops::apply(Change::Units, "5 miles and 3 ft"), QString("8.05 km and 0.91 m"));
        QCOMPARE(textops::apply(Change::Units, "Bake at 180 \u00b0C"), QString("Bake at 356 \u00b0F"));
        QCOMPARE(textops::apply(Change::Units, "72\u00b0F"), QString("22.22\u00b0C"));
        QCOMPARE(textops::apply(Change::Units, "100 km/h"), QString("62.14 mph"));
        QCOMPARE(textops::apply(Change::Units, "2.5kg"), QString("5.51lb"));
        QCOMPARE(textops::apply(Change::Units, "1,200 km"), QString("745.6 mi"));
        QCOMPARE(textops::apply(Change::Units, "I'm in the room for 5 min"), QString("I'm in the room for 5 min"));
        QCOMPARE(textops::apply(Change::Units, "3 apples"), QString("3 apples"));

        // digits: five or more are grouped (so years aren't), and back
        QCOMPARE(textops::apply(Change::Group, "1234567.891 people in 2026, 12345"), QString("1,234,567.891 people in 2026, 12,345"));
        QCOMPARE(textops::apply(Change::Group, "1234"), QString("1234"));
        QCOMPARE(textops::apply(Change::Ungroup, "1,234,567.89 and 12,345 but 1,2345"), QString("1234567.89 and 12345 but 1,2345"));

        // the same in German: a comma for decimals, a dot for thousands
        textops::setNumberLocale(&german);
        QCOMPARE(textops::apply(Change::Calculate, "1,5 * 3"), QString("4,5"));
        QCOMPARE(textops::apply(Change::Calculate, "1.200 * 2"), QString("2400"));
        QCOMPARE(textops::apply(Change::Units, "2,5 km"), QString("1,55 mi"));
        QCOMPARE(textops::apply(Change::Group, "1234567,5"), QString("1.234.567,5"));
        QCOMPARE(textops::apply(Change::Ungroup, "1.234.567,5"), QString("1234567,5"));
        textops::setNumberLocale(nullptr);
    }

    // ---------------------------------------------------------------- the person's own rules for what they copy
    void copyRules() {
        Rule code;
        code.when = "app";
        code.match = "Code.exe";
        code.then = "tag";
        code.tag = "#code";
        Rule docs;
        docs.when = "site";
        docs.match = "https://www.Docs.Google.com/";
        docs.then = "plain";
        Rule orders;
        orders.when = "words";
        orders.match = "ORDER-";
        orders.then = "skip";
        Rule pins;
        pins.when = "pattern";
        pins.match = "^\\d{4}$";
        pins.then = "hide";
        Rule broken;
        broken.when = "pattern";
        broken.match = "([a-";
        broken.then = "skip";
        Rule noTag;
        noTag.then = "tag";
        noTag.match = "x.exe";
        QVERIFY(rules::valid(code) && rules::valid(docs) && rules::valid(orders) && rules::valid(pins));
        QVERIFY(!rules::valid(broken));
        QVERIFY(!rules::valid(noTag));
        const QList<Rule> list = {code, docs, orders, pins, broken};

        rules::Outcome o = rules::apply(list, {"code.EXE", {}, "int main() {}"});
        QCOMPARE(o.tags, QStringList({"code"}));
        QVERIFY(!o.skip && !o.plain && !o.hide);
        o = rules::apply(list, {"Code", {}, "x"});  // without .exe
        QCOMPARE(o.tags, QStringList({"code"}));
        o = rules::apply(list, {"chrome.exe", "sheets.docs.google.com", "Total"});
        QVERIFY(o.plain && o.tags.isEmpty());
        o = rules::apply(list, {"chrome.exe", "google.com", "Total"});  // the site's parent isn't the site
        QVERIFY(!o.plain);
        o = rules::apply(list, {"Code.exe", {}, "Your order-1182 is on its way"});
        QVERIFY(o.skip);
        QCOMPARE(o.skippedBy, 2);
        o = rules::apply(list, {"notepad.exe", {}, "4471"});
        QVERIFY(o.hide && !o.skip);
        o = rules::apply(list, {"notepad.exe", {}, ""});  // a picture: no words in it
        QVERIFY(!o.hide && !o.skip);

        // the page a browser says it copied from, or a copied link's own site
        const QByteArray cf = "Version:0.9\r\nStartHTML:0000000105\r\nEndHTML:0000000200\r\nStartFragment:0000000141\r\nEndFragment:0000000164\r\n"
                              "SourceURL:https://docs.google.com/document/d/1/edit\r\n<html><body><!--StartFragment-->Total<!--EndFragment--></body></html>";
        QCOMPARE(rules::siteOf(cf, "Total"), QString("docs.google.com"));
        QCOMPARE(rules::siteOf({}, "https://www.example.com/a?b=c"), QString("example.com"));
        QCOMPARE(rules::siteOf({}, "just words"), QString());
        QCOMPARE(rules::siteOf("<html><body>SourceURL:https://evil.example/</body></html>", "x"), QString());  // only in its header
        QVERIFY(rules::sameSite("a.b.example.com", "example.com"));
        QVERIFY(!rules::sameSite("notexample.com", "example.com"));

        // kept in settings.ini as lines, a pattern with | in it too
        Rule bars = pins;
        bars.match = "a|b|c";
        const QList<Rule> back = rules::load(rules::store({code, docs, bars, broken}));
        QCOMPARE(back.size(), 3);  // the broken one isn't read back
        QVERIFY(back[0] == code);
        QCOMPARE(back[2].match, QString("a|b|c"));

        // in words, for the list in Settings
        QCOMPARE(rules::whenText(code, "Visual Studio Code"), QString("Copied in Visual Studio Code"));
        QCOMPARE(rules::whenText(docs), QString("Copied from docs.google.com"));
        QCOMPARE(rules::thenText(code), QString("Add the tag #code"));

        // the list in Settings: a row for each, and the dialog that adds one
        const QList<Rule> before = settings().copyRules;
        settings().copyRules = {code, orders};
        {
            QTemporaryDir dir;
            History h(dir.filePath("h.egvault"));
            h.open();
            QTRY_COMPARE(h.state(), History::State::Ready);
            Host host;
            SettingsPage page(&h, &host);
            bool found = false;
            for (QLabel* l : page.findChildren<QLabel*>()) found = found || l->text() == "The text has \u201cORDER-\u201d";
            QVERIFY(found);
        }
        settings().copyRules = before;
    }

    // ---------------------------------------------------------------- names, and erasing later
    void namesAndErasingLater() {
        // the time it's erased, written only when there is one, so older versions still read the rest
        Entry e;
        e.id = 9;
        e.time = e.first = 1700000000000;
        e.text = "gate code 4471";
        e.title = "Gate";
        e.hash = entry::hashText(e.text);
        QCOMPARE(quint8(e.save().at(0)), quint8(2));
        e.forgetAt = 1700000360000;
        QCOMPARE(quint8(e.save().at(0)), quint8(4));
        EntryPtr back = Entry::load(e.save());
        QVERIFY(back);
        QCOMPARE(back->forgetAt, qint64(1700000360000));
        QCOMPARE(back->title, QString("Gate"));

        QTemporaryDir dir;
        const QString p = dir.filePath("h.egvault");
        quint64 named = 0, once = 0, hour = 0;
        {
            History h(p);
            h.open();
            QTRY_COMPARE(h.state(), History::State::Ready);
            const EntryPtr a = h.add(textEntry("https://staging.example.com:8443/admin"));
            const EntryPtr b = h.add(textEntry("gate code 4471"));
            const EntryPtr c = h.add(textEntry("meet.example.com/abc"));
            named = a->id;
            once = b->id;
            hour = c->id;
            h.setTitle(a->id, "  Server address   for the test site ");
            QCOMPARE(a->title, QString("Server address for the test site"));
            QVERIFY(a->matches("server test"));  // search finds it by its name
            h.setForget({b->id}, 0, true);
            QVERIFY(b->forgetOnce());
            QCOMPARE(entry::forgetText(*b), QString("Erased after it's used"));
            h.setForget({c->id}, QDateTime::currentMSecsSinceEpoch() + 3600000, false);
            h.setPinned({c->id}, true);  // pinned or not
            QVERIFY(entry::forgetText(*c).startsWith("Erased at") || entry::forgetText(*c).startsWith("Erased tomorrow"));
        }
        History h(p);
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        QCOMPARE(h.find(named)->title, QString("Server address for the test site"));
        QVERIFY(h.find(once)->forgetOnce());
        QVERIFY(h.find(hour)->forgetAt > 0);
        // used once: gone in a moment, and not before
        h.used(h.find(once));
        QVERIFY(h.find(once));
        QTRY_VERIFY_WITH_TIMEOUT(!h.find(once), 5000);
        // its time came: gone, pinned as it is
        h.setForget({hour}, QDateTime::currentMSecsSinceEpoch() - 1, false);
        QVERIFY(!h.find(hour));
        // the name taken away
        h.setTitle(named, "");
        QVERIFY(h.find(named)->title.isEmpty());
        // "Don't erase it"
        h.setForget({named}, QDateTime::currentMSecsSinceEpoch() + 1000, false);
        h.setForget({named}, 0, false);
        QCOMPARE(h.find(named)->forgetAt, qint64(0));
        QVERIFY(entry::forgetText(*h.find(named)).isEmpty());
    }

    // ---------------------------------------------------------------- a colour from the screen
    void colourPicker() {
        QImage screen(600, 400, QImage::Format_RGB32);
        screen.fill(QColor("#f3f3f3"));
        QPainter(&screen).fillRect(QRect(100, 80, 120, 60), QColor("#3a7bd5"));
        std::unique_ptr<QWidget> w(ScreenPicker::previewColor(screen, QPoint(150, 100), nullptr));
        QVERIFY(w);
        QCOMPARE(w->size(), QSize(600, 400));
        const QImage shot = w->grab().toImage();
        // the screen as it is, undimmed, beside the magnifier
        QCOMPARE(shot.pixelColor(10, 390), QColor("#f3f3f3"));
        QCOMPARE(shot.pixelColor(110, 130), QColor("#3a7bd5"));
        // the magnifier: the colour, twelve times as big, where the screen has none of it
        bool big = false;
        for (int y = 150; y < 400 && !big; ++y)
            for (int x = 230; x < 600 && !big; ++x)
                big = shot.pixelColor(x, y) == QColor("#3a7bd5") && shot.pixelColor(x + 8, y + 8) == QColor("#3a7bd5");
        QVERIFY(big);
        // by the right and bottom edges it opens on the other side, still on the screen
        std::unique_ptr<QWidget> edge(ScreenPicker::previewColor(screen, QPoint(595, 395), nullptr));
        const QImage e2 = edge->grab().toImage();
        QCOMPARE(e2.pixelColor(598, 398), QColor("#f3f3f3"));
        bool there = false;
        for (int y = 150; y < 390 && !there; ++y) there = e2.pixelColor(520, y) != QColor("#f3f3f3");
        QVERIFY(there);
    }

    void linksAreCleaned() {
        auto clean = [](const QString& s, int want) {
            int n = -1;
            const QString r = textops::cleanLink(s, &n);
            if (n != want) qWarning() << s << "removed" << n << "not" << want;
            return r;
        };
        QCOMPARE(clean("https://example.com/page?utm_source=x&utm_medium=y&id=5#top", 2), QString("https://example.com/page?id=5#top"));
        QCOMPARE(clean("https://youtu.be/abc?si=XYZ", 1), QString("https://youtu.be/abc"));
        QCOMPARE(clean("https://www.youtube.com/watch?v=abc&si=XYZ&t=10", 1), QString("https://www.youtube.com/watch?v=abc&t=10"));
        QCOMPARE(clean("https://x.com/user/status/1?s=20&t=abc", 2), QString("https://x.com/user/status/1"));
        QCOMPARE(clean("https://www.google.co.uk/search?q=cats&sca_esv=1&ei=2&ved=3", 3), QString("https://www.google.co.uk/search?q=cats"));
        QCOMPARE(clean("https://a.com/?FBCLID=1", 1), QString("https://a.com/"));
        QCOMPARE(clean("https://shop.com/item?gclid=1&color=red", 1), QString("https://shop.com/item?color=red"));
        // what isn't tracking stays as it was
        QCOMPARE(clean("https://github.com/x/y?ref=main", 0), QString("https://github.com/x/y?ref=main"));
        QCOMPARE(clean("https://example.com/?s=20&t=5", 0), QString("https://example.com/?s=20&t=5"));
        QCOMPARE(clean("see https://a.com/?utm_source=x", 0), QString("see https://a.com/?utm_source=x"));
        QCOMPARE(clean("not a link", 0), QString("not a link"));
        QCOMPARE(clean("https://example.com/plain", 0), QString("https://example.com/plain"));
    }

    void textsAreCompared() {
        using P = textops::Piece;
        const QList<P> p = textops::compare("the red cat sat", "the blue cat sat down");
        QCOMPARE(p.size(), 5);
        QCOMPARE(p[0].kind, P::Same);
        QCOMPARE(p[0].text, QString("the "));
        QCOMPARE(p[1].kind, P::Removed);
        QCOMPARE(p[1].text, QString("red"));
        QCOMPARE(p[2].kind, P::Added);
        QCOMPARE(p[2].text, QString("blue"));
        QCOMPARE(p[3].text, QString(" cat sat"));
        QCOMPARE(p[4].kind, P::Added);
        QCOMPARE(p[4].text, QString(" down"));
        QCOMPARE(textops::compare("same", "same").size(), 1);
        // whatever the texts, the pieces give both of them back
        QRandomGenerator rnd(7);
        const QStringList words = {"a", "b", "cat", "dog", " ", "  ", "\n", ".", "é", "😀"};
        for (int round = 0; round < 200; ++round) {
            QString a, b;
            for (int i = int(rnd.bounded(30)); i > 0; --i) a += words[int(rnd.bounded(qsizetype(words.size())))];
            for (int i = int(rnd.bounded(30)); i > 0; --i) b += words[int(rnd.bounded(qsizetype(words.size())))];
            QString ga, gb;
            for (const P& x : textops::compare(a, b)) {
                if (x.kind != P::Added) ga += x.text;
                if (x.kind != P::Removed) gb += x.text;
            }
            QCOMPARE(ga, a);
            QCOMPARE(gb, b);
        }
    }

    // ---------------------------------------------------------------- QR codes
    void qrParts() {
        // ISO/IEC 18004's example: "01234567" in version 1-M
        const QByteArray data = QByteArray::fromHex("10200C566180EC11EC11EC11EC11EC11");
        QCOMPARE(qr::errorCorrection(data, 10).toHex().toUpper(), QByteArray("A524D4C1ED36C7872C55"));
        QCOMPARE(qr::formatBits(qr::Level::Medium, 0), 0x5412);
        QCOMPARE(qr::formatBits(qr::Level::Low, 0), 0x77C4);
        QCOMPARE(qr::formatBits(qr::Level::Quartile, 0), 0x355F);
        QCOMPARE(qr::formatBits(qr::Level::High, 0), 0x1689);
        QCOMPARE(qr::versionBits(7), 0x07C94);
        QCOMPARE(qr::versionBits(40), 0x28C69);
        // the data codewords of every version and level, as the standard's table has them
        const QList<QList<int>> table = {
            {19, 34, 55, 80, 108, 136, 156, 194, 232, 274, 324, 370, 428, 461, 523, 589, 647, 721, 795, 861,
             932, 1006, 1094, 1174, 1276, 1370, 1468, 1531, 1631, 1735, 1843, 1955, 2071, 2191, 2306, 2434, 2566, 2702, 2812, 2956},
            {16, 28, 44, 64, 86, 108, 124, 154, 182, 216, 254, 290, 334, 365, 415, 453, 507, 563, 627, 669,
             714, 782, 860, 914, 1000, 1062, 1128, 1193, 1267, 1373, 1455, 1541, 1631, 1725, 1812, 1914, 1992, 2102, 2216, 2334},
            {13, 22, 34, 48, 62, 76, 88, 110, 132, 154, 180, 206, 244, 261, 295, 325, 367, 397, 445, 485,
             512, 568, 614, 664, 718, 754, 808, 871, 911, 985, 1033, 1115, 1171, 1231, 1286, 1354, 1426, 1502, 1582, 1666},
            {9, 16, 26, 36, 46, 60, 66, 86, 100, 122, 140, 158, 180, 197, 223, 253, 283, 313, 341, 385,
             406, 442, 464, 514, 538, 596, 628, 661, 701, 745, 793, 845, 901, 961, 986, 1054, 1096, 1142, 1222, 1276},
        };
        for (int l = 0; l < 4; ++l)
            for (int v = 1; v <= 40; ++v)
                if (qr::dataCodewords(v, qr::Level(l)) != table[l][v - 1]) QFAIL(qPrintable(QString("level %1 version %2").arg(l).arg(v)));
        QCOMPARE(qr::maxBytes(), 2331);
    }

    void qrCodes() {
        qr::Code c = qr::encode("hello");
        QCOMPARE(c.version, 1);
        QCOMPARE(c.size, 21);
        QCOMPARE(c.level, qr::Level::High);  // room for more correction in the same size
        // the finders and the timing patterns
        for (const auto& [x, y] : {std::pair{0, 0}, std::pair{20, 0}, std::pair{0, 20}}) {
            QVERIFY(c.at(x, y));
            QVERIFY(c.at(x + (x ? -3 : 3), y + (y ? -3 : 3)));
            QVERIFY(!c.at(x + (x ? -1 : 1), y + (y ? -1 : 1)));
        }
        for (int i = 8; i <= 12; ++i) {
            QCOMPARE(c.at(i, 6), i % 2 == 0);
            QCOMPARE(c.at(6, i), i % 2 == 0);
        }
        QVERIFY(c.at(8, 21 - 8));  // the dark module
        const qr::Code link = qr::encode("https://example.com/some/longer/path?x=1");
        QCOMPARE(link.version, 3);
        QCOMPARE(qr::encode(QByteArray(2331, 'a')).version, 40);
        QVERIFY(qr::encode(QByteArray(2332, 'a')).isNull());
        const QImage img = qr::image(c, 4);
        QCOMPARE(img.width(), (21 + 8) * 4);
        QCOMPARE(img.pixelColor(0, 0), QColor(Qt::white));
        QCOMPARE(img.pixelColor(16, 16), QColor(Qt::black));
        // for checking with another reader: every code, written as rows of 0 and 1
        if (const QString dump = qEnvironmentVariable("EGCLIP_QR_DUMP"); !dump.isEmpty()) {
            QFile f(dump);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Text));
            const QList<QByteArray> samples = {"hello", "https://example.com/some/longer/path?x=1", QString("Grüße, 世界! 😀").toUtf8(), QByteArray(150, 'x'),
                                               QByteArray(500, 'k') + "end", QByteArray(1200, 'q'), QByteArray(2331, 'z')};
            for (const QByteArray& s : samples) {
                const qr::Code q = qr::encode(s);
                f.write("CODE " + s.toHex() + "\n");
                for (int y = 0; y < q.size; ++y) {
                    QByteArray row;
                    for (int x = 0; x < q.size; ++x) row += q.at(x, y) ? '1' : '0';
                    f.write(row + "\n");
                }
            }
        }
    }
    // ---------------------------------------------------------------- dragging out, rules per app, the quick list's key
    void dragsCarryWhatItemsHold() {
        History h(path("h8.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        QImage img(8, 6, QImage::Format_RGB32);
        img.fill(Qt::red);
        QByteArray png;
        QBuffer b(&png);
        b.open(QIODevice::WriteOnly);
        img.save(&b, "PNG");
        auto pic = std::make_shared<Entry>();
        pic->kind = Kind::Picture;
        pic->hash = entry::hashBytes(png);
        pic->pictureSize = img.size();
        pic->pictureBytes = png.size();
        h.add(pic, png);
        auto files = std::make_shared<Entry>();
        files->kind = Kind::Files;
        files->text = "C:\\Windows\\notepad.exe";
        files->hash = entry::hashText(files->text);
        h.add(files);
        h.add(textEntry("some words"));
        h.add(textEntry("https://example.com/page"));
        HistoryModel m(&h);
        QCOMPARE(m.rowCount(), 4);
        QVERIFY(m.flags(m.index(0)) & Qt::ItemIsDragEnabled);
        std::unique_ptr<QMimeData> link(m.mimeData({m.index(0)}));
        QCOMPARE(link->text(), QString("https://example.com/page"));
        QCOMPARE(link->urls().value(0), QUrl("https://example.com/page"));
        std::unique_ptr<QMimeData> two(m.mimeData({m.index(1), m.index(0)}));
        QCOMPARE(two->text(), QString("https://example.com/page\nsome words"));  // as the list has them
        std::unique_ptr<QMimeData> f(m.mimeData({m.index(2)}));
        QVERIFY(f->urls().value(0).isLocalFile());
        std::unique_ptr<QMimeData> p(m.mimeData({m.index(3)}));
        QCOMPARE(qvariant_cast<QImage>(p->imageData()).size(), QSize(8, 6));

        Settings& s = settings();
        const QStringList was = s.plainApps;
        s.plainApps = {"WINWORD.EXE"};
        QVERIFY(s.pastesPlain("winword.exe"));
        QVERIFY(!s.pastesPlain("notepad.exe"));
        QVERIFY(!s.pastesPlain({}));
        s.plainApps = was;

        QCOMPARE(keymap::text("quick"), QString("Win+Alt+C"));
        QCOMPARE(keymap::find("quick")->scope, keymap::Scope::Anywhere);
        QCOMPARE(keymap::owner("lock", QKeySequence("Meta+Alt+C")), QString("quick"));
    }

    // ---------------------------------------------------------------- backups
    void backupNames() {
        const QDateTime t(QDate(2026, 12, 4), QTime(19, 30), QTimeZone::LocalTime);
        QCOMPARE(backup::fileName(t), QStringLiteral("Keepsake backup 2026-12-04 19.30.keepsake"));
        QCOMPARE(backup::timeOf(QStringLiteral("Keepsake backup 2026-12-04 19.30.keepsake")), t);
        QCOMPARE(backup::timeOf(QStringLiteral("Keepsake backup 2026-12-04 19.30 (2).keepsake")), t);
        QVERIFY(!backup::timeOf(QStringLiteral("Keepsake backup soon.keepsake")).isValid());
        QVERIFY(!backup::timeOf(QStringLiteral("notes.keepsake")).isValid());

        // newest first, by the time in the name; other files stay out, and only the oldest go
        const QString folder = path("backups");
        QDir().mkpath(folder);
        for (const char* n : {"Keepsake backup 2026-12-01 09.00.keepsake", "Keepsake backup 2026-12-03 09.00.keepsake",
                              "Keepsake backup 2026-12-02 09.00.keepsake", "my export.keepsake", "Keepsake backup 2026-12-03 09.00 (2).keepsake"}) {
            QFile f(QDir(folder).filePath(QLatin1String(n)));
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        const QStringList there = backup::existing(folder);
        QCOMPARE(there.size(), 4);
        QVERIFY(there.first().endsWith("2026-12-03 09.00 (2).keepsake"));
        QVERIFY(there.last().endsWith("2026-12-01 09.00.keepsake"));
        const QStringList gone = backup::beyond(there, 2);
        QCOMPARE(gone.size(), 2);
        QVERIFY(gone.last().endsWith("2026-12-01 09.00.keepsake"));
        QVERIFY(backup::beyond(there, 10).isEmpty());

        // due: a day (an hour early is on time), or a week; never, and a clock that went back, are due at once
        const qint64 h = 3600 * 1000, day = 24 * h, now = QDateTime::currentMSecsSinceEpoch();
        QVERIFY(backup::due(0, 1, now));
        QVERIFY(backup::due(now + h, 1, now));
        QVERIFY(!backup::due(now - 22 * h, 1, now));
        QVERIFY(backup::due(now - 23 * h, 1, now));
        QVERIFY(!backup::due(now - 6 * day, 7, now));
        QVERIFY(backup::due(now - 7 * day, 7, now));
    }

    // a backup is locked with a key made once from its password, kept for the account, and opens with the password
    void backupKeyOpensWithPassword() {
        const vault::PasswordKey key = vault::makeKey(QStringLiteral("backup pw 42"));
        QVERIFY(key.valid());
        QCOMPARE(vault::PasswordKey::load(key.save()).kek, key.kek);
        QVERIFY(!vault::PasswordKey::load(QByteArray("rubbish")).valid());
        const QByteArray kept = backup::protectKey(key);
        QVERIFY(!kept.isEmpty());
        QVERIFY(!kept.contains(key.kek));
        const vault::PasswordKey back = backup::openKey(kept);
        QVERIFY(back.valid());
        QCOMPARE(back.kek, key.kek);
        QCOMPARE(back.salt, key.salt);
        QVERIFY(!backup::openKey(QByteArray("not kept")).valid());

        History h(path("hb.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        h.add(textEntry("kept in a backup"));
        h.add(textEntry("and this"));
        const QString out = path("Keepsake backup 2026-12-04 19.30.keepsake");
        bool done = false;
        vault::Status status = vault::Status::CantWrite;
        h.exportTo(out, back, h.items(), true, &h, [&](vault::Status s) {
            done = true;
            status = s;
        });
        QTRY_VERIFY(done);
        QCOMPARE(status, vault::Status::Ok);
        QCOMPARE(transfer::read(out).status, vault::Status::NeedPassword);
        QCOMPARE(transfer::read(out, "backup pw 41").status, vault::Status::WrongPassword);
        const transfer::Loaded l = transfer::read(out, "backup pw 42");
        QCOMPARE(l.status, vault::Status::Ok);
        QCOMPARE(l.items.size(), 2);
        vault::Header head;
        QCOMPARE(vault::File::peek(out, &head), vault::Status::Ok);
        QCOMPARE(head.lock, vault::Lock::Password);  // no Windows account in it: it opens on any PC
        // two backups with the same key: different files, different keys inside
        const QString out2 = path("second.keepsake");
        done = false;
        h.exportTo(out2, back, h.items(), true, &h, [&](vault::Status s) {
            done = true;
            status = s;
        });
        QTRY_VERIFY(done);
        vault::Header head2;
        QCOMPARE(vault::File::peek(out2, &head2), vault::Status::Ok);
        QVERIFY(head.fileId != head2.fileId);
        QVERIFY(head.wrapped != head2.wrapped);
    }

    // ---------------------------------------------------------------- translations
    void translations() {
        const QString folder = path("tx");
        QDir().mkpath(folder);
        QFile f(QDir(folder).filePath("xx.tsv"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#name\tTestish\n# a note\nOpen file\tFile open\nTwo lines\tLine one\\nline two\nTab\\tthere\tWith\\ta tab\nUntranslated\t\n");
        f.close();
        i18n::setFolder(folder);
        bool listed = false;
        for (const i18n::Language& l : i18n::languages()) listed = listed || (l.id == "xx" && l.name == "Testish");
        QVERIFY(listed);
        i18n::set("xx");
        QCOMPARE(i18n::current(), QStringLiteral("xx"));
        QCOMPARE(tx("Open file"), QStringLiteral("File open"));
        QCOMPARE(tx("Two lines"), QStringLiteral("Line one\nline two"));
        QCOMPARE(tx("Tab\tthere"), QStringLiteral("With\ta tab"));
        QCOMPARE(tx("Untranslated"), QStringLiteral("Untranslated"));  // an empty translation is none
        QCOMPARE(tx("Not in the table"), QStringLiteral("Not in the table"));
        i18n::set("xx-YY");  // a region of it: the language itself
        QCOMPARE(i18n::current(), QStringLiteral("xx"));
        i18n::set("zz");  // none: English
        QCOMPARE(i18n::current(), QStringLiteral("en"));
        QCOMPARE(tx("Open file"), QStringLiteral("Open file"));
        i18n::setFolder({});
        i18n::set("en");
        // every built-in table: English, a tab, the language's words; the %1s it was given, and nothing else in braces lost
        for (const QString& name : QDir(":/translations").entryList({"*.tsv"})) {
            QFile t(":/translations/" + name);
            QVERIFY(t.open(QIODevice::ReadOnly | QIODevice::Text));
            int n = 0;
            for (const QByteArray& raw : t.readAll().split('\n')) {
                ++n;
                const QString line = QString::fromUtf8(raw);
                if (line.isEmpty() || line.startsWith('#')) continue;
                const QStringList parts = line.split('\t');
                const QString where = name + ":" + QString::number(n) + " ";
                QVERIFY2(parts.size() == 2, qPrintable(where + "has " + QString::number(parts.size()) + " parts"));
                QVERIFY2(!parts[1].trimmed().isEmpty(), qPrintable(where + "is empty"));
                for (int k = 1; k <= 9; ++k) {
                    const QString mark = QStringLiteral("%") + QString::number(k);
                    QVERIFY2(parts[0].count(mark) <= parts[1].count(mark) && (parts[0].contains(mark) == parts[1].contains(mark)),
                             qPrintable(where + mark + ": " + line));
                }
                QVERIFY2(parts[0].count(QStringLiteral("\\n")) == 0 || parts[1].contains(QStringLiteral("\\n")), qPrintable(where + "lost a line break"));
            }
        }
    }

    // Explorer's DisabledHotkeys: Win+V given up, and given back, the other letters left as they were
    void winVLetters() {
        QCOMPARE(winsys::withLetter("", 'V', true), QStringLiteral("V"));
        QCOMPARE(winsys::withLetter("EX", 'V', true), QStringLiteral("EXV"));
        QCOMPARE(winsys::withLetter("EvX", 'V', true), QStringLiteral("EXV"));
        QCOMPARE(winsys::withLetter("EVX", 'V', false), QStringLiteral("EX"));
        QCOMPARE(winsys::withLetter("V", 'V', false), QString());
        QCOMPARE(winsys::withLetter("E", 'V', false), QStringLiteral("E"));
    }

    // a crash report: where it was, and nothing else; the page it's sent to gets every part encoded
    void crashReports() {
        QVERIFY(!crash::windowsVersion().isEmpty());
        QVERIFY(crash::windowsVersion().startsWith("10.0."));
        if (!crash::canReport()) QVERIFY(crash::reportUrl("t", "b").isEmpty());
    }

    // A big history, for how long things take and how much memory they need: EGCLIP_BIG=20000 (items) runs it
    void bigHistory() {
        const int n = qEnvironmentVariableIntValue("EGCLIP_BIG");
        if (n <= 0) QSKIP("EGCLIP_BIG=<items> runs it");
        const int pictures = n / 60;  // a picture in sixty: screenshots, about 300 KB each
        auto memory = [] {
            PROCESS_MEMORY_COUNTERS_EX m{};
            GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m));
            return double(m.PrivateUsage) / (1024 * 1024);
        };
        const double before = memory();
        const QStringList words = QStringLiteral(
                                      "the a meeting report invoice project code function return value Thursday street address password note "
                                      "email order delivery photo budget design review draft final version client server error fix build test "
                                      "release customer quarter numbers table chart summary list idea plan")
                                      .split(' ');
        QRandomGenerator rng(42);
        auto sentence = [&](int len) {
            QStringList w;
            for (int i = 0; i < len; ++i) w << words[int(rng.bounded(int(words.size())))];
            return w.join(' ');
        };
        QImage img(1280, 720, QImage::Format_RGB32);
        const QString file = path("big.egvault");
        QElapsedTimer t;
        {
            History h(file);
            h.open();
            QTRY_COMPARE(h.state(), History::State::Ready);
            settings().maxItems = 0;
            t.start();
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            for (int i = 0; i < n; ++i) {
                const qint64 when = now - qint64(n - i) * 60000;
                if (pictures && i % 60 == 30) {
                    for (int y = 0; y < img.height(); y += 8) img.scanLine(y)[i % 1000] = uchar(i);  // each one different
                    img.fill(QColor::fromHsv(i % 360, 120, 200));
                    QPainter p(&img);
                    p.drawText(QRect(0, 0, 1280, 720), Qt::AlignCenter | Qt::TextWordWrap, sentence(200));
                    p.end();
                    QByteArray png;
                    QBuffer b(&png);
                    b.open(QIODevice::WriteOnly);
                    img.save(&b, "PNG");
                    auto pic = std::make_shared<Entry>();
                    pic->kind = Kind::Picture;
                    pic->hash = entry::hashBytes(png);
                    pic->pictureSize = img.size();
                    pic->pictureBytes = png.size();
                    pic->time = pic->first = when;
                    h.add(pic, png);
                } else if (i % 10 == 3) {
                    h.add(textEntry(QStringLiteral("https://example.com/%1/%2?id=%3").arg(words[i % words.size()]).arg(i).arg(rng.generate()), when));
                } else {
                    h.add(textEntry(sentence(5 + int(rng.bounded(i % 7 == 0 ? 400 : 40))) + QStringLiteral(" #%1").arg(i), when));
                }
            }
            const qint64 adding = t.elapsed();
            h.flush();
            qInfo("added %d items (%d pictures) in %.1f s, then on the disk in %.1f s", n, pictures, adding / 1000.0, t.elapsed() / 1000.0);
            QCOMPARE(h.items().size(), qsizetype(n));
        }
        qInfo("history file: %.1f MB", QFileInfo(file).size() / (1024.0 * 1024.0));
        const double empty = memory();
        t.start();
        History h(file);
        h.open();
        QTRY_COMPARE_WITH_TIMEOUT(h.state(), History::State::Ready, 600000);
        qInfo("opened in %.2f s; memory: %.0f MB more than before (%.0f MB before it was made)", t.elapsed() / 1000.0, memory() - empty, before);
        HistoryModel m(&h);
        for (const char* q : {"invoice", "meeting thursday", "example.com", "zzzz nothing", "#19999", "invocie", "meetnig thursdya", "relaese", "custmer qaurter"}) {
            t.start();
            m.setSearch(QString::fromLatin1(q));
            const int rows = m.rowCount();
            qInfo("search \"%s\": %d found (close ones from %d) in %lld ms", q, rows, m.closeFrom(), t.elapsed());
        }
        for (const char* typing : {"meetnig thursdya", "custmer qaurter numbers"}) {
            m.setSearch({});
            const QString typed = QString::fromLatin1(typing);
            qint64 slowest = 0, all = 0;
            for (int n = 1; n <= typed.size(); ++n) {
                t.start();
                m.setSearch(typed.left(n));
                slowest = std::max(slowest, t.elapsed());
                all += t.elapsed();
            }
            qInfo("typing \"%s\" a letter at a time: %lld ms at most, %lld ms in all", typing, slowest, all);
        }
        m.setSearch({});
        t.start();
        m.setFilter(HistoryModel::Pictures);
        qInfo("only pictures: %d in %lld ms", m.rowCount(), t.elapsed());
        m.setFilter(HistoryModel::All);
        t.start();
        h.add(textEntry(QStringLiteral("one more, at the top")));
        qInfo("one more copy: %lld ms", t.elapsed());

        // a backup of all of it
        const vault::PasswordKey key = vault::makeKey(QStringLiteral("big backup"));
        bool done = false;
        vault::Status st = vault::Status::CantWrite;
        t.start();
        h.exportTo(path("big backup.keepsake"), key, h.items(), true, &h, [&](vault::Status s) {
            done = true;
            st = s;
        });
        QTRY_VERIFY_WITH_TIMEOUT(done, 600000);
        QCOMPARE(st, vault::Status::Ok);
        qInfo("backup of everything: %.1f s, %.1f MB", t.elapsed() / 1000.0, QFileInfo(path("big backup.keepsake")).size() / (1024.0 * 1024.0));

        // deleting a thousand, with "erase at once": the file written anew
        QList<quint64> ids;
        for (int i = 0; i < 1000; ++i) ids << h.items().at(i * 10)->id;
        t.start();
        h.remove(ids);
        h.commitRemovals();
        h.flush();
        qInfo("1000 deleted, the file written anew: %.1f s", t.elapsed() / 1000.0);
    }

    // what a terminal or a script asks of the running Keepsake
    void commands() {
        History h(path("h9.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        h.add(textEntry("older", 1000));
        h.add(textEntry("newer", 2000));
        h.addSnippet("A snippet", "isn't counted");
        Host host;
        Watcher watcher(&host, &h);
        MainWindow w(&h, &watcher, &host);
        QCOMPARE(w.checkCommands({"--paste", "1"}), 1);
        QCOMPARE(w.checkCommands({"--copy", "2"}), 1);
        QCOMPARE(w.checkCommands({"--copy", "3"}), 3);  // two items: the snippet is left out
        QCOMPARE(w.checkCommands({"--paste", "0"}), 3);
        QCOMPARE(w.checkCommands({"--show"}), 1);
        w.runCommands({"--pause", "5"});
        QVERIFY(watcher.paused());
        QVERIFY(watcher.pausedUntil() > QDateTime::currentMSecsSinceEpoch() + 4 * 60000);
        w.runCommands({"--resume"});
        QVERIFY(!watcher.paused());
        QCOMPARE(watcher.pausedUntil(), 0);
        w.runCommands({"--pause"});  // until it's turned on again
        QVERIFY(watcher.paused());
        QCOMPARE(watcher.pausedUntil(), 0);
        watcher.setPaused(false);
    }

    // ---------------------------------------------------------------- the security patch
    // Copied text that is HTML is never shown as HTML: rich text loads the pictures it names, and from a network path
    // (\\server\x.png) Windows signs in to that server, giving it a hash of the password.
    void nothingCopiedIsReadAsHtml() {
        theme::keepLabelsPlain(*qApp);
        const QString png = path("probe.png");
        QImage picture(80, 80, QImage::Format_RGB32);
        picture.fill(Qt::red);
        QVERIFY(picture.save(png));
        const QString tag = QStringLiteral("<img src=\"%1\">").arg(QUrl::fromLocalFile(png).toString());
        {  // the danger itself: a rich label loads the picture, and is as tall as it
            QLabel rich;
            rich.setTextFormat(Qt::RichText);
            rich.setText(tag);
            QVERIFY(rich.sizeHint().height() >= 80);
        }
        {  // a label as Qt makes them shows it as text, made in its window or put there later
            QWidget w;
            auto* inside = new QLabel(tag, &w);
            auto* added = new QLabel(tag);
            auto* v = new QVBoxLayout(&w);
            v->addWidget(inside);
            v->addWidget(added);
            w.show();
            QCOMPARE(inside->textFormat(), Qt::PlainText);
            QCOMPARE(added->textFormat(), Qt::PlainText);
            QVERIFY(added->sizeHint().height() < 80);
        }
        // tooltips too
        QToolTip::showText(QPoint(40, 40), tag);
        int tips = 0;
        for (QWidget* t : QApplication::topLevelWidgets())
            if (auto* l = qobject_cast<QLabel*>(t); l && t->inherits("QTipLabel")) {
                ++tips;
                QCOMPARE(l->textFormat(), Qt::PlainText);
            }
        QToolTip::hideText();
        if (!tips) qInfo("no tooltip window here: tooltips weren't checked");

        // Keepsake's own window, with an item that is HTML in every part: its text, its name, its app and its tag
        History h(path("html.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        EntryPtr e = textEntry(tag, 1000);
        e->source = tag;
        e->tags << QStringLiteral("x<img>");
        const EntryPtr kept = h.add(e);
        h.setTitle(kept->id, tag);
        Host host;
        Watcher watcher(&host, &h);
        MainWindow w(&h, &watcher, &host);
        w.resize(900, 620);
        w.show();
        auto* list = w.findChild<QListView*>();
        QVERIFY(list);
        list->setCurrentIndex(list->model()->index(0, 0));
        QApplication::processEvents();
        int shown = 0;
        for (QLabel* l : w.findChildren<QLabel*>()) {
            if (!l->text().contains(QLatin1String("probe.png"))) continue;
            ++shown;
            const bool rich = l->textFormat() == Qt::RichText || (l->textFormat() == Qt::AutoText && Qt::mightBeRichText(l->text()));
            QVERIFY2(!rich || !l->text().contains(QLatin1String("<img")), qPrintable(l->text()));
        }
        qInfo("%d labels showed the item's HTML, all as text", shown);
    }

    // Copy as Markdown reads a web page's HTML: what it links to (style sheets, background pictures) isn't fetched
    void markdownFetchesNothing() {
        const QString css = path("bold.css");
        writeFile(css, "p { font-weight: bold; }");
        const QString page = QStringLiteral("<html><head><link rel=\"stylesheet\" type=\"text/css\" href=\"%1\"></head>"
                                            "<body><p>plain words</p></body></html>")
                                 .arg(QUrl::fromLocalFile(css).toString());
        QTextDocument any;  // the danger itself: Qt's own document reads the style sheet
        any.setHtml(page);
        QVERIFY(any.toMarkdown().contains(QLatin1String("**")));
        QCOMPARE(textops::markdownOf(page), QStringLiteral("plain words"));
        QCOMPARE(textops::markdownOf(QStringLiteral("<p><b>bold</b> and not</p>")), QStringLiteral("**bold** and not"));
    }

    // a CSV export opened in a spreadsheet runs nothing; imported again, everything is as it was
    void csvRunsNoFormulas() {
        const QStringList texts = {"=HYPERLINK(\"https://example.com\",\"click\")", "@SUM(1+1)", "+1 555 0100", "-5 degrees",
                                   "\t=1+1", "'=as written", "''@twice", "'just a quote", "plain"};
        QList<EntryPtr> items;
        for (int i = 0; i < texts.size(); ++i) items << textEntry(texts[i], 1000 + i);
        items.first()->source = QStringLiteral("=cmd|' /C calc'!A0");
        QVERIFY(transfer::writePlain(path("formulas.csv"), items, false).isEmpty());
        QFile f(path("formulas.csv"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QString csv = QString::fromUtf8(f.readAll());
        for (const QString& line : csv.split(QStringLiteral("\r\n"), Qt::SkipEmptyParts).mid(1)) {
            // every cell after the time and the kind: not one that starts as a formula
            const QString cells = line.section(u',', 2);
            const QString first = cells.startsWith(u'"') ? cells.mid(1) : cells;
            QVERIFY2(!QStringLiteral("=+-@\t\r").contains(first.front()), qPrintable(line));
        }
        QVERIFY(!csv.contains(QLatin1String(",=cmd")) && !csv.contains(QLatin1String(",\"=cmd")));
        const transfer::Loaded back = transfer::read(path("formulas.csv"));
        QCOMPARE(back.items.size(), texts.size());
        QStringList again;
        for (const EntryPtr& x : back.items) again << x->text;
        for (const QString& t : texts) QVERIFY2(again.contains(t), qPrintable(t));
        for (const EntryPtr& x : back.items)
            if (x->text.startsWith(QLatin1String("=HYPER"))) QCOMPARE(x->source, QStringLiteral("=cmd|' /C calc'!A0"));
    }

    // a rule's pattern that could take minutes on some copies isn't used
    void slowPatternsAreRefused() {
        for (const char* slow : {"(a+)+", "(\\w+\\s?)+$", "(.*)*x", "((ab)+c)*", "(a{2,})+", "(x|y+)+z"})
            QVERIFY2(rules::slowPattern(QString::fromLatin1(slow)), slow);
        for (const char* fine : {"^[0-9]{6}$", "\\bORD-\\d{6}\\b", "(ab)+", "[(+)]+", "\\(a+\\)+", "(a++)+", "(a{2,5})+", "(?:sk|pk)-[A-Za-z0-9]{20,}",
                                 "\\Q(a+)+\\E"})
            QVERIFY2(!rules::slowPattern(QString::fromLatin1(fine)), fine);
        Rule r;
        r.when = "pattern";
        r.then = "skip";
        r.match = "(\\w+\\s?)+$";
        QVERIFY(!rules::valid(r));
        r.match = "\\bORD-\\d{6}\\b";
        QVERIFY(rules::valid(r));
    }

    // what's made into a file's name is one Windows takes as a file
    void fileNamesAreSafe() {
        QCOMPARE(entry::fileName(QStringLiteral("..\\..\\Windows\\win.ini")), QStringLiteral("....Windowswin.ini"));
        QCOMPARE(entry::fileName(QStringLiteral("CON")), QStringLiteral("_CON"));
        QCOMPARE(entry::fileName(QStringLiteral("nul.backup")), QStringLiteral("_nul.backup"));
        QCOMPARE(entry::fileName(QStringLiteral("com1")), QStringLiteral("_com1"));
        QCOMPARE(entry::fileName(QStringLiteral("Console notes")), QStringLiteral("Console notes"));
        QCOMPARE(entry::fileName(QStringLiteral("a: b? c*. . ")), QStringLiteral("a b c"));
        QCOMPARE(entry::fileName(QStringLiteral("..")), QString());
        QCOMPARE(entry::fileName(QString::fromUtf8("tab\there\x01")), QStringLiteral("tab here"));
    }

    // Settings' pages, chosen by a tool that selects (Narrator, Voice Access, UI Automation) rather than by the keys: the
    // chosen page is the one shown
    // a button's icon has Windows' 8 px before its words; without words, it's in the middle again
    void iconRoom() {
        QPushButton b(theme::icon("copy"), "Copy");
        b.setIconSize(QSize(16, 16));
        theme::fitIcon(&b);
        QCOMPARE(b.iconSize(), QSize(20, 16));
        theme::fitIcon(&b);  // once is enough
        QCOMPARE(b.iconSize(), QSize(20, 16));
        b.setText(QString());
        theme::fitIcon(&b);
        QCOMPARE(b.iconSize(), QSize(16, 16));
        b.setText("Copy");
        theme::fitIcon(&b);
        QCOMPARE(b.iconSize(), QSize(20, 16));
        b.setIcon(theme::icon("paste"));  // a new icon on the same button: its own size, and the room again
        theme::fitIcon(&b);
        QCOMPARE(b.iconSize(), QSize(20, 16));
        QPushButton words("Only words");
        theme::fitIcon(&words);
        QVERIFY(words.icon().isNull());
    }

    void settingsPagesBySelection() {
        History h(path("h-pages.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        Host host;
        SettingsPage page(&h, &host);
        auto* nav = page.findChild<QListWidget*>("navList");
        QVERIFY(nav);
        QStackedWidget* stack = nullptr;  // the pages' own, and the settings found (one of them has another inside)
        for (QStackedWidget* s : page.findChildren<QStackedWidget*>())
            if (s->count() == nav->count() + 1) stack = s;
        QVERIFY(stack);
        nav->selectionModel()->select(nav->model()->index(SettingsPage::About, 0), QItemSelectionModel::ClearAndSelect);
        QCOMPARE(page.page(), int(SettingsPage::About));
        QCOMPARE(stack->currentIndex(), int(SettingsPage::About));
        nav->setCurrentRow(0);  // and the keys still work as they did
        QCOMPARE(stack->currentIndex(), 0);
        QCOMPARE(nav->selectedItems().size(), 1);
    }

    // Settings › Find a setting: the rows that fit, with their own controls, then back on their pages
    void findSetting() {
        History h(path("h-find.egvault"));
        h.open();
        QTRY_COMPARE(h.state(), History::State::Ready);
        Host host;
        SettingsPage page(&h, &host);
        auto* field = page.findChild<QLineEdit*>("findSetting");
        auto* nav = page.findChild<QListWidget*>("navList");
        auto* results = page.findChild<QScrollArea*>("foundSettings");
        QVERIFY(field && nav && results);
        Segmented* theme = nullptr;
        for (Segmented* c : page.findChildren<Segmented*>())
            if (c->accessibleName() == "Theme") theme = c;
        QVERIFY(theme);
        QWidget* home = theme->parentWidget()->parentWidget();  // the row's card
        nav->setCurrentRow(SettingsPage::Appearance);

        field->setText("dark mode");  // a word people use for it
        QVERIFY(page.searching());
        QCOMPARE(page.found().value(0), QString("Theme"));
        QVERIFY(results->isAncestorOf(theme));
        QCOMPARE(nav->currentRow(), -1);
        QVERIFY(nav->item(SettingsPage::Appearance)->data(Qt::UserRole + 1).toInt() >= 1);
        QCOMPARE(nav->item(SettingsPage::Backups)->data(Qt::UserRole + 1).toInt(), 0);
        field->setText("pasword");  // a letter missing
        QVERIFY(page.found().contains("Password"));
        field->setText("ctrl+l");  // its keys
        QCOMPARE(page.found().value(0), QString("Lock"));
        field->setText("lock");
        QVERIFY(page.found().contains("Lock when Windows locks"));
        QVERIFY(page.found().contains("Lock"));
        field->setText("rules");  // a part of a page, with a way there
        QCOMPARE(page.found().value(0), QString("Rules"));
        field->setText("qwertyuiop");
        QVERIFY(page.searching());
        QVERIFY(page.found().isEmpty());
        if (!portable()) {
            field->setText("desktop shortcut");
            QCOMPARE(page.found().value(0), QString("Icon on the desktop"));
        }
        field->setText("password");  // what changes while it's shown stays changed afterwards
        QLabel* changing = nullptr;
        for (QLabel* l : results->findChildren<QLabel*>())
            if (l->textFormat() == Qt::RichText && l->text().contains("<span")) changing = l;
        QVERIFY(changing);
        changing->setText("Changed meanwhile");
        field->setText("passwords");
        QCOMPARE(changing->text(), QString("Changed meanwhile"));  // no word of it fits now
        field->setText("password");
        QCOMPARE(changing->text(), QString("Changed meanwhile"));
        field->setText("light");  // one of its choices
        QCOMPARE(page.found().value(0), QString("Theme"));
        QVERIFY(results->isAncestorOf(theme));

        QVERIFY(page.endFinding());  // Esc: everything back where it was
        QVERIFY(!page.searching());
        QVERIFY(field->text().isEmpty());
        QCOMPARE(nav->currentRow(), int(SettingsPage::Appearance));
        QCOMPARE(theme->parentWidget()->parentWidget(), home);
        QVERIFY(!page.endFinding());
        QCOMPARE(changing->text(), QString("Changed meanwhile"));
        QVERIFY(nav->item(SettingsPage::Backups)->data(Qt::UserRole + 1).isNull());

        field->setText("backup");  // a page chosen while looking: the search ends there
        QVERIFY(page.searching());
        nav->setCurrentRow(SettingsPage::Backups);
        QVERIFY(!page.searching());
        QCOMPARE(page.page(), int(SettingsPage::Backups));
        QCOMPARE(theme->parentWidget()->parentWidget(), home);
    }

    // Settings › General › Icon on the desktop: a shortcut as the installer makes it, and only ours is taken away
    void desktopIcon() {
        const QString dir = path("desktop");
        QVERIFY(QDir().mkpath(dir));
        const QString link = dir + "/Keepsake.lnk";
        QVERIFY(!winsys::hasDesktopIcon(dir));
        QVERIFY(winsys::setDesktopIcon(true, dir));
        QVERIFY(QFileInfo(link).isShortcut());
        QCOMPARE(QFileInfo(link).symLinkTarget(), QCoreApplication::applicationFilePath());
        QVERIFY(winsys::hasDesktopIcon(dir));
        QVERIFY(winsys::setDesktopIcon(true, dir));  // there already
        QVERIFY(winsys::setDesktopIcon(false, dir));
        QVERIFY(!QFileInfo(link).isShortcut());
        QVERIFY(!winsys::hasDesktopIcon(dir));
        QVERIFY(QFile::link("C:/Windows/notepad.exe", link));  // someone else's, by that name
        QVERIFY(!winsys::hasDesktopIcon(dir));
        QVERIFY(winsys::setDesktopIcon(false, dir));
        QVERIFY(QFileInfo(link).isShortcut());
    }
};

QTEST_MAIN(Tests)
#include "tests.moc"
