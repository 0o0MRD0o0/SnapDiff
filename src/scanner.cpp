// Multi-threaded disk + registry enumeration
#include "core.h"
#include <sddl.h>
#include <unordered_set>

#pragma comment(lib, "advapi32.lib")

// ---------------------------------------------------------------- excludes
struct ExcludeSet {
    std::vector<std::wstring> pats;
    bool Match(const std::wstring& lowerPath) const {
        for (const auto& p : pats) if (lowerPath.find(p) != std::wstring::npos) return true;
        return false;
    }
};

static ExcludeSet BuildExcludes(const ScanConfig& cfg) {
    ExcludeSet x;
    if (cfg.skipTemp) {
        x.pats.insert(x.pats.end(), {
            L"\\windows\\temp\\", L"\\windows\\prefetch\\", L"\\windows\\softwaredistribution\\download\\",
            L"\\windows\\winsxs\\temp\\", L"\\appdata\\local\\temp\\", L"\\appdata\\local\\microsoft\\windows\\inetcache\\",
            L"\\tempstate\\", L"\\windows\\systemtemp\\", L"\\windows\\installer\\$patchcache$\\"
        });
    }
    if (cfg.skipSystemNoise) {
        x.pats.insert(x.pats.end(), {
            L"\\pagefile.sys", L"\\hiberfil.sys", L"\\swapfile.sys", L"\\memory.dmp", L"\\dumpstack.log",
            L"\\windows\\minidump\\", L"\\windows\\livekernelreports\\", L"\\windows\\logs\\",
            L"\\windows\\system32\\logfiles\\", L"\\windows\\serviceprofiles\\", L"\\windows\\softwaredistribution\\postrebooteventcache\\",
            L"\\programdata\\microsoft\\windows defender\\scans\\", L"\\programdata\\microsoft\\windows\\wer\\",
            L"\\appdata\\local\\crashdumps\\", L"\\windows\\inf\\setupapi.dev.log", L"\\windows\\setupact.log",
            L"\\windows\\setuperr.log", L"\\windows\\debug\\", L"\\windows\\panther\\"
        });
    }
    if (cfg.skipRecycle) {
        x.pats.insert(x.pats.end(), {
            L"\\$recycle.bin\\", L"\\system volume information\\", L"\\recovery\\", L"\\$windows.~bt\\", L"\\$windows.~ws\\"
        });
    }
    if (cfg.skipBrowserCache) {
        x.pats.insert(x.pats.end(), {
            L"\\cache\\", L"\\code cache\\", L"\\gpucache\\", L"\\cache2\\", L"\\cachestorage\\",
            L"\\service worker\\", L"\\dcode cache\\", L"\\grshader\\", L"\\shadercache\\",
            L"\\dawncache\\", L"\\graphitedawncache\\", L"\\component crx cache\\", L"\\extensions crx cache\\"
        });
    }
    return x;
}

static const wchar_t* kRegNoise[] = {
    // dynamically loaded/unloaded by the kernel: presence flips between scans
    L"hklm\\drivers",
    L"software\\microsoft\\windows\\currentversion\\explorer\\userassist",
    L"\\software\\microsoft\\windows\\currentversion\\explorer\\typedpaths",
    L"\\software\\microsoft\\windows\\currentversion\\explorer\\runmru",
    L"\\software\\microsoft\\windows\\currentversion\\explorer\\recentdocs",
    L"\\software\\microsoft\\windows nt\\currentversion\\networklist",
    L"\\software\\microsoft\\windows\\currentversion\\winevt",
    L"\\system\\currentcontrolset\\control\\session manager\\memory management\\prefetchparameters",
    L"\\software\\microsoft\\windows\\currentversion\\search\\",
    L"\\software\\microsoft\\windows\\currentversion\\cloudstore",
    L"\\software\\microsoft\\windows\\currentversion\\applets\\regedit",
    L"\\system\\currentcontrolset\\control\\usbflags",
    L"\\system\\currentcontrolset\\services\\cldflt\\",
    L"\\system\\currentcontrolset\\services\\bindflt\\",
};

// ---------------------------------------------------------------- job queue
struct DirQueue {
    std::deque<std::wstring> q;
    std::mutex m;
    std::condition_variable cv;
    int active = 0;
    bool done = false;

