/* WebView2 host for MarkNote.
 *
 * The editor stays native Win32; only the *rendered* view is a browser, which
 * is what makes images, tables, Mermaid and long documents practical.
 *
 * WebView2 is loaded dynamically from WebView2Loader.dll next to the exe, so
 * the app still starts (with the native RichEdit preview) on machines where
 * the runtime is missing.
 */
#include "webview.h"
#include "WebView2.h"
#include <string>
#include <vector>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <cstdlib>
#include <cwchar>

typedef HRESULT (STDAPICALLTYPE *PFN_CreateEnv)(
    PCWSTR browserExecutableFolder, PCWSTR userDataFolder,
    ICoreWebView2EnvironmentOptions *options,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *handler);

typedef HRESULT (STDAPICALLTYPE *PFN_GetVersion)(PCWSTR *version);

/* stage log: %TEMP%\marknote-webview.log, one line per lifecycle step. */
static void wvlog(const char *fmt, ...)
{
    wchar_t path[MAX_PATH];
    char buf[1024];
    va_list ap;
    FILE *f;
    if (!GetEnvironmentVariableW(L"TEMP", path, MAX_PATH)) return;
    wcscat(path, L"\\marknote-webview.log");
    f = _wfopen(path, L"a");
    if (!f) return;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    fprintf(f, "%s\n", buf);
    fflush(f);
    fclose(f);
}

static HMODULE g_loader = NULL;
static PFN_CreateEnv g_createEnv = NULL;

static std::wstring ExeDir(void)
{
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, buf, MAX_PATH);
    std::wstring s(buf, n);
    size_t p = s.find_last_of(L'\\');
    return p == std::wstring::npos ? L"." : s.substr(0, p);
}

static bool LoadLoader(void)
{
    if (g_createEnv) return true;
    std::wstring dir = ExeDir();
    const wchar_t *candidates[] = { L"\\WebView2Loader.dll", L"\\web\\WebView2Loader.dll" };
    for (int i = 0; i < 2 && !g_loader; i++) {
        std::wstring p = dir + candidates[i];
        g_loader = LoadLibraryW(p.c_str());
    }
    if (!g_loader) g_loader = LoadLibraryW(L"WebView2Loader.dll");
    wvlog("LoadLoader: dll=%p", (void *)g_loader);
    if (!g_loader) return false;
    FARPROC proc = GetProcAddress(g_loader, "CreateCoreWebView2EnvironmentWithOptions");
    if (proc) memcpy(&g_createEnv, &proc, sizeof(proc));
    return g_createEnv != NULL;
}

