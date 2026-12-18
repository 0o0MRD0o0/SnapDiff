// SnapDiff — core types & helpers (C++17, Win32)
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <thread>
#include <condition_variable>
#include <deque>
#include <algorithm>
#include <memory>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <unordered_map>
#include <functional>

// ------------------------------------------------------------------ strings
inline std::string W2U8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
inline std::wstring U82W(const char* s) {
    if (!s || !*s) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (n <= 0) return {};
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    w.resize((size_t)n - 1);
    return w;
}
inline std::wstring LowerW(std::wstring s) {
    for (auto& c : s) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + 32);
    return s;
}
inline bool ContainsIC(const std::wstring& lowerHay, const std::wstring& lowerNeedle) {
    return lowerHay.find(lowerNeedle) != std::wstring::npos;
}
inline std::wstring FmtSize(uint64_t b) {
    wchar_t buf[64];
    if (b < 1024) swprintf(buf, 64, L"%llu B", (unsigned long long)b);
    else {
        const wchar_t* u[] = { L"KB", L"MB", L"GB", L"TB", L"PB" };
        double v = (double)b; int i = -1;
        do { v /= 1024.0; ++i; } while (v >= 1024.0 && i < 4);
        swprintf(buf, 64, L"%.1f %s", v, u[i]);
    }
    return buf;
}
inline std::wstring FmtCount(uint64_t n) {
    std::wstring s = std::to_wstring(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, L",");
    return s;
}
inline std::wstring FmtTime(uint64_t ft) {
    if (!ft) return L"\u2014";
    FILETIME f; f.dwLowDateTime = (DWORD)ft; f.dwHighDateTime = (DWORD)(ft >> 32);
    SYSTEMTIME utc, loc;
    if (!FileTimeToSystemTime(&f, &utc)) return L"\u2014";
    if (!SystemTimeToTzSpecificLocalTime(nullptr, &utc, &loc)) loc = utc;
    wchar_t b[64];
    swprintf(b, 64, L"%04d-%02d-%02d %02d:%02d:%02d", loc.wYear, loc.wMonth, loc.wDay, loc.wHour, loc.wMinute, loc.wSecond);
    return b;
}
inline uint64_t NowFileTime() {
    FILETIME f; GetSystemTimeAsFileTime(&f);
    return ((uint64_t)f.dwHighDateTime << 32) | f.dwLowDateTime;
}
inline uint64_t Fnv1a64(const void* d, size_t n) {
    const uint8_t* p = (const uint8_t*)d;
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 1099511628211ULL; }
    return h;
}
inline std::wstring SnapshotDir() {
    wchar_t* p = nullptr; std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) { r = p; CoTaskMemFree(p); }
    else { wchar_t t[MAX_PATH]; GetTempPathW(MAX_PATH, t); r = t; }
    r += L"\\SnapDiff\\snapshots";
    return r;
}
inline std::wstring AppDataDir() {
    wchar_t* p = nullptr; std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p))) { r = p; CoTaskMemFree(p); }
    r += L"\\SnapDiff";
    return r;
}
inline bool EnsureDir(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD a = GetFileAttributesW(path.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) return true;
    size_t pos = path.find_last_of(L'\\');
    if (pos != std::wstring::npos && pos > 0) {
        if (!EnsureDir(path.substr(0, pos))) return false;
    }
    return CreateDirectoryW(path.c_str(), nullptr) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
}

// ------------------------------------------------------------------ varint
inline void PutVarint(std::vector<uint8_t>& o, uint64_t v) {
    while (v >= 0x80) { o.push_back((uint8_t)(v | 0x80)); v >>= 7; }
    o.push_back((uint8_t)v);
}
inline uint64_t GetVarint(const uint8_t*& p, const uint8_t* e) {
    uint64_t v = 0; int sh = 0;
    while (p < e) {
        uint8_t b = *p++;
        v |= (uint64_t)(b & 0x7F) << sh;
        if (!(b & 0x80)) break;
        sh += 7;
    }
    return v;
}
inline void PutBytes(std::vector<uint8_t>& o, const void* d, size_t n) {
    const uint8_t* p = (const uint8_t*)d;
    o.insert(o.end(), p, p + n);
}
inline void PutStr(std::vector<uint8_t>& o, const char* s) {
    size_t n = strlen(s);
    PutVarint(o, n);
    PutBytes(o, s, n);
}

// Deterministic case-folded byte ordering used by both scanner and diff.
inline int CmpPath(const char* a, const char* b) {
    const unsigned char* p = (const unsigned char*)a;
    const unsigned char* q = (const unsigned char*)b;
    for (;;) {
        unsigned ca = *p, cb = *q;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return ca < cb ? -1 : 1;
        if (!ca) return 0;
        ++p; ++q;
    }
}

// ------------------------------------------------------------------ arena
struct Arena {
    std::vector<char> buf;
    Arena() { buf.push_back(0); }
    uint32_t add(const char* s, size_t n) {
        uint32_t o = (uint32_t)buf.size();
        buf.insert(buf.end(), s, s + n);
        buf.push_back(0);
        return o;
    }
    const char* at(uint32_t o) const { return buf.data() + o; }
    size_t size() const { return buf.size(); }
};

// ------------------------------------------------------------------ model
struct DiskEntry {
    uint32_t path;   // arena offset (utf-8, NUL terminated)
    uint32_t attrs;
    uint64_t size;
    uint64_t mtime;  // FILETIME
};
struct RegKeyE {
    uint32_t path;   // arena offset (utf-8)
};
struct RegValE {
    uint32_t key;    // arena offset
    uint32_t name;   // arena offset ("" = default value)
    uint32_t type;   // REG_*
    uint32_t dataSize; // real byte size of value data
    uint64_t hash;   // FNV-1a of full data
    uint32_t prev;   // offset into regData arena (utf-8 preview text)
    uint32_t prevLen;
};