    void Push(std::wstring p) {
        { std::lock_guard<std::mutex> l(m); q.push_back(std::move(p)); }
        cv.notify_one();
    }
    bool Pop(std::wstring& out) {
        std::unique_lock<std::mutex> lk(m);
        cv.wait(lk, [&] { return done || !q.empty(); });
        if (q.empty()) return false;
        out = std::move(q.front()); q.pop_front();
        ++active;
        return true;
    }
    void Release() {
        std::lock_guard<std::mutex> lk(m);
        --active;
        if (active == 0 && q.empty()) { done = true; cv.notify_all(); }
    }
};

// ---------------------------------------------------------------- disk
struct DiskLocal {
    std::vector<char> arena;
    std::vector<DiskEntry> entries;
    void Add(const std::wstring& path, uint64_t size, uint64_t mtime, uint32_t attrs) {
        std::string u = W2U8(path);
        uint32_t off = (uint32_t)arena.size();
        arena.insert(arena.end(), u.begin(), u.end());
        arena.push_back(0);
        DiskEntry e; e.path = off; e.attrs = attrs; e.size = size; e.mtime = mtime;
        entries.push_back(e);
    }
    void Flush(Snapshot& snap, std::mutex& mtx) {
        if (entries.empty()) return;
        std::lock_guard<std::mutex> lk(mtx);
        uint32_t base = (uint32_t)snap.diskArena.buf.size();
        snap.diskArena.buf.insert(snap.diskArena.buf.end(), arena.begin(), arena.end());
        for (auto& e : entries) { e.path += base; snap.disk.push_back(e); }
        arena.clear(); entries.clear();
    }
};

static void DiskWorker(DirQueue& jq, const ExcludeSet& ex, ScanProgress& prog,
    Snapshot& snap, std::mutex& snapMx, std::atomic<uint64_t>& dirsLeft) {
    DiskLocal lb;
    lb.arena.reserve(1 << 20);
    lb.entries.reserve(8192);
    std::wstring dir;
    std::wstring lower;

    while (jq.Pop(dir)) {
        if (prog.cancel) { jq.Release(); break; }
        while (prog.paused && !prog.cancel) Sleep(40);
        if (prog.cancel) { jq.Release(); break; }

        prog.SetPath(dir);

        std::wstring pattern = L"\\\\?\\" + dir + L"\\*";
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
            FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) {
            DWORD err = GetLastError();
            if (err == ERROR_ACCESS_DENIED || err == ERROR_SHARING_VIOLATION) prog.denied++;
            else prog.skipped++;
            jq.Release();
            continue;
        }

        int guard = 0;
        do {
            if ((++guard & 0xFF) == 0) {
                if (prog.cancel) break;
                while (prog.paused && !prog.cancel) Sleep(40);
            }
            const wchar_t* nm = fd.cFileName;
            if (nm[0] == L'.' && (nm[1] == 0 || (nm[1] == L'.' && nm[2] == 0))) continue;

            uint32_t attrs = fd.dwFileAttributes;
            std::wstring full = dir;
            full += L'\\';
            full += nm;

            if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) { prog.skipped++; continue; }

            // exclusion applies to the whole subtree, not just files
            lower.resize(full.size());
            for (size_t i = 0; i < full.size(); ++i) {
                wchar_t ch = full[i];
                lower[i] = (ch >= L'A' && ch <= L'Z') ? (wchar_t)(ch + 32) : ch;
            }
            if (ex.Match(lower)) { prog.skipped++; continue; }

            bool isDir = (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
            uint64_t mtime = ((uint64_t)fd.ftLastWriteTime.dwHighDateTime << 32) | fd.ftLastWriteTime.dwLowDateTime;
            if (isDir) {
                lb.Add(full, 0, mtime, attrs);
                prog.dirs++;
                dirsLeft++;
                jq.Push(full);
            } else {
                uint64_t size = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                lb.Add(full, size, mtime, attrs);
                prog.files++;
                prog.bytes += size;
            }
            if (lb.entries.size() >= 8192) lb.Flush(snap, snapMx);
        } while (FindNextFileW(h, &fd));

        FindClose(h);
        jq.Release();
        dirsLeft--;
    }
    lb.Flush(snap, snapMx);
}