static std::string Utf8(const std::wstring &w)
{
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

static std::wstring Wide(const std::string &s)
{
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w((size_t)n, L' ');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

/* MinGW has no __declspec(uuid) support for the SDK interfaces, so the two
   handler IIDs are declared here instead of using __uuidof. */
static const GUID kIIDEnvHandler =
    { 0x4e8a3389, 0xc9d8, 0x4bd2, { 0xb6, 0xb5, 0x12, 0x4f, 0xee, 0x6c, 0xc1, 0x4d } };
static const GUID kIIDCtrlHandler =
    { 0x6c4819f3, 0xc9b7, 0x4260, { 0x81, 0x27, 0xc9, 0xf5, 0xbd, 0xe7, 0xf6, 0x8c } };
static const GUID kIIDMsgHandler =
    { 0x57213f19, 0x00e6, 0x49fa, { 0x8e, 0x07, 0x89, 0x8e, 0xa0, 0x1e, 0xcb, 0xd2 } };

/* pull one string field out of the small JSON objects the page posts back */
static std::wstring JsonField(const std::wstring &json, const wchar_t *key)
{
    std::wstring pat = std::wstring(L"\"") + key + L"\":\"";
    size_t p = json.find(pat);
    std::wstring out;
    if (p == std::wstring::npos) return out;
    p += pat.size();
    while (p < json.size()) {
        wchar_t c = json[p];
        if (c == L'\\' && p + 1 < json.size()) {
            wchar_t n = json[++p];
            if (n == L'n') out += L'\n';
            else if (n == L't') out += L'\t';
            else if (n == L'r') out += L'\r';
            else if (n == L'u' && p + 4 < json.size()) {
                wchar_t h1 = json[++p], h2 = json[++p], h3 = json[++p], h4 = json[++p];
                wchar_t hex[5]; hex[0] = h1; hex[1] = h2; hex[2] = h3; hex[3] = h4; hex[4] = 0;
                out += (wchar_t)wcstol(hex, NULL, 16);
            } else out += n;
            p++;
        } else if (c == L'"') break;
        else { out += c; p++; }
    }
    return out;
}

/* number field, e.g. {"type":"scroll","ratio":0.42} */
static double JsonNumber(const std::wstring &json, const wchar_t *key)
{
    std::wstring pat = std::wstring(L"\"") + key + L"\":";
    size_t p = json.find(pat);
    if (p == std::wstring::npos) return -1.0;
    p += pat.size();
    while (p < json.size() && (json[p] == L' ' || json[p] == L'\t')) p++;
    return wcstod(json.c_str() + p, NULL);
}
/* JSON string escaping for the message we post into the page. */
static std::string JsonEscape(const std::string &in)
{
    std::string out;
    out.reserve(in.size() + 16);
    for (size_t i = 0; i < in.size(); i++) {
        unsigned char c = (unsigned char)in[i];
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out += (char)c;
            }
        }
    }
    return out;
}

struct Wv {
    HWND parent = NULL;
    ICoreWebView2Controller *controller = NULL;
    ICoreWebView2 *webview = NULL;
    bool ready = false;
    int width = 0, height = 0;
    std::string pending;
    std::string pendingMode;
    std::wstring pendingBase;
    double pendingScroll = 0.0;
    bool hasPending = false;
    std::wstring webDir;
};

class EnvHandler : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
public:
    explicit EnvHandler(Wv *owner) : ref_(1), owner_(owner) {}
    virtual ~EnvHandler() {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override
    {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) ||
            riid == kIIDEnvHandler) {
            *ppv = static_cast<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&ref_); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, ICoreWebView2Environment *env) override;
private:
    LONG ref_;
    Wv *owner_;
};

class CtrlHandler : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
public:
    explicit CtrlHandler(Wv *owner) : ref_(1), owner_(owner) {}
    virtual ~CtrlHandler() {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override
    {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) ||
            riid == kIIDCtrlHandler) {
            *ppv = static_cast<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&ref_); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT result, ICoreWebView2Controller *controller) override;
private:
    LONG ref_;
    Wv *owner_;
};

class MsgHandler : public ICoreWebView2WebMessageReceivedEventHandler {
public:
    explicit MsgHandler(Wv *owner) : ref_(1), owner_(owner) {}
    virtual ~MsgHandler() {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override
    {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == kIIDMsgHandler) {
            *ppv = static_cast<ICoreWebView2WebMessageReceivedEventHandler *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&ref_); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2 *sender,
                                     ICoreWebView2WebMessageReceivedEventArgs *args) override
    {
        LPWSTR json = NULL;
        (void)sender;
        if (!args || !owner_) return S_OK;
        if (FAILED(args->get_WebMessageAsJson(&json)) || !json) return S_OK;

        HWND mainWnd = GetParent(owner_->parent);
        if (mainWnd) {
            if (wcsstr(json, L"\"ready\"")) {
                wvlog("page: ready");
            } else if (wcsstr(json, L"\"contextmenu\"")) {
                wvlog("page: contextmenu");
                PostMessageW(mainWnd, WV_WM_CONTEXT_MENU, 0, 0);
            } else if (wcsstr(json, L"\"scroll\"")) {
                double ratio = JsonNumber(json, L"ratio");
                if (ratio >= 0.0)
                    PostMessageW(mainWnd, WV_WM_SCROLL, 0,
                                 (LPARAM)(ratio * 10000.0 + 0.5));
            } else if (wcsstr(json, L"\"jump\"")) {
                std::wstring text = JsonField(json, L"text");
                if (!text.empty()) {
                    wchar_t *heap = (wchar_t *)malloc((text.size() + 1) * sizeof(wchar_t));
                    if (heap) {
                        wcscpy(heap, text.c_str());
                        if (!PostMessageW(mainWnd, WV_WM_JUMP_TO, 0, (LPARAM)heap)) free(heap);
                    }
                }
            }
        }
        CoTaskMemFree(json);
        return S_OK;
    }
private:
    LONG ref_;
    Wv *owner_;
};