struct Snapshot {
    std::wstring label;
    uint64_t created = 0;
    uint64_t durationMs = 0;
    uint64_t skipped = 0;
    uint64_t denied = 0;
    uint32_t osBuild = 0;
    uint32_t flags = 0;
    std::wstring machine;
    std::vector<std::wstring> roots;

    Arena diskArena;
    std::vector<DiskEntry> disk;
    Arena regArena;
    Arena regData;
    std::vector<RegKeyE> regKeys;
    std::vector<RegValE> regVals;

    const char* diskPath(const DiskEntry& e) const { return diskArena.at(e.path); }
    const char* regKeyPath(const RegKeyE& e) const { return regArena.at(e.path); }
    const char* regValKey(const RegValE& e) const { return regArena.at(e.key); }
    const char* regValName(const RegValE& e) const { return regArena.at(e.name); }
    const char* regValPrev(const RegValE& e) const { return regData.at(e.prev); }
};

struct SnapshotInfo {
    std::wstring file;
    std::wstring label;
    std::wstring machine;
    uint64_t created = 0, durationMs = 0, skipped = 0, denied = 0;
    uint32_t osBuild = 0, flags = 0;
    uint64_t diskCount = 0, regKeyCount = 0, regValCount = 0;
    uint64_t fileBytes = 0;
};

// ------------------------------------------------------------------ diff model
enum : uint8_t { CH_ADDED = 0, CH_MODIFIED = 1, CH_DELETED = 2 };
enum : uint8_t { DOM_DISK = 0, DOM_REG = 1 };
enum : uint8_t { SUB_FILE = 0, SUB_DIR = 1, SUB_KEY = 2, SUB_VALUE = 3 };

struct Change {
    uint8_t domain = 0, type = 0, sub = 0;
    std::wstring path;      // full path (disk) or key path (registry)
    std::wstring name;      // registry value name ("" = default)
    uint64_t oldSize = 0, newSize = 0;
    uint64_t oldTime = 0, newTime = 0;
    uint32_t oldType = 0, newType = 0;
    uint32_t oldDataSize = 0, newDataSize = 0;
    std::wstring oldData, newData;
};

struct DiffResult {
    std::vector<Change> changes;
    uint64_t total = 0;
    bool truncated = false;
    uint32_t diskAdded = 0, diskModified = 0, diskDeleted = 0;
    uint32_t regAdded = 0, regModified = 0, regDeleted = 0;
    uint64_t bytesAdded = 0, bytesRemoved = 0;
};

// ------------------------------------------------------------------ scanner
struct ScanConfig {
    std::vector<std::wstring> roots;     // e.g. L"C:\"
    bool scanRegistry = true;
    bool skipTemp = true;
    bool skipSystemNoise = true;
    bool skipRecycle = true;
    bool skipBrowserCache = true;
    bool skipVolatileReg = true;
    unsigned threads = 0;
};

struct ScanProgress {
    std::atomic<uint64_t> files{ 0 }, dirs{ 0 }, bytes{ 0 }, skipped{ 0 }, denied{ 0 };
    std::atomic<uint64_t> regKeys{ 0 }, regVals{ 0 }, regDenied{ 0 };
    std::atomic<uint64_t> totalBytes{ 0 };
    std::atomic<int> phase{ 0 };       // 0 idle, 1 disk, 2 registry, 3 saving, 4 done
    std::atomic<bool> cancel{ false }, paused{ false };
    std::atomic<uint64_t> hklmChildren{ 0 }, driversListed{ 0 }, driversOpenFail{ 0 }, enumErr{ 0 };
    std::atomic<uint64_t> startTick{ 0 }, endTick{ 0 };
    mutable std::mutex pathMx;
    std::wstring currentPath;
    void SetPath(const std::wstring& p) { std::lock_guard<std::mutex> l(pathMx); currentPath = p; }
    std::wstring GetPath() const { std::lock_guard<std::mutex> l(pathMx); return currentPath; }
    void Reset() {
        files = dirs = bytes = skipped = denied = 0; regKeys = regVals = regDenied = 0;
        totalBytes = 0; phase = 0; cancel = false; paused = false; startTick = endTick = 0;
        std::lock_guard<std::mutex> l(pathMx); currentPath.clear();
    }
};

// ------------------------------------------------------------------ functions
bool SaveSnapshot(const Snapshot& s, const std::wstring& filePath);
bool LoadSnapshot(const std::wstring& filePath, Snapshot& s);
bool LoadSnapshotInfo(const std::wstring& filePath, SnapshotInfo& info);
void ScanDisk(const ScanConfig& cfg, ScanProgress& prog, Snapshot& out, bool& cancelled);
void ScanRegistry(const ScanConfig& cfg, ScanProgress& prog, Snapshot& out, bool& cancelled);
void FinalizeSnapshot(Snapshot& s);
void ComputeDiff(const Snapshot& a, const Snapshot& b, DiffResult& out);

bool ExportJSON(const DiffResult& d, const SnapshotInfo& a, const SnapshotInfo& b, const std::wstring& path);
bool ExportCSV(const DiffResult& d, const std::wstring& path);
bool ExportTXT(const DiffResult& d, const SnapshotInfo& a, const SnapshotInfo& b, const std::wstring& path);