void ScanDisk(const ScanConfig& cfg, ScanProgress& prog, Snapshot& out, bool& cancelled) {
    prog.phase = 1;
    prog.startTick = GetTickCount64();
    ExcludeSet ex = BuildExcludes(cfg);

    // estimate total bytes for progress
    uint64_t total = 0;
    for (const auto& r : cfg.roots) {
        std::wstring root = r;
        if (root.size() == 2 && root[1] == L':') root += L'\\';
        ULARGE_INTEGER freeB{}, totalB{}, totalFreeB{};
        if (GetDiskFreeSpaceExW(root.c_str(), &freeB, &totalB, &totalFreeB))
            total += (totalB.QuadPart - totalFreeB.QuadPart);
    }
    prog.totalBytes = total ? total : 1;

    unsigned nt = cfg.threads ? cfg.threads : (std::min)(16u, (std::max)(4u, std::thread::hardware_concurrency()));
    size_t est = 1u << 20;
    out.disk.reserve(est);
    out.diskArena.buf.reserve(est * 48);

    DirQueue jq;
    std::mutex snapMx;
    std::atomic<uint64_t> dirsLeft{ 0 };
    for (const auto& r : cfg.roots) jq.Push(r);

    std::vector<std::thread> th;
    for (unsigned i = 0; i < nt; ++i)
        th.emplace_back(DiskWorker, std::ref(jq), std::cref(ex), std::ref(prog), std::ref(out),
            std::ref(snapMx), std::ref(dirsLeft));
    for (auto& t : th) t.join();

    cancelled = prog.cancel.load();
    prog.endTick = GetTickCount64();
}

// ---------------------------------------------------------------- registry
static const struct { const wchar_t* name; HKEY key; } kHives[] = {
    { L"HKLM", HKEY_LOCAL_MACHINE },
    { L"HKCU", HKEY_CURRENT_USER },
    { L"HKCR", HKEY_CLASSES_ROOT },
    { L"HKU",  HKEY_USERS },
    { L"HKCC", HKEY_CURRENT_CONFIG },
};

static bool OpenRegPath(const std::wstring& p, HKEY& out) {
    for (const auto& h : kHives) {
        size_t n = wcslen(h.name);
        if (p.size() >= n && p.compare(0, n, h.name) == 0 && (p.size() == n || p[n] == L'\\')) {
            std::wstring sub = (p.size() > n) ? p.substr(n + 1) : std::wstring();
            LONG r = RegOpenKeyExW(h.key, sub.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &out);
            return r == ERROR_SUCCESS;
        }
    }
    return false;
}

static std::string MakePreview(DWORD type, const std::vector<uint8_t>& data, DWORD cb) {
    std::wstring w;
    switch (type) {
    case REG_SZ:
    case REG_EXPAND_SZ: {
        size_t chars = cb / sizeof(wchar_t);
        const wchar_t* p = (const wchar_t*)data.data();
        while (chars && p[chars - 1] == 0) --chars;
        if (chars > 160) chars = 160;
        w.assign(p, chars);
        break;
    }
    case REG_MULTI_SZ: {
        size_t chars = cb / sizeof(wchar_t);
        const wchar_t* p = (const wchar_t*)data.data();
        for (size_t i = 0; i < chars && i < 160; ++i) {
            wchar_t c = p[i];
            if (c == 0) {
                if (i + 1 < chars && p[i + 1] == 0) break;
                w += L" | ";
            } else w += c;
        }
        break;
    }
    case REG_DWORD: {
        DWORD v = 0; if (cb >= 4) memcpy(&v, data.data(), 4);
        wchar_t b[64]; swprintf(b, 64, L"0x%08X (%lu)", v, v); w = b;
        break;
    }
    case REG_QWORD: {
        uint64_t v = 0; if (cb >= 8) memcpy(&v, data.data(), 8);
        wchar_t b[64]; swprintf(b, 64, L"0x%016llX", (unsigned long long)v); w = b;
        break;
    }
    default: {
        size_t n = (std::min)((size_t)cb, (size_t)48);
        wchar_t b[8];
        for (size_t i = 0; i < n; ++i) {
            swprintf(b, 8, L"%02X ", data[i]);
            w += b;
        }
        if (cb > n) w += L"\u2026";
        break;
    }
    }
    return W2U8(w);
}

