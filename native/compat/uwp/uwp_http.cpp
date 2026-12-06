/*
 * xbased — the Xbox build's downloads (XBASED_UWP, uwp.h).
 *
 * The desktop's go through curl (config.c's cfg_fetch), a program an app in
 * the container can't start: msxml6's IXMLHTTPRequest2 here, the HTTP(S) a
 * UWP app has (the internetClient capability), redirects followed as
 * curl -L does. The body goes into the file as it comes (a response stream
 * of ours), and the caller's thread waits for the end.
 */
#ifdef XBASED_UWP
#include "native/compat/uwp/uwp.h"
#include "native/core/nc.h"

#include <windows.h>

#include <msxml6.h>
#include <stdio.h>
#include <stdlib.h>

namespace {

/* the body, into the file; nothing written once the caller gave up on it
 * (a request aborted may still be writing on msxml6's thread) */
class FileStream final : public ISequentialStream {
    LONG refs_ = 1;
    SRWLOCK lock_ = SRWLOCK_INIT;
    FILE *f_;

public:
    bool failed = false;

    explicit FileStream(FILE *f) : f_(f) {}

    /* the file closed: true when everything was written */
    bool close()
    {
        AcquireSRWLockExclusive(&lock_);
        bool ok = f_ && !failed;
        if (f_ && fclose(f_) != 0) {
            ok = false;
        }
        f_ = nullptr;
        ReleaseSRWLockExclusive(&lock_);
        return ok;
    }

    STDMETHODIMP QueryInterface(REFIID iid, void **p) override
    {
        if (IsEqualIID(iid, IID_IUnknown) || IsEqualIID(iid, IID_ISequentialStream)) {
            *p = static_cast<ISequentialStream *>(this);
            AddRef();
            return S_OK;
        }
        *p = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&refs_); }
    STDMETHODIMP_(ULONG) Release() override
    {
        const LONG r = InterlockedDecrement(&refs_);
        if (!r) {
            close();
            delete this;
        }
        return (ULONG)r;
    }
    STDMETHODIMP Read(void *, ULONG, ULONG *got) override
    {
        if (got) {
            *got = 0;
        }
        return E_NOTIMPL;
    }
    STDMETHODIMP Write(const void *buf, ULONG n, ULONG *put) override
    {
        AcquireSRWLockExclusive(&lock_);
        const size_t w = f_ ? fwrite(buf, 1, n, f_) : 0;
        if (w != n) {
            failed = true;
        }
        ReleaseSRWLockExclusive(&lock_);
        if (put) {
            *put = (ULONG)w;
        }
        return w == n ? S_OK : STG_E_MEDIUMFULL;
    }
};

/* the request's end: its status, or the error it ended with */
class Callback final : public IXMLHTTPRequest2Callback {
    LONG refs_ = 1;

public:
    HANDLE done = CreateEventExW(nullptr, nullptr, CREATE_EVENT_MANUAL_RESET, EVENT_ALL_ACCESS);
    volatile LONG status = 0;
    volatile LONG result = E_PENDING;

    ~Callback()
    {
        if (done) {
            CloseHandle(done);
        }
    }

    STDMETHODIMP QueryInterface(REFIID iid, void **p) override
    {
        if (IsEqualIID(iid, IID_IUnknown) || IsEqualIID(iid, IID_IXMLHTTPRequest2Callback)) {
            *p = static_cast<IXMLHTTPRequest2Callback *>(this);
            AddRef();
            return S_OK;
        }
        *p = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return (ULONG)InterlockedIncrement(&refs_); }
    STDMETHODIMP_(ULONG) Release() override
    {
        const LONG r = InterlockedDecrement(&refs_);
        if (!r) {
            delete this;
        }
        return (ULONG)r;
    }
    STDMETHODIMP OnRedirect(IXMLHTTPRequest2 *, const WCHAR *) override { return S_OK; }
    STDMETHODIMP OnHeadersAvailable(IXMLHTTPRequest2 *, DWORD st, const WCHAR *) override
    {
        InterlockedExchange(&status, (LONG)st);
        return S_OK;
    }
    STDMETHODIMP OnDataAvailable(IXMLHTTPRequest2 *, ISequentialStream *) override { return S_OK; }
    STDMETHODIMP OnResponseReceived(IXMLHTTPRequest2 *, ISequentialStream *) override
    {
        InterlockedExchange(&result, S_OK);
        SetEvent(done);
        return S_OK;
    }
    STDMETHODIMP OnError(IXMLHTTPRequest2 *, HRESULT e) override
    {
        InterlockedExchange(&result, FAILED(e) ? e : E_FAIL);
        SetEvent(done);
        return S_OK;
    }
};

wchar_t *wide(const char *s)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    wchar_t *w = n > 0 ? (wchar_t *)malloc((size_t)n * sizeof(wchar_t)) : nullptr;
    if (w && !MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n)) {
        free(w);
        w = nullptr;
    }
    return w;
}

}  // namespace

extern "C" bool uwp_http_get(const char *url, const char *to, int max_s, const char *accept)
{
    /* the caller's thread in the multithreaded apartment (msxml6's free
     * threaded request calls back on its own threads) */
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    wchar_t *wurl = wide(url), *wacc = accept ? wide(accept) : nullptr;
    FILE *f = wurl ? fopen(to, "wb") : nullptr;
    IXMLHTTPRequest2 *req = nullptr;
    Callback *cb = f ? new Callback : nullptr;
    FileStream *body = f ? new FileStream(f) : nullptr;
    bool ok = false;
    HRESULT hr = f ? CoCreateInstance(CLSID_FreeThreadedXMLHTTP60, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_IXMLHTTPRequest2, (void **)&req)
                   : E_FAIL;
    if (SUCCEEDED(hr) && cb->done) {
        hr = req->Open(L"GET", wurl, cb, nullptr, nullptr, nullptr, nullptr);
        if (SUCCEEDED(hr)) {
            req->SetProperty(XHR_PROP_TIMEOUT, (ULONGLONG)max_s * 1000);
            req->SetProperty(XHR_PROP_NO_CACHE, TRUE);    /* (a release's answer as it is now) */
            req->SetRequestHeader(L"User-Agent", L"xbased");
            if (wacc) {
                req->SetRequestHeader(L"Accept", wacc);
            }
            hr = req->SetCustomResponseStream(body);
        }
        if (SUCCEEDED(hr)) {
            hr = req->Send(nullptr, 0);
        }
        if (SUCCEEDED(hr)) {
            /* msxml6's timeout, and one of ours past it */
            if (WaitForSingleObjectEx(cb->done, (DWORD)max_s * 1000 + 5000, FALSE) != WAIT_OBJECT_0) {
                req->Abort();
                WaitForSingleObjectEx(cb->done, 5000, FALSE);
                hr = E_ABORT;
            } else {
                hr = (HRESULT)cb->result;
            }
        }
        ok = SUCCEEDED(hr) && cb->status >= 200 && cb->status < 300;
        if (!ok) {
            nc_log("xbased-app", "download: %s: HTTP %ld, 0x%08lx", url, (long)cb->status, (unsigned long)hr);
        }
    }
    if (body) {
        ok = body->close() && ok;
        body->Release();
    } else if (f) {
        fclose(f);
    }
    if (req) {
        req->Release();
    }
    if (cb) {
        cb->Release();
    }
    if (!ok && f) {
        remove(to);
    }
    free(wurl);
    free(wacc);
    if (SUCCEEDED(co)) {
        CoUninitialize();
    }
    return ok;
}
#endif
