#include "winrt.h"

#include <QPainter>
#include <QCoreApplication>
#include <QPointer>
#include <QRegularExpression>
#include <QStringList>
#include <thread>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <asyncinfo.h>
#include <inspectable.h>
#include <roapi.h>
#include <shellapi.h>
#include <winstring.h>

// The interfaces, as Windows' own metadata (System32\WinMetadata) lays them out: the methods in their order, after
// IInspectable's. Only what is called is typed; the rest keeps its place.
//
// Not in a namespace without a name: GCC would know every class of such a namespace, see that none of them makes these
// interfaces real, and take every call through them for one that can never happen (and leave it out). Windows makes
// them real, where GCC can't see.
namespace egabi {
struct IBuffer : public IInspectable {};  // passed along, never called
// asyncinfo.h names it, but no MinGW library has it
const IID IID_AsyncInfo = {0x00000036, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

template <typename T>
struct IAsyncOperation : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE put_Completed(void* handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Completed(void** handler) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResults(T* results) = 0;
};

// Windows.Security.Credentials
struct IKeyCredentialOperationResult : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Result(IBuffer** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(int* value) = 0;
};
struct IKeyCredential : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Name(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE RetrievePublicKeyWithDefaultBlobType(IBuffer** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE RetrievePublicKeyWithBlobType(int blobType, IBuffer** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestSignAsync(IBuffer* data, IAsyncOperation<IKeyCredentialOperationResult*>** value) = 0;
};
struct IKeyCredentialRetrievalResult : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Credential(IKeyCredential** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Status(int* value) = 0;
};
struct IKeyCredentialManagerStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE IsSupportedAsync(IAsyncOperation<boolean>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE RenewAttestationAsync(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE RequestCreateAsync(HSTRING name, int option, IAsyncOperation<IKeyCredentialRetrievalResult*>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE OpenAsync(HSTRING name, IAsyncOperation<IKeyCredentialRetrievalResult*>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE DeleteAsync(HSTRING name, IInspectable** value) = 0;
};
const IID IID_KeyCredentialManagerStatics = {0x6aac468b, 0x0ef1, 0x4ce0, {0x82, 0x90, 0x41, 0x06, 0xda, 0x6a, 0x63, 0xb5}};
constexpr int KEY_SUCCESS = 0, KEY_USER_CANCELED = 3, KEY_PREFERS_PASSWORD = 4;
constexpr int REPLACE_EXISTING = 0;

// Windows.Security.Cryptography
struct ICryptographicBufferStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Compare(IBuffer* a, IBuffer* b, boolean* same) = 0;
    virtual HRESULT STDMETHODCALLTYPE GenerateRandom(UINT32 length, IBuffer** buffer) = 0;
    virtual HRESULT STDMETHODCALLTYPE GenerateRandomNumber(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateFromByteArray(UINT32 length, BYTE* value, IBuffer** buffer) = 0;
    virtual HRESULT STDMETHODCALLTYPE CopyToByteArray(IBuffer* buffer, UINT32* length, BYTE** value) = 0;
};
const IID IID_CryptographicBufferStatics = {0x320b7e22, 0x3cb0, 0x4cdf, {0x86, 0x63, 0x1d, 0x28, 0x91, 0x00, 0x65, 0xeb}};

// Windows.Foundation.Collections.IVectorView<T>
template <typename T>
struct IVectorView : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetAt(UINT32 index, T* item) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(UINT32* size) = 0;
};

// Windows.Globalization
struct ILanguage : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_LanguageTag(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_DisplayName(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_NativeName(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Script(HSTRING* value) = 0;
};

// Windows.Media.Ocr and Windows.Graphics.Imaging
struct IOcrLine : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Words(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* value) = 0;
};
struct IOcrResult : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Lines(IVectorView<IOcrLine*>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_TextAngle(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Text(HSTRING* value) = 0;
};
struct IOcrEngine : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RecognizeAsync(IInspectable* bitmap, IAsyncOperation<IOcrResult*>** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_RecognizerLanguage(ILanguage** value) = 0;
};
struct IOcrEngineStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_MaxImageDimension(UINT32* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AvailableRecognizerLanguages(IVectorView<ILanguage*>** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE IsLanguageSupported(ILanguage* language, boolean* result) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryCreateFromLanguage(ILanguage* language, IOcrEngine** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryCreateFromUserProfileLanguages(IOcrEngine** result) = 0;
};
const IID IID_OcrEngineStatics = {0x5bffa85a, 0x3384, 0x3540, {0x99, 0x40, 0x69, 0x91, 0x20, 0xd4, 0x28, 0xa8}};
struct ISoftwareBitmapStatics : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Copy(IInspectable* source, IInspectable** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE Convert(IInspectable* source, int format, IInspectable** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE ConvertWithAlpha(IInspectable* source, int format, int alpha, IInspectable** result) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCopyFromBuffer(IBuffer* source, int format, INT32 width, INT32 height, IInspectable** result) = 0;
};
const IID IID_SoftwareBitmapStatics = {0xdf0385db, 0x672f, 0x4a9d, {0x80, 0x6e, 0xc2, 0x44, 0x2f, 0x34, 0x3e, 0x86}};
constexpr int BGRA8 = 87;

// Windows.ApplicationModel.DataTransfer: the clipboard's history (Win+V)
struct IRandomAccessStreamReference : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE OpenReadAsync(IAsyncOperation<IInspectable*>** op) = 0;  // a stream with its type
};
struct IDataPackageView : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Properties(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_RequestedOperation(int* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE ReportOperationCompleted(int value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_AvailableFormats(IInspectable** value) = 0;
    virtual HRESULT STDMETHODCALLTYPE Contains(HSTRING formatId, boolean* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDataAsync(HSTRING formatId, IInspectable** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetTextAsync(IAsyncOperation<HSTRING>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetCustomTextAsync(HSTRING formatId, IAsyncOperation<HSTRING>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetUriAsync(IInspectable** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetHtmlFormatAsync(IAsyncOperation<HSTRING>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetResourceMapAsync(IInspectable** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetRtfAsync(IAsyncOperation<HSTRING>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetBitmapAsync(IAsyncOperation<IRandomAccessStreamReference*>** op) = 0;
};
struct WinTime {
    INT64 UniversalTime;  // in 100 ns since 1601
};
struct IClipboardHistoryItem : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Id(HSTRING* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Timestamp(WinTime* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Content(IDataPackageView** value) = 0;
};
struct IClipboardHistoryItemsResult : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Status(int* value) = 0;  // 0 success, 1 access denied, 2 history off
    virtual HRESULT STDMETHODCALLTYPE get_Items(IVectorView<IClipboardHistoryItem*>** value) = 0;
};
struct IClipboardStatics2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE GetHistoryItemsAsync(IAsyncOperation<IClipboardHistoryItemsResult*>** op) = 0;
    virtual HRESULT STDMETHODCALLTYPE ClearHistory(boolean* result) = 0;
    virtual HRESULT STDMETHODCALLTYPE DeleteItemFromHistory(IClipboardHistoryItem* item, boolean* result) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetHistoryItemAsContent(IClipboardHistoryItem* item, int* result) = 0;
    virtual HRESULT STDMETHODCALLTYPE IsHistoryEnabled(boolean* result) = 0;
    virtual HRESULT STDMETHODCALLTYPE IsRoamingEnabled(boolean* result) = 0;
};
const IID IID_ClipboardStatics2 = {0xd2ac1b6a, 0xd29f, 0x554b, {0xb3, 0x03, 0xf0, 0x45, 0x23, 0x45, 0xfe, 0x02}};
}  // namespace egabi

namespace {
using namespace egabi;

// ---- plumbing
template <typename T>
struct Ref {  // releases what it holds
    T* p = nullptr;
    Ref() = default;
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    ~Ref() {
        if (p) p->Release();
    }
    T** put() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p; }
};

struct HString {
    HSTRING h = nullptr;
    explicit HString(const wchar_t* s) { WindowsCreateString(s, UINT32(wcslen(s)), &h); }
    ~HString() { WindowsDeleteString(h); }
};

template <typename I>
bool factory(const wchar_t* cls, const IID& iid, Ref<I>* out) {
    HString name(cls);
    return SUCCEEDED(RoGetActivationFactory(name.h, iid, reinterpret_cast<void**>(out->put()))) && *out;
}

// one thread, with WinRT, for one job
template <typename F>
void run(F job) {
    std::thread([job = std::move(job)]() mutable {
        const bool ro = SUCCEEDED(RoInitialize(RO_INIT_MULTITHREADED));
        job();
        if (ro) RoUninitialize();
    }).detach();
}

// the answer of a thread, in the window's thread, if what asked is still there. The guard is made where the question
// was asked (in the window's thread), never in the thread: what asked may be gone by the time it answers
template <typename F>
void answer(const QPointer<QObject>& c, F f) {
    QMetaObject::invokeMethod(qApp, [c, f] {
        if (c) f();
    }, Qt::QueuedConnection);
}

// until the operation is over; tick() runs now and then meanwhile. false: it failed or was cancelled
template <typename T, typename Tick>
bool await(IAsyncOperation<T>* op, T* result, Tick tick) {
    Ref<IAsyncInfo> info;
    if (!op || FAILED(op->QueryInterface(IID_AsyncInfo, reinterpret_cast<void**>(info.put())))) return false;
    AsyncStatus s = Started;
    for (int ms = 0; SUCCEEDED(info->get_Status(&s)) && s == Started; ms += 15) {
        Sleep(15);
        tick(ms);
    }
    return s == Completed && SUCCEEDED(op->GetResults(result));
}
template <typename T>
bool await(IAsyncOperation<T>* op, T* result) {
    return await(op, result, [](int) {});
}

QByteArray bytesOf(ICryptographicBufferStatics* cb, IBuffer* b) {
    UINT32 n = 0;
    BYTE* data = nullptr;
    if (!b || FAILED(cb->CopyToByteArray(b, &n, &data))) return {};
    QByteArray r(reinterpret_cast<const char*>(data), int(n));
    SecureZeroMemory(data, n);
    CoTaskMemFree(data);
    return r;
}

QString textOf(HSTRING h) {
    UINT32 n = 0;
    const wchar_t* s = WindowsGetStringRawBuffer(h, &n);
    return QString::fromWCharArray(s, int(n));
}

const wchar_t* KEY_NAME = L"Keepsake";
}  // namespace

namespace hello {
void available(QObject* ctx, std::function<void(bool)> done) {
    run([ctx = QPointer<QObject>(ctx), done] {
        bool yes = false;
        Ref<IKeyCredentialManagerStatics> m;
        Ref<IAsyncOperation<boolean>> op;
        boolean b = false;
        if (factory(L"Windows.Security.Credentials.KeyCredentialManager", IID_KeyCredentialManagerStatics, &m) && SUCCEEDED(m->IsSupportedAsync(op.put())) &&
            await(op.p, &b))
            yes = b;
        answer(ctx, [done, yes] { done(yes); });
    });
}

void sign(const QByteArray& data, bool create, QObject* ctx, std::function<void(Result, const QByteArray&)> done) {
    run([data, create, ctx = QPointer<QObject>(ctx), done] {
        Result r = Result::Failed;
        QByteArray signature;
        Ref<IKeyCredentialManagerStatics> m;
        Ref<ICryptographicBufferStatics> cb;
        // Windows shows its prompt behind the window that asked: it's brought forward once it's there
        bool forward = false;
        auto tick = [&forward](int ms) {
            if (forward || ms % 90) return;
            if (const HWND h = FindWindowW(L"Credential Dialog Xaml Host", nullptr)) {
                SetForegroundWindow(h);
                forward = true;
            }
        };
        if (!factory(L"Windows.Security.Credentials.KeyCredentialManager", IID_KeyCredentialManagerStatics, &m) ||
            !factory(L"Windows.Security.Cryptography.CryptographicBuffer", IID_CryptographicBufferStatics, &cb)) {
            answer(ctx, [done] { done(Result::Unavailable, {}); });
            return;
        }
        HString name(KEY_NAME);
        Ref<IAsyncOperation<IKeyCredentialRetrievalResult*>> got;
        Ref<IKeyCredentialRetrievalResult> found;
        int status = -1;
        const HRESULT asked = create ? m->RequestCreateAsync(name.h, REPLACE_EXISTING, got.put()) : m->OpenAsync(name.h, got.put());
        if (SUCCEEDED(asked) && await(got.p, found.put(), tick) && found && SUCCEEDED(found->get_Status(&status))) {
            if (status == KEY_SUCCESS) {
                Ref<IKeyCredential> key;
                Ref<IBuffer> in;
                Ref<IAsyncOperation<IKeyCredentialOperationResult*>> signing;
                Ref<IKeyCredentialOperationResult> signed_;
                Ref<IBuffer> out;
                QByteArray copy = data;
                forward = false;
                if (SUCCEEDED(found->get_Credential(key.put())) && key &&
                    SUCCEEDED(cb->CreateFromByteArray(UINT32(copy.size()), reinterpret_cast<BYTE*>(copy.data()), in.put())) &&
                    SUCCEEDED(key->RequestSignAsync(in.p, signing.put())) && await(signing.p, signed_.put(), tick) && signed_ &&
                    SUCCEEDED(signed_->get_Status(&status))) {
                    if (status == KEY_SUCCESS && SUCCEEDED(signed_->get_Result(out.put()))) {
                        signature = bytesOf(cb.p, out.p);
                        r = signature.size() >= 64 ? Result::Ok : Result::Failed;
                    } else if (status == KEY_USER_CANCELED || status == KEY_PREFERS_PASSWORD) {
                        r = Result::Canceled;
                    }
                }
            } else if (status == KEY_USER_CANCELED || status == KEY_PREFERS_PASSWORD) {
                r = Result::Canceled;
            } else {
                r = Result::Unavailable;  // not set up, or the key is gone
            }
        }
        answer(ctx, [done, r, signature] { done(r, signature); });
    });
}

void forget() {
    run([] {
        Ref<IKeyCredentialManagerStatics> m;
        if (!factory(L"Windows.Security.Credentials.KeyCredentialManager", IID_KeyCredentialManagerStatics, &m)) return;
        HString name(KEY_NAME);
        Ref<IInspectable> action;
        if (FAILED(m->DeleteAsync(name.h, action.put())) || !action) return;
        Ref<IAsyncInfo> info;
        if (FAILED(action->QueryInterface(IID_AsyncInfo, reinterpret_cast<void**>(info.put())))) return;
        AsyncStatus s = Started;
        for (int i = 0; i < 400 && SUCCEEDED(info->get_Status(&s)) && s == Started; ++i) Sleep(15);
    });
}
}  // namespace hello

namespace {
// Windows reads one language at a time: a reader for each one it has, the account's own first
struct Readers {
    std::vector<IOcrEngine*> engines;
    QStringList tags, scripts;  // "ja-JP", "Jpan"
    Readers() = default;
    Readers(const Readers&) = delete;
    Readers& operator=(const Readers&) = delete;
    ~Readers() {
        for (IOcrEngine* e : engines) e->Release();
    }
};

QString tagOf(ILanguage* l, QString* script = nullptr) {
    HSTRING h = nullptr;
    QString tag;
    if (SUCCEEDED(l->get_LanguageTag(&h))) {
        tag = textOf(h);
        WindowsDeleteString(h);
    }
    if (!script) return tag;
    h = nullptr;
    if (SUCCEEDED(l->get_Script(&h))) {
        *script = textOf(h);
        WindowsDeleteString(h);
    }
    return tag;
}

QStringList installed(IOcrEngineStatics* s) {
    QStringList tags;
    Ref<IVectorView<ILanguage*>> langs;
    UINT32 n = 0;
    if (FAILED(s->get_AvailableRecognizerLanguages(langs.put())) || !langs || FAILED(langs->get_Size(&n))) return tags;
    for (UINT32 i = 0; i < n; ++i) {
        Ref<ILanguage> l;
        if (SUCCEEDED(langs->GetAt(i, l.put())) && l) tags << tagOf(l.p);
    }
    return tags;
}

void makeReaders(IOcrEngineStatics* s, Readers* r) {
    auto add = [r](IOcrEngine* e) {
        Ref<ILanguage> l;
        QString tag, script;
        if (SUCCEEDED(e->get_RecognizerLanguage(l.put())) && l) tag = tagOf(l.p, &script);
        if (r->tags.contains(tag, Qt::CaseInsensitive)) {
            e->Release();
            return;
        }
        r->engines.push_back(e);
        r->tags << tag;
        r->scripts << script;
    };
    IOcrEngine* own = nullptr;
    if (SUCCEEDED(s->TryCreateFromUserProfileLanguages(&own)) && own) add(own);
    Ref<IVectorView<ILanguage*>> langs;
    UINT32 n = 0;
    if (FAILED(s->get_AvailableRecognizerLanguages(langs.put())) || !langs || FAILED(langs->get_Size(&n))) return;
    for (UINT32 i = 0; i < n && r->engines.size() < 8; ++i) {
        Ref<ILanguage> l;
        IOcrEngine* e = nullptr;
        if (SUCCEEDED(langs->GetAt(i, l.put())) && l && SUCCEEDED(s->TryCreateFromLanguage(l.p, &e)) && e) add(e);
    }
}

bool cjk(QChar c) {
    const QChar::Script s = c.script();
    return s == QChar::Script_Han || s == QChar::Script_Hiragana || s == QChar::Script_Katakana;
}

bool ofScript(QChar::Script s, const QString& script) {
    if (script == u"Cyrl") return s == QChar::Script_Cyrillic;
    if (script == u"Grek") return s == QChar::Script_Greek;
    if (script == u"Arab") return s == QChar::Script_Arabic;
    if (script == u"Hebr") return s == QChar::Script_Hebrew;
    if (script == u"Jpan") return s == QChar::Script_Han || s == QChar::Script_Hiragana || s == QChar::Script_Katakana;
    if (script == u"Hans" || script == u"Hant") return s == QChar::Script_Han;
    if (script == u"Kore") return s == QChar::Script_Hangul || s == QChar::Script_Han;
    return s == QChar::Script_Latin;
}

}  // namespace

namespace ocr {
// How well a reading fits. A reader that doesn't know a script still makes letters of its own out of it: the letters of
// the reader's own script count again when they're at least a third (a Russian reader reads English mostly as English,
// and an English one makes Latin letters out of Russian). A sign of Chinese, Japanese or Korean counts twice: it says
// about as much as a short word. Between readers of the Latin script, accents tip it (French read as French).
double fit(const QString& text, const QString& script) {
    double all = 0, own = 0, accents = 0;
    for (const QChar c : text) {
        if (!c.isLetterOrNumber()) continue;
        const QChar::Script s = c.script();
        const double w = (cjk(c) || s == QChar::Script_Hangul) ? 2 : 1;
        all += w;
        if (ofScript(s, script)) own += w;
        if (s == QChar::Script_Latin && c.unicode() > 0x7f) accents += 1;
    }
    if (script.isEmpty() || script == u"Latn") return all + accents / 2;
    return own * 3 >= all ? all + own : all * 0.9;
}

// Windows puts a space between every two signs of Chinese and Japanese: they're written without
QString joinSigns(const QString& line) {
    QString r;
    r.reserve(line.size());
    for (qsizetype i = 0; i < line.size(); ++i) {
        if (line[i] == u' ' && i > 0 && i + 1 < line.size() && cjk(line[i - 1]) && cjk(line[i + 1])) continue;
        r += line[i];
    }
    return r;
}

void available(QObject* ctx, std::function<void(bool)> done) {
    languages(ctx, [done](const QStringList& tags) { done(!tags.isEmpty()); });
}

void languages(QObject* ctx, std::function<void(const QStringList&)> done) {
    run([ctx = QPointer<QObject>(ctx), done] {
        Ref<IOcrEngineStatics> s;
        const QStringList tags = factory(L"Windows.Media.Ocr.OcrEngine", IID_OcrEngineStatics, &s) ? installed(s.p) : QStringList();
        answer(ctx, [done, tags] { done(tags); });
    });
}

void read(QImage picture, QObject* ctx, std::function<void(bool, const QString&)> done) {
    run([picture = std::move(picture), ctx = QPointer<QObject>(ctx), done]() mutable {
        bool ok = false;
        QString text;
        Ref<IOcrEngineStatics> statics;
        Readers readers;
        Ref<ISoftwareBitmapStatics> bitmaps;
        Ref<ICryptographicBufferStatics> cb;
        if (factory(L"Windows.Media.Ocr.OcrEngine", IID_OcrEngineStatics, &statics) && (makeReaders(statics.p, &readers), !readers.engines.empty()) &&
            factory(L"Windows.Graphics.Imaging.SoftwareBitmap", IID_SoftwareBitmapStatics, &bitmaps) &&
            factory(L"Windows.Security.Cryptography.CryptographicBuffer", IID_CryptographicBufferStatics, &cb)) {
            // on white (transparent parts read as black otherwise), twice as big (small text, as on a screen, is read much
            // better so), and no bigger than Windows reads
            UINT32 most = 0;
            statics->get_MaxImageDimension(&most);
            if (!most) most = 2600;
            QSize size = picture.size() * 2;
            if (qMax(size.width(), size.height()) > int(most)) size.scale(int(most), int(most), Qt::KeepAspectRatio);
            QImage img(size, QImage::Format_RGB32);
            img.fill(Qt::white);
            {
                QPainter p(&img);
                p.setRenderHint(QPainter::SmoothPixmapTransform);
                p.drawImage(img.rect(), picture);
            }
            Ref<IBuffer> buffer;
            Ref<IInspectable> bitmap;
            if (SUCCEEDED(cb->CreateFromByteArray(UINT32(img.sizeInBytes()), img.bits(), buffer.put())) &&
                SUCCEEDED(bitmaps->CreateCopyFromBuffer(buffer.p, BGRA8, img.width(), img.height(), bitmap.put()))) {
                // read in every language Windows has; the reading that fits best is the one
                double best = -1;
                for (size_t r = 0; r < readers.engines.size(); ++r) {
                    Ref<IAsyncOperation<IOcrResult*>> op;
                    Ref<IOcrResult> result;
                    Ref<IVectorView<IOcrLine*>> lines;
                    UINT32 n = 0;
                    if (FAILED(readers.engines[r]->RecognizeAsync(bitmap.p, op.put())) || !await(op.p, result.put()) || !result ||
                        FAILED(result->get_Lines(lines.put())) || !lines || FAILED(lines->get_Size(&n)))
                        continue;
                    // line by line: the result's own text puts them all on one
                    QStringList all;
                    for (UINT32 i = 0; i < n; ++i) {
                        Ref<IOcrLine> line;
                        HSTRING h = nullptr;
                        if (SUCCEEDED(lines->GetAt(i, line.put())) && line && SUCCEEDED(line->get_Text(&h))) {
                            all << joinSigns(textOf(h));
                            WindowsDeleteString(h);
                        }
                    }
                    const QString read = all.join(QLatin1Char('\n'));
                    const double f = fit(read, readers.scripts[int(r)]);
                    ok = true;
                    if (f > best) {
                        best = f;
                        text = read;
                    }
                }
            }
            img.fill(0);
        }
        // what was read from is wiped: it may have been part of the screen
        if (picture.isDetached()) picture.fill(0);
        answer(ctx, [done, ok, text] { done(ok, text); });
    });
}

QStringList offered() {
    // Windows' "Language.OCR~~~…" parts, as it offers them
    return {"ar-SA", "bg-BG", "bs-Latn-BA", "cs-CZ", "da-DK", "de-DE", "el-GR", "en-GB", "en-US", "es-ES", "es-MX", "fi-FI",
            "fr-CA", "fr-FR", "hr-HR", "hu-HU", "it-IT", "ja-JP", "ko-KR", "nb-NO", "nl-NL", "pl-PL", "pt-BR", "pt-PT",
            "ro-RO", "ru-RU", "sk-SK", "sl-SI", "sr-Cyrl-RS", "sr-Latn-RS", "sv-SE", "tr-TR", "zh-CN", "zh-HK", "zh-TW"};
}

void add(const QStringList& tags, QObject* ctx, std::function<void(Added)> done) {
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z]{2,3}(-[A-Za-z0-9]{2,4}){0,2}$"));
    QStringList quoted;
    for (const QString& t : tags)
        if (valid.match(t).hasMatch()) quoted << QLatin1Char('\'') + t + QLatin1Char('\'');
    if (quoted.isEmpty()) {
        answer(ctx, [done] { done(Added::Failed); });
        return;
    }
    // Windows PowerShell, as an administrator: the parts are looked up by their names' start (the end is a version),
    // and added unless they're there. 3: one isn't offered on this PC; 2: it failed (no connection, a policy…)
    const QString script = QStringLiteral(
                               "$ErrorActionPreference='Stop';try{"
                               "$all=@(Get-WindowsCapability -Online|Where-Object{$_.Name -like 'Language.OCR~~~*'});$missing=0;"
                               "foreach($t in @(%1)){$c=$all|Where-Object{$_.Name -like \"Language.OCR~~~$t~*\"}|Select-Object -First 1;"
                               "if(-not $c){$missing++;continue};if($c.State -ne 'Installed'){Add-WindowsCapability -Online -Name $c.Name|Out-Null}};"
                               "if($missing){exit 3};exit 0}catch{exit 2}")
                               .arg(quoted.join(QLatin1Char(',')));
    // as -EncodedCommand (UTF-16, base64): no file that something else could change before it runs
    const QByteArray utf16(reinterpret_cast<const char*>(script.utf16()), script.size() * 2);
    const std::wstring args =
        (QStringLiteral("-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -EncodedCommand ") + QString::fromLatin1(utf16.toBase64())).toStdWString();
    std::thread([args, ctx = QPointer<QObject>(ctx), done] {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
        wchar_t system[MAX_PATH] = L"";
        GetSystemDirectoryW(system, MAX_PATH);
        const std::wstring exe = std::wstring(system) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof sei;
        sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        sei.lpVerb = L"runas";
        sei.lpFile = exe.c_str();
        sei.lpParameters = args.c_str();
        sei.nShow = SW_HIDE;
        Added r = Added::Failed;
        if (ShellExecuteExW(&sei) && sei.hProcess) {
            WaitForSingleObject(sei.hProcess, INFINITE);
            DWORD code = 2;
            GetExitCodeProcess(sei.hProcess, &code);
            CloseHandle(sei.hProcess);
            r = code == 0 ? Added::Yes : code == 3 ? Added::NotOffered : Added::Failed;
        } else if (GetLastError() == ERROR_CANCELLED) {
            r = Added::Declined;
        }
        if (com) CoUninitialize();
        answer(ctx, [done, r] { done(r); });
    }).detach();
}
}  // namespace ocr

namespace winclip {
namespace {
// on a thread of its own, single-threaded and with its messages handled while it waits: what the clipboard hands out
// may belong to such a thread
template <typename F>
void runSta(F job) {
    std::thread([job = std::move(job)]() mutable {
        const bool ro = SUCCEEDED(RoInitialize(RO_INIT_SINGLETHREADED));
        job();
        if (ro) RoUninitialize();
    }).detach();
}

void pump(int) {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

QString takeText(IAsyncOperation<HSTRING>* op) {
    HSTRING h = nullptr;
    if (!await(op, &h, pump)) return {};
    QString r = textOf(h);
    WindowsDeleteString(h);
    return r;
}

bool has(IDataPackageView* v, const wchar_t* format) {
    HString f(format);
    boolean yes = false;
    return SUCCEEDED(v->Contains(f.h, &yes)) && yes;
}

// the bytes of a picture, as Windows keeps it (a stream of a BMP or a PNG)
QByteArray pictureOf(IDataPackageView* v) {
    using MakeStream = HRESULT(WINAPI*)(IUnknown*, REFIID, void**);
    static const auto make = reinterpret_cast<MakeStream>(reinterpret_cast<void*>(GetProcAddress(LoadLibraryW(L"shcore.dll"), "CreateStreamOverRandomAccessStream")));
    Ref<IAsyncOperation<IRandomAccessStreamReference*>> op;
    Ref<IRandomAccessStreamReference> ref;
    Ref<IAsyncOperation<IInspectable*>> opening;
    Ref<IInspectable> stream;
    Ref<IStream> bytes;
    if (!make || FAILED(v->GetBitmapAsync(op.put())) || !await(op.p, ref.put(), pump) || !ref || FAILED(ref->OpenReadAsync(opening.put())) ||
        !await(opening.p, stream.put(), pump) || !stream || FAILED(make(stream.p, __uuidof(IStream), reinterpret_cast<void**>(bytes.put()))) || !bytes)
        return {};
    STATSTG st{};
    if (FAILED(bytes->Stat(&st, STATFLAG_NONAME)) || st.cbSize.QuadPart > 256ull * 1024 * 1024) return {};
    QByteArray r(qsizetype(st.cbSize.QuadPart), Qt::Uninitialized);
    qsizetype at = 0;
    while (at < r.size()) {
        ULONG got = 0;
        if (FAILED(bytes->Read(r.data() + at, ULONG(qMin<qsizetype>(r.size() - at, 1 << 20)), &got)) || got == 0) break;
        at += got;
    }
    r.truncate(at);
    return r;
}

// the history as Windows has it now; items: whether their contents are wanted, or only how many there are
State history(bool contents, QList<Item>* items, int* n) {
    Ref<IClipboardStatics2> c;
    if (!factory(L"Windows.ApplicationModel.DataTransfer.Clipboard", IID_ClipboardStatics2, &c)) return State::Failed;  // older than Windows 10 1809
    boolean on = false;
    if (FAILED(c->IsHistoryEnabled(&on))) return State::Failed;
    // asked even when it's off: Windows then says so too (and the tests know these calls are right on any PC)
    Ref<IAsyncOperation<IClipboardHistoryItemsResult*>> op;
    Ref<IClipboardHistoryItemsResult> result;
    int status = -1;
    if (FAILED(c->GetHistoryItemsAsync(op.put())) || !await(op.p, result.put(), pump) || !result || FAILED(result->get_Status(&status))) return State::Failed;
    if (status == 2 || (!on && status == 0)) return State::Off;
    if (status == 1) return State::Denied;
    if (status != 0) return State::Failed;
    Ref<IVectorView<IClipboardHistoryItem*>> list;
    UINT32 size = 0;
    if (FAILED(result->get_Items(list.put())) || !list || FAILED(list->get_Size(&size))) return State::Failed;
    *n = int(size);
    if (!contents) return State::Ok;
    for (UINT32 i = 0; i < size; ++i) {
        Ref<IClipboardHistoryItem> it;
        Ref<IDataPackageView> v;
        if (FAILED(list->GetAt(i, it.put())) || !it || FAILED(it->get_Content(v.put())) || !v) continue;
        Item item;
        WinTime t{};
        if (SUCCEEDED(it->get_Timestamp(&t))) item.time = (t.UniversalTime - 116444736000000000LL) / 10000;
        if (has(v.p, L"Text")) {
            Ref<IAsyncOperation<HSTRING>> text;
            if (SUCCEEDED(v->GetTextAsync(text.put()))) item.text = takeText(text.p);
        }
        if (has(v.p, L"HTML Format")) {
            Ref<IAsyncOperation<HSTRING>> html;
            if (SUCCEEDED(v->GetHtmlFormatAsync(html.put()))) item.html = takeText(html.p);
        }
        if (item.text.isEmpty() && has(v.p, L"Bitmap")) item.picture = pictureOf(v.p);
        if (!item.text.isEmpty() || !item.picture.isEmpty()) items->append(std::move(item));
    }
    return State::Ok;
}
}  // namespace

void count(QObject* ctx, std::function<void(State, int)> done) {
    runSta([ctx = QPointer<QObject>(ctx), done] {
        int n = 0;
        QList<Item> none;
        const State s = history(false, &none, &n);
        answer(ctx, [done, s, n] { done(s, n); });
    });
}

void read(QObject* ctx, std::function<void(State, QList<Item>)> done) {
    runSta([ctx = QPointer<QObject>(ctx), done] {
        int n = 0;
        QList<Item> items;
        const State s = history(true, &items, &n);
        answer(ctx, [done, s, items] { done(s, items); });
    });
}
}  // namespace winclip