struct RegLocal {
    std::vector<char> arena;
    std::vector<char> data;
    std::vector<RegKeyE> keys;
    std::vector<RegValE> vals;

    void AddKey(const std::wstring& p) {
        std::string u = W2U8(p);
        RegKeyE k; k.path = (uint32_t)arena.size();
        arena.insert(arena.end(), u.begin(), u.end()); arena.push_back(0);
        keys.push_back(k);
    }
    void AddVal(const std::wstring& key, const std::wstring& name, DWORD type, DWORD cb, uint64_t hash,
        const std::string& prev) {
        std::string ku = W2U8(key);
        std::string nu = W2U8(name);
        RegValE v{};
        v.key = (uint32_t)arena.size();
        arena.insert(arena.end(), ku.begin(), ku.end()); arena.push_back(0);
        v.name = (uint32_t)arena.size();
        arena.insert(arena.end(), nu.begin(), nu.end()); arena.push_back(0);
        v.type = type; v.dataSize = cb; v.hash = hash;
        v.prev = (uint32_t)data.size();
        v.prevLen = (uint32_t)prev.size();
        data.insert(data.end(), prev.begin(), prev.end()); data.push_back(0);
        vals.push_back(v);
    }
    void Flush(Snapshot& s, std::mutex& mtx) {
        if (keys.empty() && vals.empty()) return;
        std::lock_guard<std::mutex> lk(mtx);
        uint32_t kb = (uint32_t)s.regArena.buf.size();
        s.regArena.buf.insert(s.regArena.buf.end(), arena.begin(), arena.end());
        uint32_t db = (uint32_t)s.regData.buf.size();
        s.regData.buf.insert(s.regData.buf.end(), data.begin(), data.end());
        for (auto& k : keys) { k.path += kb; s.regKeys.push_back(k); }
        for (auto& v : vals) { v.key += kb; v.name += kb; v.prev += db; s.regVals.push_back(v); }
        keys.clear(); vals.clear(); arena.clear(); data.clear();
    }
};

// HKCU is the same store as HKU\<current-user-SID>; scanning both duplicates every
// change, so the current user's branch is skipped under HKU.
static std::wstring CurrentUserHkuPrefix() {
    std::wstring out;
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return out;
    DWORD sz = 0;
    GetTokenInformation(tok, TokenUser, nullptr, 0, &sz);
    if (sz) {
        std::vector<uint8_t> buf(sz);
        if (GetTokenInformation(tok, TokenUser, buf.data(), sz, &sz)) {
            PSID sid = ((TOKEN_USER*)buf.data())->User.Sid;
            LPWSTR s = nullptr;
            if (ConvertSidToStringSidW(sid, &s)) { out = L"hku\\" + LowerW(s); LocalFree(s); }
        }
    }
    CloseHandle(tok);
    return out;
}

static bool RegNoise(const std::wstring& lower) {
    for (const wchar_t* p : kRegNoise)
        if (lower.find(p) != std::wstring::npos) return true;
    return false;
}