static void ApplyPending(Wv *wv);

HRESULT EnvHandler::Invoke(HRESULT result, ICoreWebView2Environment *env)
{
    wvlog("env handler: hr=0x%08lx env=%p", (unsigned long)result, (void *)env);
    if (FAILED(result) || !env || !owner_) return S_OK;
    HRESULT hr = env->CreateCoreWebView2Controller(
        owner_->parent, new CtrlHandler(owner_));
    return hr;
}

HRESULT CtrlHandler::Invoke(HRESULT result, ICoreWebView2Controller *controller)
{
    wvlog("ctrl handler: hr=0x%08lx ctrl=%p", (unsigned long)result, (void *)controller);
    if (FAILED(result) || !controller || !owner_) return S_OK;
    owner_->controller = controller;
    controller->AddRef();

    ICoreWebView2 *webview = NULL;
    if (SUCCEEDED(controller->get_CoreWebView2(&webview)) && webview) {
        owner_->webview = webview;
        ICoreWebView2Settings *settings = NULL;
        if (SUCCEEDED(webview->get_Settings(&settings)) && settings) {
            settings->put_AreDefaultContextMenusEnabled(FALSE);
            settings->put_AreDevToolsEnabled(FALSE);
            settings->put_IsStatusBarEnabled(FALSE);
            settings->put_IsZoomControlEnabled(FALSE);
            settings->Release();
        }
        std::wstring url = L"file:///" + owner_->webDir + L"/preview.html";
        for (size_t i = 0; i < url.size(); i++) if (url[i] == L'\\') url[i] = L'/';
        wvlog("navigate: %ls", url.c_str());
        webview->Navigate(url.c_str());
        EventRegistrationToken msgToken;
        webview->add_WebMessageReceived(new MsgHandler(owner_), &msgToken);
        owner_->ready = true;
        ApplyPending(owner_);
        if (owner_->width > 0 && owner_->height > 0)
            wv_resize(owner_, owner_->width, owner_->height);
    }
    return S_OK;
}

static void ApplyPending(Wv *wv)
{
    char scroll[32];
    if (!wv || !wv->ready || !wv->webview || !wv->hasPending) return;
    snprintf(scroll, sizeof(scroll), "%.6f", wv->pendingScroll);
    std::string msg = "{\"type\":\"render\",\"mode\":\"" + JsonEscape(wv->pendingMode) +
                      "\",\"md\":\"" + JsonEscape(wv->pending) + "\",\"base\":\"" +
                      JsonEscape(Utf8(wv->pendingBase)) + "\",\"scroll\":" + scroll + "}";
    std::wstring wmsg = Wide(msg);
    wv->webview->PostWebMessageAsJson(wmsg.c_str());
    wv->hasPending = false;
}

int wv_available(void)
{
    return LoadLoader() ? 1 : 0;
}

void *wv_create(HWND parent, const wchar_t *webDir, const wchar_t *userDataDir)
{
    if (!LoadLoader()) return NULL;
    Wv *wv = new Wv();
    wv->parent = parent;
    wv->webDir = webDir ? webDir : L"";
    ICoreWebView2EnvironmentOptions *opts = NULL;
    wvlog("create: calling CreateCoreWebView2EnvironmentWithOptions");
    HRESULT hr = g_createEnv(NULL, userDataDir, opts, new EnvHandler(wv));
    wvlog("create: returned 0x%08lx", (unsigned long)hr);
    if (FAILED(hr)) {
        delete wv;
        return NULL;
    }
    return wv;
}

