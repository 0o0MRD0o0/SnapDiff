// SnapDiff — Direct2D dark UI shell
#include "core.h"
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>
#include <dwmapi.h>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

#define WM_APP_JOB (WM_APP + 1)

// RtlGetVersion — avoids the deprecated GetVersionEx shim
extern "C" {
    struct OsviW { ULONG sz; ULONG major; ULONG minor; ULONG build; ULONG platform; WCHAR csd[128]; };
    LONG __stdcall RtlGetVersion(OsviW*);
}

static bool IsElevated() {
    BOOL admin = FALSE;
    PSID grp = nullptr;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
        0, 0, 0, 0, 0, 0, &grp)) {
        CheckTokenMembership(nullptr, grp, &admin);
        FreeSid(grp);
    }
    return admin != FALSE;
}

// ---------------------------------------------------------------- palette
static const UINT32 C_BG = 0x0E1013;
static const UINT32 C_BG2 = 0x14171C;
static const UINT32 C_PANEL = 0x181B21;
static const UINT32 C_PANEL2 = 0x1D2129;
static const UINT32 C_PANEL3 = 0x242A33;
static const UINT32 C_BORDER = 0x282D36;
static const UINT32 C_BORDER2 = 0x39404C;
static const UINT32 C_TEXT = 0xE9ECEF;
static const UINT32 C_DIM = 0x99A2AD;
static const UINT32 C_DIM2 = 0x6A7381;
static const UINT32 C_ACCENT = 0x4CC2FF;
static const UINT32 C_ACCENT2 = 0x2B6E93;
static const UINT32 C_GREEN = 0x4ED39B;
static const UINT32 C_AMBER = 0xE6AE4F;
static const UINT32 C_RED = 0xF07178;
static const UINT32 C_PURPLE = 0xB48CFF;

enum {
    ID_NONE = 0,
    ID_SCAN1 = 1, ID_SCAN2, ID_COMPARE, ID_EXPORT, ID_CANCEL_SCAN, ID_PAUSE_SCAN,
    ID_DRIVE, ID_DRIVE_ITEM = 100,
    ID_SNAP_ITEM = 200, ID_SNAP_DELETE = 260,
    ID_TAB = 300, ID_TYPEF = 310,
    ID_SEARCH = 320, ID_DETAILS = 321,
    ID_OPT = 340,
    ID_CTX_OPEN = 400, ID_CTX_COPY, ID_CTX_JUMP, ID_CTX_COPYVAL,
    ID_EXP_JSON = 420, ID_EXP_CSV, ID_EXP_TXT,
    ID_ELEVATE = 430,
    ID_POP_CLOSE = 440,
    ID_EMPTY_SCAN1 = 450
};

struct App {
    HINSTANCE hInst = nullptr;
    HWND hwnd = nullptr;

    ID2D1Factory* d2d = nullptr;
    IDWriteFactory* dwf = nullptr;
    ID2D1HwndRenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* br = nullptr;
    IDWriteTextFormat* fBody = nullptr;
    IDWriteTextFormat* fBold = nullptr;
    IDWriteTextFormat* fNum = nullptr;
    IDWriteTextFormat* fSmall = nullptr;
    IDWriteTextFormat* fSmallB = nullptr;
    IDWriteTextFormat* fTitle = nullptr;
    IDWriteTextFormat* fMono = nullptr;
    IDWriteTextFormat* fWrap = nullptr;
    IDWriteTextFormat* fBtn = nullptr;
    std::unordered_map<uint64_t, float> mcache;

    float dpi = 1.f, W = 0, H = 0;

    // data
    std::vector<SnapshotInfo> snaps;
    int selA = -1, selB = -1;
    DiffResult diff;
    std::vector<uint32_t> view;
    int tabDom = 0;      // 0 all 1 disk 2 registry
    int tabType = 0;     // 0 all 1 added 2 modified 3 deleted
    std::wstring query;
    bool searchFocus = false, caretOn = true;
    int selChange = -1;
    float scroll = 0;
    bool detailsOpen = true;

    bool driveOpen = false;
    int driveSel = -1;
    std::vector<std::wstring> drives;
    bool ctxOpen = false, expOpen = false;
    POINT ctxPt{};

    bool optTemp = true, optSys = true, optRecycle = true, optBrowser = true, optReg = true;

    // job
    std::thread worker;
    std::shared_ptr<ScanProgress> prog;
    std::atomic<bool> busy{ false };
    int jobKind = 0;
    bool jobOk = false;
    std::wstring jobErr, jobFile;
    DiffResult jobDiff;
    ULONGLONG jobStart = 0;

    int hot = 0, pressed = 0;
    struct Hit { int id; D2D1_RECT_F r; };
    std::vector<Hit> hits;
    D2D1_RECT_F rTableBody{};

    bool admin = false;