static void RegWorker(DirQueue& jq, ScanProgress& prog, Snapshot& snap, std::mutex& snapMx,
    bool skipNoise, const std::wstring& selfPrefix, std::atomic<uint64_t>& keysLeft) {
    RegLocal lb;
    lb.arena.reserve(1 << 20);
    lb.data.reserve(1 << 18);
    lb.keys.reserve(4096);
    lb.vals.reserve(8192);
    std::wstring keyPath;
    std::vector<wchar_t> nameBuf(16384);
    std::vector<wchar_t> subBuf(2048);

    while (jq.Pop(keyPath)) {
        if (prog.cancel) { jq.Release(); break; }
        while (prog.paused && !prog.cancel) Sleep(40);
        if (prog.cancel) { jq.Release(); break; }

        std::wstring lower = LowerW(keyPath);
        bool isSelfHive = !selfPrefix.empty() && lower.compare(0, selfPrefix.size(), selfPrefix) == 0 &&
            (lower.size() == selfPrefix.size() || lower[selfPrefix.size()] == L'\\');
        if (isSelfHive || (skipNoise && RegNoise(lower))) {
            prog.skipped++;
            jq.Release(); keysLeft--;
            continue;
        }

        HKEY hk = nullptr;
        if (!OpenRegPath(keyPath, hk)) {
            if (keyPath == L"HKLM\\DRIVERS") prog.driversOpenFail++;
            prog.regDenied++;
            jq.Release(); keysLeft--;
            continue;
        }

        lb.AddKey(keyPath);
        prog.regKeys++;

        // subkeys
        DWORD subCount = 0;
        for (DWORD i = 0;; ++i) {
            DWORD len = (DWORD)subBuf.size();
            LONG r = RegEnumKeyExW(hk, i, subBuf.data(), &len, nullptr, nullptr, nullptr, nullptr);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r != ERROR_SUCCESS) { prog.enumErr++; break; }
            ++subCount;
            std::wstring child = keyPath + L"\\" + subBuf.data();
            if (child == L"HKLM\\DRIVERS") prog.driversListed = 1;
            jq.Push(child);
            keysLeft++;
        }
        if (keyPath == L"HKLM") prog.hklmChildren = subCount;

        // values
        DWORD idx = 0;
        for (;; ++idx) {
            DWORD len = (DWORD)nameBuf.size();
            DWORD type = 0, cb = 0;
            LONG r = RegEnumValueW(hk, idx, nameBuf.data(), &len, nullptr, &type, nullptr, &cb);
            if (r == ERROR_NO_MORE_ITEMS) break;
            if (r != ERROR_SUCCESS) break;
            std::wstring vname(nameBuf.data(), len);

            uint64_t hash = 0;
            std::string preview;
            if (cb > 0 && cb <= (32u << 20)) {
                std::vector<uint8_t> data(cb);
                DWORD cb2 = cb;
                if (RegQueryValueExW(hk, vname.c_str(), nullptr, &type, data.data(), &cb2) == ERROR_SUCCESS) {
                    hash = Fnv1a64(data.data(), cb2);
                    preview = MakePreview(type, data, cb2);
                }
            } else if (cb == 0) {
                hash = Fnv1a64("", 0);
            } else {
                preview = "<value too large to hash>";
            }
            lb.AddVal(keyPath, vname, type, cb, hash, preview);
            prog.regVals++;
            if (lb.vals.size() >= 4096) lb.Flush(snap, snapMx);
        }

        RegCloseKey(hk);
        jq.Release();
        keysLeft--;
    }
    lb.Flush(snap, snapMx);
}

void ScanRegistry(const ScanConfig& cfg, ScanProgress& prog, Snapshot& out, bool& cancelled) {
    prog.phase = 2;
    DirQueue jq;
    for (const auto& h : kHives) jq.Push(h.name);

    std::mutex snapMx;
    std::atomic<uint64_t> keysLeft{ 0 };
    std::wstring selfPrefix = CurrentUserHkuPrefix();
    unsigned nt = (std::min)(8u, (std::max)(2u, std::thread::hardware_concurrency() / 2));
    std::vector<std::thread> th;
    for (unsigned i = 0; i < nt; ++i)
        th.emplace_back(RegWorker, std::ref(jq), std::ref(prog), std::ref(out), std::ref(snapMx),
            cfg.skipVolatileReg, std::cref(selfPrefix), std::ref(keysLeft));
    for (auto& t : th) t.join();
    cancelled = prog.cancel.load();
}

// ---------------------------------------------------------------- sort
void FinalizeSnapshot(Snapshot& s) {
    std::sort(s.disk.begin(), s.disk.end(), [&](const DiskEntry& a, const DiskEntry& b) {
        return CmpPath(s.diskArena.at(a.path), s.diskArena.at(b.path)) < 0;
        });
    std::sort(s.regKeys.begin(), s.regKeys.end(), [&](const RegKeyE& a, const RegKeyE& b) {
        return CmpPath(s.regArena.at(a.path), s.regArena.at(b.path)) < 0;
        });
    std::sort(s.regVals.begin(), s.regVals.end(), [&](const RegValE& a, const RegValE& b) {
        int c = CmpPath(s.regArena.at(a.key), s.regArena.at(b.key));
        if (c != 0) return c < 0;
        return CmpPath(s.regArena.at(a.name), s.regArena.at(b.name)) < 0;
        });
}