void wv_render(void *handle, const char *markdownUtf8, const wchar_t *baseUrl)
{
    wv_render_at(handle, markdownUtf8, baseUrl, 0.0);
}

void wv_render_at(void *handle, const char *markdownUtf8, const wchar_t *baseUrl,
                  double scrollRatio)
{
    wv_render_at_mode(handle, markdownUtf8, baseUrl, scrollRatio, "markdown");
}

void wv_render_at_mode(void *handle, const char *textUtf8, const wchar_t *baseUrl,
                       double scrollRatio, const char *mode)
{
    Wv *wv = (Wv *)handle;
    if (!wv) return;
    wv->pending = textUtf8 ? textUtf8 : "";
    wv->pendingMode = (mode && mode[0]) ? mode : "markdown";
    wv->pendingBase = baseUrl ? baseUrl : L"";
    if (scrollRatio < 0.0) scrollRatio = 0.0;
    if (scrollRatio > 1.0) scrollRatio = 1.0;
    wv->pendingScroll = scrollRatio;
    wv->hasPending = true;
    ApplyPending(wv);
}

void wv_scroll_to(void *handle, double ratio)
{
    Wv *wv = (Wv *)handle;
    wchar_t js[160];
    if (!wv || !wv->ready || !wv->webview) return;
    if (ratio < 0.0) ratio = 0.0;
    if (ratio > 1.0) ratio = 1.0;
    _snwprintf(js, 160, L"window.__mnScrollTo && window.__mnScrollTo(%.6f)", ratio);
    wv->webview->ExecuteScript(js, NULL);
}

void wv_resize(void *handle, int width, int height)
{
    Wv *wv = (Wv *)handle;
    if (!wv) return;
    wv->width = width;
    wv->height = height;
    if (!wv->controller) return;
    RECT rc;
    rc.left = 0;
    rc.top = 0;
    rc.right = width;
    rc.bottom = height;
    wv->controller->put_Bounds(rc);
    wv->controller->put_IsVisible(TRUE);
}

class PdfHandler : public ICoreWebView2PrintToPdfCompletedHandler {
public:
    explicit PdfHandler(HWND notify) : ref_(1), hwnd_(notify) {}
    virtual ~PdfHandler() {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override
    {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2PrintToPdfCompletedHandler) {
            *ppv = static_cast<ICoreWebView2PrintToPdfCompletedHandler *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = NULL;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&ref_); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        LONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return (ULONG)r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT errorCode, BOOL result) override
    {
        wvlog("pdf: hr=0x%08lx ok=%d", (unsigned long)errorCode, (int)result);
        if (hwnd_)
            PostMessageW(hwnd_, WV_WM_EXPORT_DONE, (WPARAM)(result ? 1 : 0), (LPARAM)errorCode);
        return S_OK;
    }
private:
    LONG ref_;
    HWND hwnd_;
};

int wv_export_pdf(void *handle, const wchar_t *path)
{
    Wv *wv = (Wv *)handle;
    ICoreWebView2_7 *w7 = NULL;
    HWND mainWnd;
    HRESULT hr;

    if (!wv || !wv->webview || !path) return 0;
    mainWnd = GetParent(wv->parent);
    if (FAILED(wv->webview->QueryInterface(IID_ICoreWebView2_7, (void **)&w7)) || !w7) {
        wvlog("pdf: ICoreWebView2_7 unavailable");
        return 0;
    }
    hr = w7->PrintToPdf(path, NULL, new PdfHandler(mainWnd));
    w7->Release();
    wvlog("pdf: PrintToPdf hr=0x%08lx path=%ls", (unsigned long)hr, path);
    return SUCCEEDED(hr) ? 1 : 0;
}

void wv_destroy(void *handle)
{
    Wv *wv = (Wv *)handle;
    if (!wv) return;
    if (wv->controller) wv->controller->Close();
    if (wv->webview) wv->webview->Release();
    if (wv->controller) wv->controller->Release();
    delete wv;
}