    // ------------------------------------------------------------- setup
    bool Create(HINSTANCE hi) {
        hInst = hi;
        admin = IsElevated();
        RefreshDrives();

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WndProc;
        wc.hInstance = hi;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = L"SnapDiffWnd";
        // Icon comes from the embedded RT_GROUP_ICON (IDI_APPICON = 1); LoadImage picks the
        // best-matching size from the multi-size .ico for both the window and the taskbar.
        wc.hIcon = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON,
            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
        wc.hIconSm = (HICON)LoadImageW(hi, MAKEINTRESOURCEW(1), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
        if (!wc.hIcon) wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        if (!wc.hIconSm) wc.hIconSm = wc.hIcon;
        if (!RegisterClassExW(&wc)) return false;

        hwnd = CreateWindowExW(0, wc.lpszClassName, L"SnapDiff \u2014 System Snapshot & Diff Analyzer",
            WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1440, 900,
            nullptr, nullptr, hi, this);
        if (!hwnd) return false;

        // size in DIPs, clamped to the work area
        {
            float sc = (float)GetDpiForSystem() / 96.f;
            RECT wa{}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
            int ww = (wa.right - wa.left), wh = (wa.bottom - wa.top);
            int w = (std::min)(ww, (int)(1480 * sc));
            int h = (std::min)(wh, (int)(940 * sc));
            SetWindowPos(hwnd, nullptr, wa.left + (ww - w) / 2, wa.top + (wh - h) / 2, w, h, SWP_NOZORDER);
        }

        // dark title bar
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
        DwmSetWindowAttribute(hwnd, 19, &dark, sizeof(dark));

        ShowWindow(hwnd, SW_SHOW);
        UpdateWindow(hwnd);
        return true;
    }

    void RefreshDrives() {
        drives.clear();
        wchar_t buf[1024]{};
        DWORD n = GetLogicalDriveStringsW(1023, buf);
        for (wchar_t* p = buf; n && *p; p += wcslen(p) + 1) {
            if (GetDriveTypeW(p) == DRIVE_FIXED) {
                std::wstring s = p;
                while (!s.empty() && s.back() == L'\\') s.pop_back();
                drives.push_back(s);
            }
        }
        if (drives.empty()) drives.push_back(L"C:");
        if (driveSel >= (int)drives.size()) driveSel = -1;
    }

    bool InitGfx() {
        if (!d2d) {
            if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &d2d))) return false;
        }
        if (!dwf) {
            if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&dwf))) return false;
        }
        if (!rt) {
            RECT rc; GetClientRect(hwnd, &rc);
            D2D1_SIZE_U sz = D2D1::SizeU((UINT32)(rc.right - rc.left), (UINT32)(rc.bottom - rc.top));
            if (sz.width < 1) sz.width = 1;
            if (sz.height < 1) sz.height = 1;
            auto rtProps = D2D1::RenderTargetProperties();
            auto hwProps = D2D1::HwndRenderTargetProperties(hwnd, sz, D2D1_PRESENT_OPTIONS_IMMEDIATELY);
            if (FAILED(d2d->CreateHwndRenderTarget(rtProps, hwProps, &rt))) return false;
            rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);
            rt->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFF), &br);
        }
        if (!fBody) {
            MakeFonts();
        }
        UpdateDpi();
        return rt && br;
    }

    void UpdateDpi() {
        dpi = (float)GetDpiForWindow(hwnd) / 96.f;
        if (dpi <= 0) dpi = 1.f;
        if (rt) rt->SetDpi(96.f * dpi, 96.f * dpi);
        RECT rc; GetClientRect(hwnd, &rc);
        W = (float)(rc.right - rc.left) / dpi;
        H = (float)(rc.bottom - rc.top) / dpi;
    }

    IDWriteTextFormat* MkFmt(float size, DWRITE_FONT_WEIGHT w, DWRITE_TEXT_ALIGNMENT ha,
        DWRITE_WORD_WRAPPING wrap = DWRITE_WORD_WRAPPING_NO_WRAP,
        DWRITE_PARAGRAPH_ALIGNMENT va = DWRITE_PARAGRAPH_ALIGNMENT_CENTER) {
        IDWriteTextFormat* f = nullptr;
        if (FAILED(dwf->CreateTextFormat(L"Segoe UI", nullptr, w, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &f))) return nullptr;
        f->SetTextAlignment(ha);
        f->SetParagraphAlignment(va);
        f->SetWordWrapping(wrap);
        return f;
    }

    void MakeFonts() {
        fBody = MkFmt(13.f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
        fBold = MkFmt(13.f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
        fNum = MkFmt(12.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING);
        fSmall = MkFmt(11.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
        fSmallB = MkFmt(11.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
        fTitle = MkFmt(15.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING);
        fMono = MkFmt(11.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING);
        fWrap = MkFmt(12.5f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_WORD_WRAPPING_WRAP, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        fBtn = MkFmt(12.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER);
    }

    void DiscardGfx() {
        if (br) { br->Release(); br = nullptr; }
        if (rt) { rt->Release(); rt = nullptr; }
        mcache.clear();
    }

    // ------------------------------------------------------------- helpers
    D2D1_COLOR_F Col(UINT32 rgb, float a = 1.f) {
        return D2D1::ColorF(((rgb >> 16) & 0xFF) / 255.f, ((rgb >> 8) & 0xFF) / 255.f, (rgb & 0xFF) / 255.f, a);
    }
    void Fill(D2D1_RECT_F r, UINT32 c, float a = 1.f) { br->SetColor(Col(c, a)); rt->FillRectangle(r, br); }
    void FillR(D2D1_RECT_F r, float rad, UINT32 c, float a = 1.f) {
        br->SetColor(Col(c, a)); rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br);
    }
    void StrokeR(D2D1_RECT_F r, float rad, UINT32 c, float a = 1.f, float w = 1.f) {
        br->SetColor(Col(c, a)); rt->DrawRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br, w);
    }
    void Line(float x1, float y1, float x2, float y2, UINT32 c, float a = 1.f, float w = 1.f) {
        br->SetColor(Col(c, a)); rt->DrawLine(D2D1::Point2F(x1, y1), D2D1::Point2F(x2, y2), br, w);
    }
    float Measure(const std::wstring& s, IDWriteTextFormat* f) {
        if (s.empty()) return 0.f;
        uint64_t k = Fnv1a64(s.data(), s.size() * sizeof(wchar_t)) ^ ((uint64_t)(uintptr_t)f * 1099511628211ULL);
        auto it = mcache.find(k);
        if (it != mcache.end()) return it->second;
        IDWriteTextLayout* lay = nullptr;
        float w = 0.f;
        if (SUCCEEDED(dwf->CreateTextLayout(s.c_str(), (UINT32)s.size(), f, 100000.f, 1000.f, &lay)) && lay) {
            DWRITE_TEXT_METRICS m{}; lay->GetMetrics(&m); w = m.widthIncludingTrailingWhitespace;
            lay->Release();
        }
        if (mcache.size() > 150000) mcache.clear();
        mcache[k] = w;
        return w;
    }
    // keeps the tail (file name) visible: "…\AppData\Local\Temp\file.dll"
    std::wstring EllipMid(const std::wstring& s, float maxW, IDWriteTextFormat* f) {
        if (maxW <= 4.f) return L"";
        if (Measure(s, f) <= maxW) return s;
        const std::wstring ell = L"\u2026";
        if (Measure(ell, f) >= maxW) return ell;
        size_t lo = 1, hi = s.size();
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            if (Measure(ell + s.substr(mid), f) <= maxW) hi = mid; else lo = mid + 1;
        }
        return ell + s.substr(lo);
    }
    std::wstring Ellip(const std::wstring& s, float maxW, IDWriteTextFormat* f) {
        if (maxW <= 4.f) return L"";
        if (Measure(s, f) <= maxW) return s;
        std::wstring ell = L"\u2026";
        size_t lo = 0, hi = s.size();
        while (lo < hi) {
            size_t mid = (lo + hi + 1) / 2;
            std::wstring t = s.substr(0, mid) + ell;
            if (Measure(t, f) <= maxW) lo = mid; else hi = mid - 1;
        }
        return s.substr(0, lo) + ell;
    }
    void Txt(const std::wstring& s, D2D1_RECT_F r, IDWriteTextFormat* f, UINT32 c, float a = 1.f) {
        if (s.empty()) return;
        br->SetColor(Col(c, a));
        rt->DrawTextW(s.c_str(), (UINT32)s.size(), f, r, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void TxtE(const std::wstring& s, D2D1_RECT_F r, IDWriteTextFormat* f, UINT32 c, float a = 1.f) {
        Txt(Ellip(s, r.right - r.left, f), r, f, c, a);
    }
    void TxtM(const std::wstring& s, D2D1_RECT_F r, IDWriteTextFormat* f, UINT32 c, float a = 1.f) {
        Txt(EllipMid(s, r.right - r.left, f), r, f, c, a);
    }
    void AddHit(int id, D2D1_RECT_F r) { hits.push_back({ id, r }); }

    void Button(int id, D2D1_RECT_F r, const std::wstring& label, int style, bool enabled = true) {
        bool hov = enabled && hot == id;
        bool dn = enabled && pressed == id;
        UINT32 bg, fg;
        if (!enabled) { bg = 0x1A1E24; fg = 0x5A6270; }
        else if (style == 1) { bg = hov ? 0x66CCFF : 0x4CC2FF; fg = 0x08131C; }
        else if (style == 2) { bg = hov ? 0x3A2228 : 0x2A1A1E; fg = 0xF07178; }
        else { bg = hov ? 0x2B323D : (dn ? 0x21262E : 0x1D2129); fg = 0xE9ECEF; }
        FillR(r, 8.f, bg);
        if (style == 0 || style == 2) StrokeR(r, 8.f, hov ? 0x424B58 : 0x2C323C);
        Txt(label, r, fBtn, fg);
        if (enabled) AddHit(id, r);
    }

    void Chip(int id, D2D1_RECT_F r, const std::wstring& label, bool on) {
        bool hov = hot == id;
        UINT32 bg = on ? 0x1E3A4C : (hov ? 0x272D36 : 0x1A1E24);
        UINT32 fg = on ? 0x7FD3FF : 0xB6BEC9;
        FillR(r, 7.f, bg);
        if (on) StrokeR(r, 7.f, 0x2E5C7A);
        else StrokeR(r, 7.f, hov ? 0x3A424E : 0x252A32);
        Txt(label, r, fBtn, fg);
        AddHit(id, r);
    }

    void Toggle(int id, D2D1_RECT_F r, const std::wstring& label, bool& val) {
        bool hov = hot == id;
        D2D1_RECT_F box = D2D1::RectF(r.left, r.top + (r.bottom - r.top) / 2 - 7.f, r.left + 14.f, r.top + (r.bottom - r.top) / 2 + 7.f);
        FillR(box, 4.f, val ? 0x4CC2FF : 0x232932);
        if (val) {
            // check mark
            br->SetColor(Col(0x08131C));
            ID2D1PathGeometry* pg = nullptr;
            ID2D1GeometrySink* snk = nullptr;
            if (SUCCEEDED(d2d->CreatePathGeometry(&pg)) && pg) {
                if (SUCCEEDED(pg->Open(&snk)) && snk) {
                    snk->BeginFigure(D2D1::Point2F(box.left + 3.2f, box.top + 7.f), D2D1_FIGURE_BEGIN_HOLLOW);
                    snk->AddLine(D2D1::Point2F(box.left + 6.f, box.top + 9.8f));
                    snk->AddLine(D2D1::Point2F(box.left + 11.f, box.top + 4.4f));
                    snk->EndFigure(D2D1_FIGURE_END_OPEN);
                    snk->Close();
                    rt->DrawGeometry(pg, br, 1.6f);
                }
                if (snk) snk->Release();
                pg->Release();
            }
        }
        else StrokeR(box, 4.f, hov ? 0x4A525E : 0x333A44);
        TxtE(label, D2D1::RectF(r.left + 22.f, r.top, r.right, r.bottom), fSmall, hov ? 0xE9ECEF : 0xB6BEC9);
        AddHit(id, r);
    }

    // ------------------------------------------------------------- data ops
    void ReloadSnapshots() {
        snaps.clear();
        std::wstring dir = SnapshotDir();
        EnsureDir(dir);
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW((dir + L"\\*.ass").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                SnapshotInfo si;
                std::wstring full = dir + L"\\" + fd.cFileName;
                if (LoadSnapshotInfo(full, si)) snaps.push_back(si);
            } while (FindNextFileW(h, &fd));
            FindClose(h);
        }
        std::sort(snaps.begin(), snaps.end(), [](const SnapshotInfo& a, const SnapshotInfo& b) { return a.created > b.created; });
        if (selA >= (int)snaps.size()) selA = -1;
        if (selB >= (int)snaps.size()) selB = -1;
    }

    ScanConfig BuildConfig() {
        ScanConfig c;
        if (driveSel >= 0 && driveSel < (int)drives.size()) c.roots.push_back(drives[driveSel]);
        else for (auto& d : drives) c.roots.push_back(d);
        c.scanRegistry = optReg;
        c.skipTemp = optTemp;
        c.skipSystemNoise = optSys;
        c.skipRecycle = optRecycle;
        c.skipBrowserCache = optBrowser;
        return c;
    }

    void StartScan(int kind) {
        if (busy) return;
        if (worker.joinable()) worker.join();
        prog = std::make_shared<ScanProgress>();
        prog->Reset();
        busy = true;
        jobKind = kind;
        jobOk = false; jobErr.clear(); jobFile.clear();
        jobStart = GetTickCount64();
        auto cfg = BuildConfig();
        auto p = prog;
        std::wstring dir = SnapshotDir();
        SetTimer(hwnd, 1, 90, nullptr);
        EnsureDir(dir);
        std::wstring label = kind == 1 ? L"Scan 1" : L"Scan 2";
        SYSTEMTIME st; GetLocalTime(&st);
        wchar_t fn[128];
        swprintf(fn, 128, L"\\snap-%04d%02d%02d-%02d%02d%02d-%03d.ass",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        std::wstring path = dir + fn;

        worker = std::thread([this, cfg, p, kind, label, path] {
            Snapshot snap;
            bool cancelled = false;
            ScanDisk(cfg, *p, snap, cancelled);
            if (!cancelled && cfg.scanRegistry) ScanRegistry(cfg, *p, snap, cancelled);
            if (cancelled) { jobOk = false; jobErr = L"Scan cancelled"; jobKind = kind; PostMessage(hwnd, WM_APP_JOB, kind, 0); return; }
            p->phase = 3;
            FinalizeSnapshot(snap);
            snap.created = NowFileTime();
            snap.label = label;
            snap.durationMs = GetTickCount64() - jobStart;
            wchar_t machine[256]{}; DWORD msz = 256; GetComputerNameW(machine, &msz);
            snap.machine = machine;
            OsviW vi{}; vi.sz = sizeof(vi);
            if (RtlGetVersion(&vi) == 0) snap.osBuild = vi.build;
            snap.flags = 0;
            snap.skipped = p->skipped;
            snap.denied = p->denied;
            for (auto& r : cfg.roots) snap.roots.push_back(r);
            bool ok = SaveSnapshot(snap, path);
            jobKind = kind;
            jobOk = ok;
            jobFile = path;
            if (!ok) jobErr = L"Could not write snapshot file";
            p->phase = 4;
            PostMessage(hwnd, WM_APP_JOB, kind, 0);
            });
    }

    void StartCompare() {
        if (busy || selA < 0 || selB < 0 || selA == selB) return;
        if (worker.joinable()) worker.join();
        busy = true;
        jobKind = 3;
        jobOk = false; jobErr.clear();
        jobDiff = DiffResult();
        std::wstring fa = snaps[selA].file, fb = snaps[selB].file;
        worker = std::thread([this, fa, fb] {
            Snapshot a, b;
            if (!LoadSnapshot(fa, a)) { jobErr = L"Cannot read the baseline snapshot"; jobOk = false; PostMessage(hwnd, WM_APP_JOB, 3, 0); return; }
            if (!LoadSnapshot(fb, b)) { jobErr = L"Cannot read the comparison snapshot"; jobOk = false; PostMessage(hwnd, WM_APP_JOB, 3, 0); return; }
            DiffResult d;
            ComputeDiff(a, b, d);
            jobDiff = std::move(d);
            jobOk = true;
            PostMessage(hwnd, WM_APP_JOB, 3, 0);
            });
    }

    void ApplyFilter() {
        view.clear();
        std::wstring q = LowerW(query);
        view.reserve(diff.changes.size());
        for (uint32_t i = 0; i < diff.changes.size(); ++i) {
            const Change& c = diff.changes[i];
            if (tabDom == 1 && c.domain != DOM_DISK) continue;
            if (tabDom == 2 && c.domain != DOM_REG) continue;
            if (tabType == 1 && c.type != CH_ADDED) continue;
            if (tabType == 2 && c.type != CH_MODIFIED) continue;
            if (tabType == 3 && c.type != CH_DELETED) continue;
            if (!q.empty()) {
                if (LowerW(c.path).find(q) == std::wstring::npos) {
                    if (c.name.empty() || LowerW(c.name).find(q) == std::wstring::npos) continue;
                }
            }
            view.push_back(i);
        }
        scroll = 0;
        bool stillVisible = false;
        for (uint32_t i : view) if ((int)i == selChange) { stillVisible = true; break; }
        if (!stillVisible) selChange = -1;
    }

    int FindSnap(const std::wstring& file) {
        for (size_t i = 0; i < snaps.size(); ++i) if (snaps[i].file == file) return (int)i;
        return -1;
    }

    void OnJobDone() {
        if (worker.joinable()) worker.join();
        busy = false;
        if (jobKind == 3) {
            if (jobOk) {
                diff = std::move(jobDiff);
                jobDiff = DiffResult();
                selChange = -1;
                ApplyFilter();
            }
        } else if (jobOk) {
            // selections are re-resolved by path: new snapshots insert at the front
            std::wstring prevA = (selA >= 0 && selA < (int)snaps.size()) ? snaps[selA].file : L"";
            ReloadSnapshots();
            int idx = FindSnap(jobFile);
            int a = FindSnap(prevA);
            if (idx >= 0) {
                if (jobKind == 1) { selA = idx; selB = -1; }
                else {
                    selB = idx;
                    if (a >= 0 && a != idx) selA = a;
                    else { selA = idx; selB = -1; }
                }
            }
            if (jobKind == 2 && selA >= 0 && selB >= 0) StartCompare();
        }
        if (!jobOk && !jobErr.empty() && jobErr != L"Scan cancelled") {
            MessageBoxW(hwnd, jobErr.c_str(), L"SnapDiff", MB_ICONWARNING | MB_OK);
        }
        prog.reset();
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    // ------------------------------------------------------------- render
    void Render() {
        if (!InitGfx()) return;
        UpdateDpi();
        rt->BeginDraw();
        rt->SetTransform(D2D1::Matrix3x2F::Identity());
        rt->Clear(Col(C_BG));
        hits.clear();
        DrawTop();
        DrawSide();
        DrawCenter();
        DrawStatus();
        if (driveOpen) DrawDriveMenu();
        if (expOpen) DrawExportMenu();
        if (ctxOpen) DrawCtxMenu();
        HRESULT hr = rt->EndDraw();
        if (hr == D2DERR_RECREATE_TARGET) DiscardGfx();
    }

    void DrawTop() {
        const float h = 68.f;
        Fill(D2D1::RectF(0, 0, W, h), C_BG2);
        Line(0, h - .5f, W, h - .5f, C_BORDER);
        Txt(L"SnapDiff", D2D1::RectF(20, 10, 520, 36), fTitle, C_TEXT);
        Txt(L"system snapshot  \u00b7  diff analyzer", D2D1::RectF(20, 36, 520, 56), fSmall, C_DIM2);

        float right = W - 18.f;
        float bh = 34.f, by = 17.f;
        float wExp = 92, wCmp = 104, wS2 = 92, wS1 = 92, gap = 8;
        float xExp = right - wExp, xCmp = xExp - gap - wCmp, xS2 = xCmp - gap - wS2, xS1 = xS2 - gap - wS1;

        Button(ID_EXPORT, D2D1::RectF(xExp, by, xExp + wExp, by + bh), L"Export", 0, !diff.changes.empty());
        Button(ID_COMPARE, D2D1::RectF(xCmp, by, xCmp + wCmp, by + bh), L"Compare", 0,
            !busy && selA >= 0 && selB >= 0 && selA != selB);
        Button(ID_SCAN2, D2D1::RectF(xS2, by, xS2 + wS2, by + bh), L"Scan 2", 1, !busy);
        Button(ID_SCAN1, D2D1::RectF(xS1, by, xS1 + wS1, by + bh), L"Scan 1", 1, !busy);

        float xCur = xS1;
        if (busy) {
            float cw = 92;
            xCur = xS1 - gap - cw;
            bool paused = prog && prog->paused.load();
            Button(ID_PAUSE_SCAN, D2D1::RectF(xCur, by, xCur + cw, by + bh), paused ? L"Resume" : L"Pause", 0, true);
            xCur -= gap + cw;
            Button(ID_CANCEL_SCAN, D2D1::RectF(xCur, by, xCur + cw, by + bh), L"Cancel", 2, true);
        }

        // drive chip
        std::wstring dlabel;
        if (driveSel >= 0 && driveSel < (int)drives.size()) {
            std::wstring root = drives[driveSel] + L"\\";
            ULARGE_INTEGER f{}, t{};
            GetDiskFreeSpaceExW(root.c_str(), &f, &t, nullptr);
            dlabel = drives[driveSel] + L"  \u00b7  " + FmtSize(t.QuadPart - f.QuadPart) + L" used";
        } else {
            dlabel = L"All drives (" + std::to_wstring(drives.size()) + L")";
        }
        float dw = (std::min)(340.f, (std::max)(170.f, Measure(dlabel, fSmall) + 52.f));
        float dx = xCur - gap - 10 - dw;
        if (dx < 330) dx = 330;
        D2D1_RECT_F dr = D2D1::RectF(dx, by, dx + dw, by + bh);
        bool dh = hot == ID_DRIVE;
        FillR(dr, 8, dh ? 0x222831 : 0x1A1E25);
        StrokeR(dr, 8, dh ? 0x3C4450 : 0x2A303A);
        TxtE(dlabel, D2D1::RectF(dr.left + 12, dr.top, dr.right - 26, dr.bottom), fSmall, 0xC9D1DB);
        Line(dr.right - 18, dr.top + 14, dr.right - 13, dr.top + 19, C_DIM);
        Line(dr.right - 13, dr.top + 19, dr.right - 8, dr.top + 14, C_DIM);
        AddHit(ID_DRIVE, dr);
    }

    void DrawSide() {
        const float tb = 68.f, sb = 30.f;
        float sw = 272.f;
        Fill(D2D1::RectF(0, tb, sw, H - sb), C_BG2);
        Line(sw - .5f, tb, sw - .5f, H - sb, C_BORDER);

        Txt(L"SNAPSHOTS", D2D1::RectF(18, tb + 14, sw - 18, tb + 32), fSmallB, C_DIM2);

        float y = tb + 40;
        float scopeH = 200.f;
        float listBottom = H - sb - scopeH - 10;
        int shown = 0;
        for (int i = 0; i < (int)snaps.size(); ++i) {
            if (y + 62 > listBottom) break;
            const SnapshotInfo& s = snaps[i];
            bool isA = i == selA, isB = i == selB;
            D2D1_RECT_F r = D2D1::RectF(12, y, sw - 14, y + 56);
            bool hov = hot == ID_SNAP_ITEM + i;
            FillR(r, 9, (isA || isB) ? 0x1C2A36 : (hov ? 0x1B2027 : 0x16191F));
            StrokeR(r, 9, (isA || isB) ? 0x2E5C7A : (hov ? 0x323944 : 0x22262E));
            if (isA || isB) Fill(D2D1::RectF(r.left, r.top + 8, r.left + 2.5f, r.bottom - 8), C_ACCENT);

            TxtE(s.label, D2D1::RectF(r.left + 14, r.top + 7, r.right - 40, r.top + 25), fBold,
                (isA || isB) ? C_TEXT : 0xCCD3DC);
            TxtE(FmtTime(s.created), D2D1::RectF(r.left + 14, r.top + 26, r.right - 12, r.top + 42), fSmall, C_DIM2);
            std::wstring sub = FmtCount(s.diskCount) + L" items  \u00b7  " + FmtSize(s.fileBytes);
            TxtE(sub, D2D1::RectF(r.left + 14, r.top + 40, r.right - 12, r.top + 55), fSmall, C_DIM2);

            if (isA || isB) {
                D2D1_RECT_F b = D2D1::RectF(r.right - 30, r.top + 8, r.right - 10, r.top + 26);
                FillR(b, 5, isA ? 0x2E5C7A : 0x3A2F55);
                Txt(isA ? L"A" : L"B", b, fBtn, isA ? 0x9BDCFF : 0xD6C2FF);
            }
            AddHit(ID_SNAP_ITEM + i, r);
            y += 62;
            ++shown;
        }
        if (snaps.empty()) {
            Txt(L"No snapshots yet.", D2D1::RectF(18, y + 2, sw - 18, y + 22), fSmall, C_DIM2);
            Txt(L"Run Scan 1 to create a baseline.", D2D1::RectF(18, y + 20, sw - 18, y + 40), fSmall, C_DIM2);
        }

        // scope block
        float sy = H - sb - scopeH;
        Line(14, sy, sw - 14, sy, C_BORDER);
        Txt(L"SCOPE", D2D1::RectF(18, sy + 10, sw - 18, sy + 28), fSmallB, C_DIM2);

        float ty = sy + 32;
        Toggle(ID_OPT + 0, D2D1::RectF(16, ty, sw - 16, ty + 22), L"Skip temp & caches", optTemp); ty += 25;
        Toggle(ID_OPT + 1, D2D1::RectF(16, ty, sw - 16, ty + 22), L"Skip system noise", optSys); ty += 25;
        Toggle(ID_OPT + 2, D2D1::RectF(16, ty, sw - 16, ty + 22), L"Skip recycle / restore", optRecycle); ty += 25;
        Toggle(ID_OPT + 3, D2D1::RectF(16, ty, sw - 16, ty + 22), L"Skip browser caches", optBrowser); ty += 25;
        Toggle(ID_OPT + 4, D2D1::RectF(16, ty, sw - 16, ty + 22), L"Include registry", optReg); ty += 30;

        D2D1_RECT_F del = D2D1::RectF(16, ty, sw - 16, ty + 30);
        Button(ID_SNAP_DELETE, del, L"Delete selected snapshot", 0, !busy && (selA >= 0 || selB >= 0));
    }

    void DrawCenter() {
        const float tb = 68.f, sb = 30.f;
        float x0 = 272.f, y0 = tb, cw = W - x0, chh = H - sb - tb;
        Fill(D2D1::RectF(x0, y0, W, H - sb), C_BG);

        // ---- toolbar
        float bar = 54.f;
        float px = x0 + 16, py = y0 + 11, ph = 32;
        struct T { int id; const wchar_t* label; float w; };
        T tabs[3] = { {ID_TAB + 0, L"All Changes", 108}, {ID_TAB + 1, L"Disk", 70}, {ID_TAB + 2, L"Registry", 88} };
        for (int i = 0; i < 3; ++i) {
            Chip(tabs[i].id, D2D1::RectF(px, py, px + tabs[i].w, py + ph), tabs[i].label, tabDom == i);
            px += tabs[i].w + 6;
        }
        px += 12;
        Line(px - 6, py + 4, px - 6, py + ph - 4, C_BORDER2);
        px += 8;
        T tyf[4] = { {ID_TYPEF + 0, L"All", 48}, {ID_TYPEF + 1, L"Added", 62}, {ID_TYPEF + 2, L"Modified", 76}, {ID_TYPEF + 3, L"Deleted", 70} };
        for (int i = 0; i < 4; ++i) {
            if (px + tyf[i].w > W - 320) break;
            Chip(tyf[i].id, D2D1::RectF(px, py, px + tyf[i].w, py + ph), tyf[i].label, tabType == i);
            px += tyf[i].w + 6;
        }

        float sw = 232.f, sx = W - 16 - sw - 40;
        if (sx > px + 10) {
            D2D1_RECT_F sr = D2D1::RectF(sx, py, sx + sw, py + ph);
            FillR(sr, 8, searchFocus ? 0x1C2128 : 0x181C22);
            StrokeR(sr, 8, searchFocus ? 0x2E5C7A : 0x2A303A);
            // magnifier
            float cx = sr.left + 16, cy = sr.top + 15;
            br->SetColor(Col(searchFocus ? C_ACCENT : C_DIM2));
            rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), 5.f, 5.f), br, 1.4f);
            Line(cx + 4, cy + 4, cx + 8, cy + 8, searchFocus ? C_ACCENT : C_DIM2, 1.f, 1.4f);
            D2D1_RECT_F tr = D2D1::RectF(sr.left + 30, sr.top, sr.right - 10, sr.bottom);
            if (query.empty()) Txt(L"Search paths\u2026", tr, fBody, C_DIM2);
            else {
                TxtE(query, tr, fBody, C_TEXT);
                if (searchFocus && caretOn) {
                    float wq = (std::min)(Measure(query, fBody), tr.right - tr.left);
                    Line(tr.left + wq + 1, sr.top + 9, tr.left + wq + 1, sr.bottom - 9, C_ACCENT);
                }
            }
            AddHit(ID_SEARCH, sr);
        }
        D2D1_RECT_F dt = D2D1::RectF(W - 16 - 34, py, W - 16, py + ph);
        Button(ID_DETAILS, dt, detailsOpen ? L"\u25e8" : L"\u25e7", 0, true);

        Line(x0, y0 + bar - .5f, W, y0 + bar - .5f, C_BORDER);

        // ---- table
        bool showDetails = detailsOpen && cw > 720;
        float dW = showDetails ? 372.f : 0.f;
        float tw = cw - dW;
        float ty0 = y0 + bar, th = chh - bar;
        D2D1_RECT_F thdr = D2D1::RectF(x0, ty0, x0 + tw, ty0 + 30);
        Fill(thdr, 0x151920);
        Line(x0, ty0 + 30 - .5f, x0 + tw, ty0 + 30 - .5f, C_BORDER);

        float cType = 84, cKind = 62, cSize = 118, cTime = 148;
        float cPath = (std::max)(120.f, tw - cType - cKind - cSize - cTime - 26);
        float cx = x0 + 14;
        Txt(L"CHANGE", D2D1::RectF(cx, ty0, cx + cType, ty0 + 30), fSmallB, C_DIM2); cx += cType;
        Txt(L"KIND", D2D1::RectF(cx, ty0, cx + cKind, ty0 + 30), fSmallB, C_DIM2); cx += cKind;
        Txt(L"PATH", D2D1::RectF(cx, ty0, cx + cPath, ty0 + 30), fSmallB, C_DIM2); cx += cPath;
        Txt(L"SIZE", D2D1::RectF(cx, ty0, cx + cSize, ty0 + 30), fSmallB, C_DIM2); cx += cSize;
        Txt(L"MODIFIED", D2D1::RectF(cx, ty0, cx + cTime, ty0 + 30), fSmallB, C_DIM2);

        D2D1_RECT_F body = D2D1::RectF(x0, ty0 + 30, x0 + tw, y0 + chh);
        rTableBody = body;
        const float rowH = 26.f;
        float bodyH = body.bottom - body.top;
        float maxScroll = (std::max)(0.f, (float)view.size() * rowH - bodyH);
        if (scroll > maxScroll) scroll = maxScroll;
        if (scroll < 0) scroll = 0;

        rt->PushAxisAlignedClip(body, D2D1_ANTIALIAS_MODE_ALIASED);
        if (view.empty()) {
            std::wstring msg = diff.changes.empty() ? L"No comparison loaded" : L"No changes match these filters";
            std::wstring sub = diff.changes.empty()
                ? L"Run Scan 1, change the system, then Scan 2 \u2014 or pick two snapshots on the left and press Compare."
                : L"Try clearing the search box or switching the filter tabs.";
            float bw = body.right - body.left;
            float mw = Measure(msg, fTitle);
            Txt(msg, D2D1::RectF(body.left + (bw - mw) / 2, body.top + bodyH / 2 - 40, body.right, body.top + bodyH / 2 - 12), fTitle, 0x6C7582);
            float sw2 = Measure(sub, fSmall);
            if (sw2 > bw - 80) { sub = Ellip(sub, bw - 80, fSmall); sw2 = Measure(sub, fSmall); }
            Txt(sub, D2D1::RectF(body.left + (bw - sw2) / 2, body.top + bodyH / 2 - 4, body.right, body.top + bodyH / 2 + 20), fSmall, 0x5A626E);
        }
        int first = (int)(scroll / rowH);
        int last = first + (int)(bodyH / rowH) + 2;
        if (last > (int)view.size()) last = (int)view.size();
        for (int vi = first; vi < last; ++vi) {
            if (vi < 0) continue;
            uint32_t ci = view[vi];
            const Change& c = diff.changes[ci];
            float ry = body.top + vi * rowH - scroll;
            D2D1_RECT_F rr = D2D1::RectF(body.left, ry, body.right, ry + rowH);
            bool sel = ((int)ci == selChange);
            if (sel) Fill(rr, 0x1B2C3A);
            else if ((vi & 1) == 1) Fill(rr, 0x12151A);
            UINT32 col = c.type == CH_ADDED ? C_GREEN : c.type == CH_MODIFIED ? C_AMBER : C_RED;
            // left accent
            Fill(D2D1::RectF(rr.left, ry + 3, rr.left + 2, ry + rowH - 3), col, 0.85f);

            float x = body.left + 14;
            std::wstring tag = c.type == CH_ADDED ? L"ADDED" : c.type == CH_MODIFIED ? L"MODIFIED" : L"DELETED";
            Txt(tag, D2D1::RectF(x, ry, x + cType, ry + rowH), fSmallB, col);
            x += cType;
            std::wstring kind = c.sub == SUB_FILE ? L"File" : c.sub == SUB_DIR ? L"Folder" : c.sub == SUB_KEY ? L"Key" : L"Value";
            Txt(kind, D2D1::RectF(x, ry, x + cKind, ry + rowH), fSmall, C_DIM2);
            x += cKind;

            std::wstring disp = c.path;
            if (c.sub == SUB_VALUE) disp += L"\\" + (c.name.empty() ? std::wstring(L"(Default)") : c.name);
            TxtM(disp, D2D1::RectF(x, ry, x + cPath - 8, ry + rowH), fBody, c.type == CH_DELETED ? 0x9AA3AE : 0xDCE2E9);
            x += cPath;

            std::wstring sz;
            if (c.domain == DOM_DISK) {
                if (c.sub == SUB_DIR) sz = c.type == CH_MODIFIED ? L"attributes" : L"folder";
                else if (c.type == CH_MODIFIED) sz = FmtSize(c.oldSize) + L" \u2192 " + FmtSize(c.newSize);
                else if (c.type == CH_ADDED) sz = L"+" + FmtSize(c.newSize);
                else sz = L"\u2212" + FmtSize(c.oldSize);
            } else {
                if (c.type == CH_MODIFIED) sz = L"value changed";
                else if (c.type == CH_ADDED) sz = L"new value";
                else sz = L"removed";
            }
            Txt(sz, D2D1::RectF(x, ry, x + cSize - 10, ry + rowH), fNum, C_DIM);
            x += cSize;
            uint64_t t = c.type == CH_DELETED ? c.oldTime : c.newTime;
            Txt(t ? FmtTime(t) : L"\u2014", D2D1::RectF(x, ry, x + cTime, ry + rowH), fSmall, C_DIM2);
        }
        rt->PopAxisAlignedClip();

        // scrollbar
        if (maxScroll > 0) {
            float trackH = bodyH;
            float thumbH = (std::max)(28.f, trackH * (bodyH / ((float)view.size() * rowH)));
            float t = scroll / maxScroll;
            float ty = body.top + t * (trackH - thumbH);
            FillR(D2D1::RectF(body.right - 7, ty, body.right - 3, ty + thumbH), 2.f, 0x39404C);
        }

        // ---- details
        if (showDetails) {
            float dx = x0 + tw;
            Fill(D2D1::RectF(dx, ty0, W, y0 + chh), 0x121519);
            Line(dx + .5f, ty0, dx + .5f, y0 + chh, C_BORDER);
            DrawDetails(D2D1::RectF(dx + 1, ty0, W, y0 + chh));
        }
    }

    void DrawDetails(D2D1_RECT_F r) {
        float pad = 18.f;
        float y = r.top + 14;
        Txt(L"DETAILS", D2D1::RectF(r.left + pad, y, r.right - 40, y + 20), fSmallB, C_DIM2);
        y += 30;

        if (selChange < 0 || selChange >= (int)diff.changes.size()) {
            Txt(L"Select a change to inspect", D2D1::RectF(r.left + pad, y, r.right - pad, y + 22), fSmall, 0x606874);
            return;
        }
        const Change& c = diff.changes[selChange];
        UINT32 col = c.type == CH_ADDED ? C_GREEN : c.type == CH_MODIFIED ? C_AMBER : C_RED;
        std::wstring tag = c.type == CH_ADDED ? L"ADDED" : c.type == CH_MODIFIED ? L"MODIFIED" : L"DELETED";
        Txt(tag, D2D1::RectF(r.left + pad, y, r.right - pad, y + 22), fBold, col);
        y += 24;

        auto field = [&](const wchar_t* k, const std::wstring& v, UINT32 vc = C_TEXT, IDWriteTextFormat* f = nullptr) {
            if (v.empty()) return;
            Txt(k, D2D1::RectF(r.left + pad, y, r.right - pad, y + 16), fSmall, C_DIM2);
            y += 16;
            if (!f) f = fBody;
            float h = 18;
            if (f == fWrap) {
                IDWriteTextLayout* lay = nullptr;
                if (SUCCEEDED(dwf->CreateTextLayout(v.c_str(), (UINT32)v.size(), fWrap, r.right - r.left - pad * 2, 400, &lay)) && lay) {
                    DWRITE_TEXT_METRICS m{}; lay->GetMetrics(&m); h = (std::max)(18.f, m.height); lay->Release();
                }
            }
            br->SetColor(Col(vc));
            rt->DrawTextW(v.c_str(), (UINT32)v.size(), f, D2D1::RectF(r.left + pad, y, r.right - pad, y + h + 4), br,
                D2D1_DRAW_TEXT_OPTIONS_CLIP);
            y += h + 10;
            };
        field(L"PATH", c.path, 0xDCE2E9, fWrap);
        if (c.sub == SUB_VALUE) field(L"VALUE NAME", c.name.empty() ? std::wstring(L"(Default)") : c.name);
        field(L"KIND", c.sub == SUB_FILE ? L"File" : c.sub == SUB_DIR ? L"Folder" : c.sub == SUB_KEY ? L"Registry key" : L"Registry value");

        if (c.domain == DOM_DISK) {
            if (c.sub == SUB_DIR) {
                field(L"SIZE", L"Folder \u2014 no byte size tracked");
            } else if (c.type == CH_MODIFIED) {
                field(L"SIZE", FmtSize(c.oldSize) + L"  \u2192  " + FmtSize(c.newSize));
                int64_t d = (int64_t)c.newSize - (int64_t)c.oldSize;
                std::wstring ds = (d >= 0 ? L"+" : L"\u2212") + FmtSize((uint64_t)(d >= 0 ? d : -d));
                field(L"DELTA", ds, d >= 0 ? C_GREEN : C_RED);
            } else if (c.type == CH_ADDED) field(L"SIZE", FmtSize(c.newSize));
            else field(L"SIZE", FmtSize(c.oldSize));
            if (c.oldTime && c.type != CH_ADDED) field(L"MODIFIED (BEFORE)", FmtTime(c.oldTime), C_DIM);
            if (c.newTime && c.type != CH_DELETED) field(L"MODIFIED (AFTER)", FmtTime(c.newTime), C_DIM);
        } else if (c.sub != SUB_KEY) {
            auto tn = [](uint32_t t) -> std::wstring {
                switch (t) {
                case REG_SZ: return L"REG_SZ"; case REG_EXPAND_SZ: return L"REG_EXPAND_SZ";
                case REG_BINARY: return L"REG_BINARY"; case REG_DWORD: return L"REG_DWORD";
                case REG_QWORD: return L"REG_QWORD"; case REG_MULTI_SZ: return L"REG_MULTI_SZ";
                default: return L"type " + std::to_wstring(t);
                }
                };
            if (c.type == CH_MODIFIED) field(L"TYPE", tn(c.oldType) + L"  \u2192  " + tn(c.newType));
            else if (c.type == CH_ADDED) field(L"TYPE", tn(c.newType));
            else field(L"TYPE", tn(c.oldType));

            if (!c.oldData.empty() || !c.newData.empty()) {
                if (c.type != CH_ADDED) {
                    D2D1_RECT_F box = D2D1::RectF(r.left + pad, y, r.right - pad, y + 52);
                    FillR(box, 6, 0x171B21); StrokeR(box, 6, 0x252A33);
                    Txt(L"BEFORE", D2D1::RectF(box.left + 10, box.top + 4, box.right - 10, box.top + 20), fSmall, C_DIM2);
                    TxtE(c.oldData.empty() ? std::wstring(L"(empty)") : c.oldData, D2D1::RectF(box.left + 10, box.top + 20, box.right - 10, box.bottom - 4), fMono, 0xC8D0DA);
                    y += 60;
                }
                if (c.type != CH_DELETED) {
                    D2D1_RECT_F box = D2D1::RectF(r.left + pad, y, r.right - pad, y + 52);
                    FillR(box, 6, 0x16211C); StrokeR(box, 6, 0x24402F);
                    Txt(L"AFTER", D2D1::RectF(box.left + 10, box.top + 4, box.right - 10, box.top + 20), fSmall, C_DIM2);
                    TxtE(c.newData.empty() ? std::wstring(L"(empty)") : c.newData, D2D1::RectF(box.left + 10, box.top + 20, box.right - 10, box.bottom - 4), fMono, 0xC8D0DA);
                    y += 60;
                }
            }
        }

        // actions
        float by = r.bottom - 88;
        D2D1_RECT_F b1 = D2D1::RectF(r.left + pad, by, r.right - pad, by + 30);
        Button(ID_CTX_OPEN, b1, c.domain == DOM_DISK ? L"Open in Explorer" : L"Jump to registry key", 0, true);
        D2D1_RECT_F b2 = D2D1::RectF(r.left + pad, by + 36, r.right - pad, by + 66);
        Button(ID_CTX_COPY, b2, L"Copy path", 0, true);
    }

    void DrawStatus() {
        float h = 30.f, y = H - h;
        Fill(D2D1::RectF(0, y, W, H), C_BG2);
        Line(0, y + .5f, W, y + .5f, C_BORDER);

        std::wstring left;
        float frac = -1.f;
        if (busy && prog) {
            int ph = prog->phase.load();
            std::wstring p = prog->GetPath();
            if (ph == 1) {
                left = L"Scanning  " + p;
                uint64_t tb = prog->totalBytes.load(), bb = prog->bytes.load();
                frac = tb ? 0.75f * (float)((double)bb / (double)tb) : 0.f;
                if (frac > 0.75f) frac = 0.75f;
            } else if (ph == 2) {
                left = L"Registry  " + p;
                frac = 0.75f + 0.20f * (std::min)(1.f, (float)prog->regKeys.load() / 1000000.f);
            } else if (ph == 3) { left = L"Writing snapshot\u2026"; frac = 0.97f; }
            else { left = L"Finishing\u2026"; frac = 0.99f; }
            if (prog->paused.load()) left = L"Paused  \u00b7  " + left;
        } else if (!diff.changes.empty()) {
            left = FmtCount(diff.total) + L" changes  \u00b7  +" + std::to_wstring(diff.diskAdded + diff.regAdded) +
                L"  ~" + std::to_wstring(diff.diskModified + diff.regModified) +
                L"  \u2212" + std::to_wstring(diff.diskDeleted + diff.regDeleted);
        } else {
            left = admin ? L"Ready" : L"Ready \u00b7 standard user";
        }
        // Elevate button sits directly after the (possibly ellipsized) status text
        float leftMax = W * 0.40f;
        std::wstring shownLeft = Ellip(left, leftMax, fSmall);
        Txt(shownLeft, D2D1::RectF(16, y, 16 + leftMax, H), fSmall, C_DIM);
        if (!admin && !busy) {
            float ex = 16 + Measure(shownLeft, fSmall) + 14;
            Button(ID_ELEVATE, D2D1::RectF(ex, y + 3, ex + 64, y + 27), L"Elevate", 0, true);
        }

        float bx = W * 0.52f, bw = (std::min)(220.f, W * 0.16f);
        if (frac >= 0) {
            D2D1_RECT_F track = D2D1::RectF(bx, y + 12, bx + bw, y + 18);
            FillR(track, 3, 0x22262E);
            float fw = (bw - 2) * (frac < 0.005f ? 0.005f : frac);
            FillR(D2D1::RectF(bx + 1, y + 13, bx + 1 + fw, y + 17), 2, C_ACCENT);
        }

        // right metrics
        std::wstring right;
        if (busy && prog) {
            uint64_t el = (GetTickCount64() - prog->startTick.load()) / 1000;
            uint64_t items = prog->files.load() + prog->regKeys.load() + prog->regVals.load();
            double rate = el ? (double)items / (double)el : 0.0;
            wchar_t buf[256];
            std::wstring eta = L"\u2014";
            if (prog->phase.load() == 1 && frac > 0.02f) {
                double tot = (double)el / frac;
                uint64_t rem = (uint64_t)(std::max)(0.0, tot - (double)el);
                swprintf(buf, 256, L"%02llu:%02llu", (unsigned long long)(rem / 60), (unsigned long long)(rem % 60));
                eta = buf;
            }
            if (rate >= 1000.0)
                swprintf(buf, 256, L"%s files  \u00b7  %s  \u00b7  %.1fk items/s  \u00b7  ETA %s",
                    FmtCount(prog->files.load()).c_str(), FmtSize(prog->bytes.load()).c_str(), rate / 1000.0, eta.c_str());
            else
                swprintf(buf, 256, L"%s files  \u00b7  %s  \u00b7  %.0f items/s  \u00b7  ETA %s",
                    FmtCount(prog->files.load()).c_str(), FmtSize(prog->bytes.load()).c_str(), rate, eta.c_str());
            right = buf;
            if (prog->regKeys.load()) right += L"  \u00b7  " + FmtCount(prog->regKeys.load()) + L" keys";
        } else if (!diff.changes.empty()) {
            right = FmtSize(diff.bytesAdded) + L" added  \u00b7  " + FmtSize(diff.bytesRemoved) + L" removed";
        }
        uint64_t sk = busy && prog ? prog->skipped.load() + prog->regDenied.load()
            : (selA >= 0 && selA < (int)snaps.size() ? snaps[selA].skipped + snaps[selA].denied : 0);
        float rx = W - 16;
        if (sk) {
            std::wstring s = L"\u26a0 " + FmtCount(sk) + L" skipped";
            float w = Measure(s, fSmall) + 10;
            Txt(s, D2D1::RectF(rx - w, y, rx, H), fSmall, C_AMBER);
            rx -= w + 16;
        }
        if (!right.empty()) Txt(right, D2D1::RectF((std::max)(bx + bw + 20, rx - 460.f), y, rx, H), fNum, C_DIM);
    }

    void DrawDriveMenu() {
        float w = 300;
        float x = 330, y = 60;
        // anchor under chip
        for (auto& h : hits) if (h.id == ID_DRIVE) { x = h.r.left; y = h.r.bottom + 4; }
        int n = (int)drives.size() + 1;
        float hh = 12 + n * 30.f;
        D2D1_RECT_F r = D2D1::RectF(x, y, x + w, y + hh);
        FillR(r, 8, 0x1B1F26); StrokeR(r, 8, 0x333A45);
        float yy = y + 6;
        auto item = [&](int id, const std::wstring& label, bool on) {
            D2D1_RECT_F ir = D2D1::RectF(r.left + 5, yy, r.right - 5, yy + 28);
            if (hot == id) FillR(ir, 6, 0x252B34);
            TxtE(label, D2D1::RectF(ir.left + 10, ir.top, ir.right - 10, ir.bottom), fSmall, on ? C_ACCENT : 0xC9D1DB);
            AddHit(id, ir);
            yy += 30;
            };
        item(ID_DRIVE_ITEM + 0, L"All fixed drives", driveSel < 0);
        for (int i = 0; i < (int)drives.size(); ++i) {
            std::wstring root = drives[i] + L"\\";
            ULARGE_INTEGER f{}, t{};
            GetDiskFreeSpaceExW(root.c_str(), &f, &t, nullptr);
            std::wstring lab = drives[i] + L"    " + FmtSize(t.QuadPart - f.QuadPart) + L" used of " + FmtSize(t.QuadPart);
            item(ID_DRIVE_ITEM + 1 + i, lab, driveSel == i);
        }
    }

    void DrawExportMenu() {
        float w = 210, hgt = 3 * 32.f + 12;
        float x = W - 18 - w, y = 60;
        D2D1_RECT_F r = D2D1::RectF(x, y, x + w, y + hgt);
        FillR(r, 8, 0x1B1F26); StrokeR(r, 8, 0x333A45);
        float yy = y + 6;
        const wchar_t* labels[3] = { L"Export as JSON", L"Export as CSV", L"Export as TXT" };
        for (int i = 0; i < 3; ++i) {
            int id = ID_EXP_JSON + i;
            D2D1_RECT_F ir = D2D1::RectF(r.left + 5, yy, r.right - 5, yy + 30);
            if (hot == id) FillR(ir, 6, 0x252B34);
            Txt(labels[i], D2D1::RectF(ir.left + 10, ir.top, ir.right - 10, ir.bottom), fSmall, 0xC9D1DB);
            AddHit(id, ir);
            yy += 32;
        }
    }

    void DrawCtxMenu() {
        POINT pt = ctxPt;
        ScreenToClient(hwnd, &pt);
        float x = (float)pt.x / dpi, y = (float)pt.y / dpi;
        float w = 230, hgt = 4 * 30.f + 10;
        if (x + w > W) x = W - w - 6;
        if (y + hgt > H) y = H - hgt - 6;
        D2D1_RECT_F r = D2D1::RectF(x, y, x + w, y + hgt);
        FillR(r, 8, 0x1B1F26); StrokeR(r, 8, 0x3A424E);
        const wchar_t* labels[4] = { L"Open in Explorer", L"Copy path", L"Copy new value", L"Jump to registry key" };
        int ids[4] = { ID_CTX_OPEN, ID_CTX_COPY, ID_CTX_COPYVAL, ID_CTX_JUMP };
        bool en[4] = { true, true, true, true };
        if (selChange >= 0 && selChange < (int)diff.changes.size()) {
            const Change& c = diff.changes[selChange];
            en[0] = c.domain == DOM_DISK;
            en[2] = c.domain == DOM_REG && !c.newData.empty();
            en[3] = c.domain == DOM_REG;
        }
        float yy = y + 5;
        for (int i = 0; i < 4; ++i) {
            D2D1_RECT_F ir = D2D1::RectF(r.left + 5, yy, r.right - 5, yy + 28);
            if (hot == ids[i] && en[i]) FillR(ir, 6, 0x252B34);
            Txt(labels[i], D2D1::RectF(ir.left + 10, ir.top, ir.right - 10, ir.bottom), fSmall,
                en[i] ? 0xC9D1DB : 0x505864);
            if (en[i]) AddHit(ids[i], ir);
            yy += 30;
        }
    }

    // ------------------------------------------------------------- input
    int HitTest(float x, float y) {
        for (int i = (int)hits.size() - 1; i >= 0; --i) {
            const auto& h = hits[i];
            if (x >= h.r.left && x <= h.r.right && y >= h.r.top && y <= h.r.bottom) return h.id;
        }
        return 0;
    }

    int RowAt(float x, float y) {
        if (x < rTableBody.left || x > rTableBody.right || y < rTableBody.top || y > rTableBody.bottom) return -1;
        float rowH = 26.f;
        int vi = (int)((y - rTableBody.top + scroll) / rowH);
        if (vi < 0 || vi >= (int)view.size()) return -1;
        return (int)view[vi];
    }

    void OnClick(int id, float x, float y) {
        if (id >= ID_DRIVE_ITEM && id < ID_DRIVE_ITEM + 64) {
            driveSel = id - ID_DRIVE_ITEM - 1;
            driveOpen = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (id >= ID_SNAP_ITEM && id < ID_SNAP_ITEM + 50) {
            int i = id - ID_SNAP_ITEM;
            if (i == selA) { selA = selB; selB = -1; }
            else if (i == selB) selB = -1;
            else if (selA < 0) selA = i;
            else if (selB < 0) { selB = i; StartCompare(); }
            else { selA = selB; selB = i; StartCompare(); }
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (id >= ID_TAB && id < ID_TAB + 10) { tabDom = id - ID_TAB; ApplyFilter(); }
        else if (id >= ID_TYPEF && id < ID_TYPEF + 10) { tabType = id - ID_TYPEF; ApplyFilter(); }
        else if (id >= ID_OPT && id < ID_OPT + 10) {
            int i = id - ID_OPT;
            if (i == 0) optTemp = !optTemp;
            if (i == 1) optSys = !optSys;
            if (i == 2) optRecycle = !optRecycle;
            if (i == 3) optBrowser = !optBrowser;
            if (i == 4) optReg = !optReg;
        }
        else switch (id) {
        case ID_SCAN1: StartScan(1); break;
        case ID_SCAN2: StartScan(2); break;
        case ID_COMPARE: StartCompare(); break;
        case ID_CANCEL_SCAN: if (prog) prog->cancel = true; break;
        case ID_PAUSE_SCAN: if (prog) prog->paused = !prog->paused.load(); break;
        case ID_DRIVE: driveOpen = !driveOpen; expOpen = false; ctxOpen = false; break;
        case ID_EXPORT: expOpen = !expOpen; driveOpen = false; ctxOpen = false; break;
        case ID_SEARCH: searchFocus = true; SetTimer(hwnd, 2, 500, nullptr); break;
        case ID_DETAILS: detailsOpen = !detailsOpen; break;
        case ID_ELEVATE: Elevate(); break;
        case ID_SNAP_DELETE: DeleteSelected(); break;
        case ID_EXP_JSON: expOpen = false; DoExport(0); break;
        case ID_EXP_CSV: expOpen = false; DoExport(1); break;
        case ID_EXP_TXT: expOpen = false; DoExport(2); break;
        case ID_CTX_OPEN: OpenSelected(false); ctxOpen = false; break;
        case ID_CTX_COPY: CopySelected(false); ctxOpen = false; break;
        case ID_CTX_COPYVAL: CopySelected(true); ctxOpen = false; break;
        case ID_CTX_JUMP: OpenSelected(true); ctxOpen = false; break;
        case ID_EMPTY_SCAN1: StartScan(1); break;
        default: break;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void DeleteSelected() {
        int idx = selA >= 0 ? selA : selB;
        if (idx < 0 || idx >= (int)snaps.size()) return;
        std::wstring msg = L"Delete snapshot \"" + snaps[idx].label + L"\" from " + FmtTime(snaps[idx].created) + L"?";
        if (MessageBoxW(hwnd, msg.c_str(), L"SnapDiff", MB_ICONQUESTION | MB_YESNO) != IDYES) return;
        DeleteFileW(snaps[idx].file.c_str());
        int keepA = selA, keepB = selB;
        ReloadSnapshots();
        selA = selB = -1;
        if (keepA >= 0 && keepA != idx) selA = keepA > idx ? keepA - 1 : keepA;
        if (keepB >= 0 && keepB != idx) selB = keepB > idx ? keepB - 1 : keepB;
        if (selA >= (int)snaps.size()) selA = -1;
        if (selB >= (int)snaps.size()) selB = -1;
        diff = DiffResult(); view.clear(); selChange = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void Elevate() {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.lpVerb = L"runas";
        sei.lpFile = exe;
        sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei)) PostMessage(hwnd, WM_CLOSE, 0, 0);
    }

    void DoExport(int fmt) {
        if (selA < 0 || selB < 0 || diff.changes.empty()) return;
        wchar_t path[MAX_PATH] = L"";
        const wchar_t* filter = fmt == 0 ? L"JSON report (*.json)\0*.json\0All files\0*.*\0"
            : fmt == 1 ? L"CSV report (*.csv)\0*.csv\0All files\0*.*\0"
            : L"Text report (*.txt)\0*.txt\0All files\0*.*\0";
        const wchar_t* ext = fmt == 0 ? L"json" : fmt == 1 ? L"csv" : L"txt";
        SYSTEMTIME st; GetLocalTime(&st);
        swprintf(path, MAX_PATH, L"diff-%04d%02d%02d-%02d%02d.%s", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, ext);
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = hwnd;
        ofn.lpstrFilter = filter;
        ofn.lpstrFile = path;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrDefExt = ext;
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&ofn)) return;
        bool ok = false;
        if (fmt == 0) ok = ExportJSON(diff, snaps[selA], snaps[selB], path);
        else if (fmt == 1) ok = ExportCSV(diff, path);
        else ok = ExportTXT(diff, snaps[selA], snaps[selB], path);
        if (!ok) MessageBoxW(hwnd, L"The report could not be written.", L"Export", MB_ICONERROR | MB_OK);
    }

    const Change* SelChange() const {
        if (selChange < 0 || selChange >= (int)diff.changes.size()) return nullptr;
        return &diff.changes[selChange];
    }

    void CopySelected(bool value) {
        const Change* c = SelChange();
        if (!c) return;
        std::wstring text;
        if (value) text = c->newData.empty() ? c->oldData : c->newData;
        else {
            text = c->path;
            if (c->sub == SUB_VALUE) text += L"\\" + (c->name.empty() ? std::wstring(L"(Default)") : c->name);
        }
        if (text.empty()) return;
        if (OpenClipboard(hwnd)) {
            EmptyClipboard();
            size_t bytes = (text.size() + 1) * sizeof(wchar_t);
            HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (g) {
                void* p = GlobalLock(g);
                memcpy(p, text.c_str(), bytes);
                GlobalUnlock(g);
                SetClipboardData(CF_UNICODETEXT, g);
            }
            CloseClipboard();
        }
    }

    void OpenSelected(bool registry) {
        const Change* c = SelChange();
        if (!c) return;
        if (c->domain == DOM_DISK && !registry) {
            std::wstring args = L"/select,\"" + c->path + L"\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
            return;
        }
        std::wstring kp = c->path;
        // HKLM -> HKEY_LOCAL_MACHINE ...
        struct M { const wchar_t* a; const wchar_t* b; };
        static const M maps[] = {
            {L"HKLM", L"HKEY_LOCAL_MACHINE"}, {L"HKCU", L"HKEY_CURRENT_USER"},
            {L"HKCR", L"HKEY_CLASSES_ROOT"}, {L"HKU", L"HKEY_USERS"},
            {L"HKCC", L"HKEY_CURRENT_CONFIG"} };
        for (auto& m : maps) {
            size_t n = wcslen(m.a);
            if (kp.compare(0, n, m.a) == 0 && (kp.size() == n || kp[n] == L'\\')) {
                kp = std::wstring(m.b) + kp.substr(n);
                break;
            }
        }
        HKEY hk = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Applets\\Regedit",
            0, nullptr, 0, KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS) {
            std::wstring v = L"Computer\\" + kp;
            RegSetValueExW(hk, L"LastKey", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
            RegCloseKey(hk);
        }
        ShellExecuteW(nullptr, L"open", L"regedit.exe", nullptr, nullptr, SW_SHOWNORMAL);
    }

    void OnChar(wchar_t ch) {
        if (!searchFocus) return;
        if (ch == 8) { if (!query.empty()) query.pop_back(); }
        else if (ch == 27) { searchFocus = false; }
        else if (ch >= 32) query.push_back(ch);
        else return;
        ApplyFilter();
        caretOn = true;
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void OnKey(WPARAM k) {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (ctrl && (k == '1')) StartScan(1);
        else if (ctrl && (k == '2')) StartScan(2);
        else if (ctrl && (k == 'E')) { if (!diff.changes.empty()) DoExport(0); }
        else if (k == VK_F5) StartCompare();
        else if (k == VK_ESCAPE) {
            if (searchFocus) { searchFocus = false; InvalidateRect(hwnd, nullptr, FALSE); }
            driveOpen = expOpen = ctxOpen = false;
        }
        else if (k == VK_DOWN || k == VK_UP) {
            if (view.empty()) return;
            int cur = -1;
            for (int i = 0; i < (int)view.size(); ++i) if ((int)view[i] == selChange) { cur = i; break; }
            if (k == VK_DOWN) cur = (std::min)((int)view.size() - 1, cur + 1);
            else cur = (std::max)(0, cur < 0 ? 0 : cur - 1);
            selChange = (int)view[cur];
            float rowH = 26.f;
            float vy = cur * rowH;
            float bodyH = rTableBody.bottom - rTableBody.top;
            if (vy < scroll) scroll = vy;
            if (vy + rowH > scroll + bodyH) scroll = vy + rowH - bodyH;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    }

    void OnMouseMove(float x, float y) {
        int h = HitTest(x, y);
        if (h != hot) { hot = h; InvalidateRect(hwnd, nullptr, FALSE); }
        SetCursor(LoadCursorW(nullptr, (h && h != ID_SEARCH) ? IDC_HAND : IDC_ARROW));
    }

    void OnWheel(float x, float y, int delta) {
        if (x < rTableBody.left || x > rTableBody.right || y < rTableBody.top || y > rTableBody.bottom) return;
        float rowH = 26.f;
        float bodyH = rTableBody.bottom - rTableBody.top;
        float maxScroll = (std::max)(0.f, (float)view.size() * rowH - bodyH);
        scroll -= delta / 120.f * rowH * 3.f;
        if (scroll < 0) scroll = 0;
        if (scroll > maxScroll) scroll = maxScroll;
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    // ------------------------------------------------------------- wndproc
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        App* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto cs = (CREATESTRUCTW*)lp;
            self = (App*)cs->lpCreateParams;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)self);
            self->hwnd = hwnd;
        } else {
            self = (App*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);

        switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            self->Render();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SIZE: {
            if (self->rt) {
                RECT rc; GetClientRect(hwnd, &rc);
                self->rt->Resize(D2D1::SizeU((std::max)(1L, rc.right), (std::max)(1L, rc.bottom)));
            }
            self->UpdateDpi();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_DPICHANGED: {
            RECT* r = (RECT*)lp;
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
            self->UpdateDpi();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto mm = (MINMAXINFO*)lp;
            mm->ptMinTrackSize.x = (LONG)(1020 * self->dpi);
            mm->ptMinTrackSize.y = (LONG)(620 * self->dpi);
            return 0;
        }
        case WM_MOUSEMOVE: {
            float x = (float)GET_X_LPARAM(lp) / self->dpi, y = (float)GET_Y_LPARAM(lp) / self->dpi;
            self->OnMouseMove(x, y);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd, &pt);
            self->OnWheel((float)pt.x / self->dpi, (float)pt.y / self->dpi, GET_WHEEL_DELTA_WPARAM(wp));
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float x = (float)GET_X_LPARAM(lp) / self->dpi, y = (float)GET_Y_LPARAM(lp) / self->dpi;
            SetFocus(hwnd);
            int id = self->HitTest(x, y);
            if (id) {
                self->pressed = id;
                self->OnClick(id, x, y);
            } else {
                int row = self->RowAt(x, y);
                if (row >= 0) { self->selChange = row; InvalidateRect(hwnd, nullptr, FALSE); }
                if (self->driveOpen) { self->driveOpen = false; InvalidateRect(hwnd, nullptr, FALSE); }
                if (self->expOpen) { self->expOpen = false; InvalidateRect(hwnd, nullptr, FALSE); }
                if (self->ctxOpen) { self->ctxOpen = false; InvalidateRect(hwnd, nullptr, FALSE); }
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            self->pressed = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_RBUTTONDOWN: {
            float x = (float)GET_X_LPARAM(lp) / self->dpi, y = (float)GET_Y_LPARAM(lp) / self->dpi;
            int row = self->RowAt(x, y);
            if (row >= 0) {
                self->selChange = row;
                POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
                ClientToScreen(hwnd, &pt);
                self->ctxPt = pt;
                self->ctxOpen = true;
                self->driveOpen = self->expOpen = false;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_CHAR: self->OnChar((wchar_t)wp); return 0;
        case WM_KEYDOWN: self->OnKey(wp); return 0;
        case WM_TIMER: {
            if (wp == 1) {
                if (self->busy) InvalidateRect(hwnd, nullptr, FALSE);
                else KillTimer(hwnd, 1);
            } else if (wp == 2) {
                self->caretOn = !self->caretOn;
                if (self->searchFocus) InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_APP_JOB:
            self->OnJobDone();
            return 0;
        case WM_CLOSE:
            if (self->busy) {
                if (MessageBoxW(hwnd, L"A scan is running. Cancel it and exit?", L"SnapDiff",
                    MB_ICONQUESTION | MB_YESNO) != IDYES) return 0;
                if (self->prog) self->prog->cancel = true;
                if (self->worker.joinable()) self->worker.join();
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    int Run() {
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (worker.joinable()) worker.join();
        if (br) br->Release();
        if (rt) rt->Release();
        if (d2d) d2d->Release();
        if (dwf) dwf->Release();
        return 0;
    }
};

int RunApp(HINSTANCE hInst) {
    App* app = new App();
    if (!app->Create(hInst)) return 1;
    app->ReloadSnapshots();
    InvalidateRect(app->hwnd, nullptr, FALSE);
    int rc = app->Run();
    delete app;
    return rc;
}
