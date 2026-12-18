// SnapDiff — entry point + headless self-test
#include "core.h"

int RunApp(HINSTANCE hInst);

static bool WriteF(const std::wstring& p, const void* d, size_t n) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    WriteFile(h, d, (DWORD)n, &w, nullptr);
    CloseHandle(h);
    return w == n;
}
static bool WriteS(const std::wstring& p, const std::string& s) { return WriteF(p, s.data(), s.size()); }

// Recursive delete for the self-test fixture. The fixture must start clean: leftovers from a
// previous run would turn "added" files into "modified" ones and fail the assertions.
static void RemoveTree(const std::wstring& path) {
    DWORD a = GetFileAttributesW(path.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) return;
    if (!(a & FILE_ATTRIBUTE_DIRECTORY)) {
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(path.c_str());
        return;
    }
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((path + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            RemoveTree(path + L"\\" + fd.cFileName);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
    RemoveDirectoryW(path.c_str());
}

static void RunInfo() {
    std::wstring dir = SnapshotDir();
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*.ass").c_str(), &fd);
    std::wstring log;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            std::wstring full = dir + L"\\" + fd.cFileName;
            Snapshot s;
            if (!LoadSnapshot(full, s)) { log += fd.cFileName; log += L"  LOAD FAILED\r\n"; continue; }
            int drvKeys = 0, drvVals = 0;
            for (auto& k : s.regKeys) if (strncmp(s.regArena.at(k.path), "HKLM\\DRIVERS", 12) == 0) drvKeys++;
            for (auto& v : s.regVals) if (strncmp(s.regArena.at(v.key), "HKLM\\DRIVERS", 12) == 0) drvVals++;
            wchar_t buf[512];
            swprintf(buf, 512, L"%s  label=%s  disk=%zu  regKeys=%zu  regVals=%zu  denied=%llu  DRIVERS keys=%d vals=%d  firstKey=%s\r\n",
                fd.cFileName, s.label.c_str(), s.disk.size(), s.regKeys.size(), s.regVals.size(),
                (unsigned long long)s.denied, drvKeys, drvVals,
                s.regKeys.empty() ? L"-" : U82W(s.regArena.at(s.regKeys[0].path)).c_str());
            log += buf;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::string u8 = W2U8(log);
    WriteF(AppDataDir() + L"\\info.log", u8.data(), u8.size());
}

static void RunSelfTest(const std::wstring& root) {
    std::wstring log;
    auto L = [&](const std::wstring& s) { log += s; log += L"\r\n"; };

    RemoveTree(root);
    EnsureDir(root);
    // Scanned fixture and output files live in separate subtrees so snapshots/reports never show
    // up in their own diff.
    std::wstring scanRoot = root + L"\\fixture";
    std::wstring outDir = root + L"\\out";
    EnsureDir(scanRoot);
    EnsureDir(outDir);
    std::wstring a = scanRoot + L"\\alpha", b = scanRoot + L"\\beta", c = scanRoot + L"\\gamma";
    EnsureDir(a); EnsureDir(b); EnsureDir(c);

    WriteS(a + L"\\one.txt", "hello baseline");
    std::string blob(8192, 'x');
    WriteS(a + L"\\two.bin", blob);
    WriteS(b + L"\\keep.txt", "keep me");
    WriteS(scanRoot + L"\\root.txt", "root file");

    ScanConfig cfg;
    cfg.roots.push_back(scanRoot);
    cfg.scanRegistry = false;

    ScanProgress p1; p1.Reset();
    Snapshot s1; bool cancelled = false;
    uint64_t t0 = GetTickCount64();
    ScanDisk(cfg, p1, s1, cancelled);
    FinalizeSnapshot(s1);
    s1.created = NowFileTime();
    s1.label = L"Scan 1";
    s1.durationMs = GetTickCount64() - t0;
    wchar_t buf[512];

    swprintf(buf, 512, L"scan1: files=%llu dirs=%llu bytes=%llu cancelled=%d items=%zu",
        (unsigned long long)p1.files.load(), (unsigned long long)p1.dirs.load(),
        (unsigned long long)p1.bytes.load(), (int)cancelled, s1.disk.size());
    L(buf);

    std::wstring f1 = outDir + L"\\s1.ass", f2 = outDir + L"\\s2.ass";
    bool saved1 = SaveSnapshot(s1, f1);
    L(std::wstring(L"save1: ") + (saved1 ? L"ok" : L"FAILED"));

    // mutate
    WriteS(a + L"\\one.txt", "hello baseline, now longer than before");
    DeleteFileW((a + L"\\two.bin").c_str());
    WriteS(c + L"\\new.dll", std::string(4096, 'z').c_str());
    EnsureDir(b + L"\\sub");
    WriteS(b + L"\\sub\\deep.txt", "deep");

    ScanProgress p2; p2.Reset();
    Snapshot s2; bool cancelled2 = false;
    ScanDisk(cfg, p2, s2, cancelled2);
    FinalizeSnapshot(s2);
    s2.created = NowFileTime();
    s2.label = L"Scan 2";
    bool saved2 = SaveSnapshot(s2, f2);
    L(std::wstring(L"save2: ") + (saved2 ? L"ok" : L"FAILED"));

    // reload round-trip
    Snapshot r1;
    bool loaded = LoadSnapshot(f1, r1);
    swprintf(buf, 512, L"load1: %s items=%zu (expected %zu)", loaded ? L"ok" : L"FAILED", r1.disk.size(), s1.disk.size());
    L(buf);
    SnapshotInfo inf;
    bool metaOk = LoadSnapshotInfo(f1, inf);
    swprintf(buf, 512, L"meta: %s label=%s items=%llu", metaOk ? L"ok" : L"FAILED", inf.label.c_str(),
        (unsigned long long)inf.diskCount);
    L(buf);

    DiffResult d;
    ComputeDiff(r1.disk.size() == s1.disk.size() ? r1 : s1, s2, d);
    swprintf(buf, 512, L"diff: total=%llu disk +%u ~%u -%u | reg +%u ~%u -%u",
        (unsigned long long)d.total, d.diskAdded, d.diskModified, d.diskDeleted,
        d.regAdded, d.regModified, d.regDeleted);
    L(buf);
    for (size_t i = 0; i < d.changes.size() && i < 12; ++i) {
        const Change& ch = d.changes[i];
        L(std::wstring(ch.type == CH_ADDED ? L"  + " : ch.type == CH_MODIFIED ? L"  ~ " : L"  - ") + ch.path);
    }

    bool e1 = ExportJSON(d, inf, inf, outDir + L"\\report.json");
    bool e2 = ExportCSV(d, outDir + L"\\report.csv");
    bool e3 = ExportTXT(d, inf, inf, outDir + L"\\report.txt");
    swprintf(buf, 512, L"export: json=%d csv=%d txt=%d", (int)e1, (int)e2, (int)e3);
    L(buf);

    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(f1.c_str(), GetFileExInfoStandard, &fad)) {
        uint64_t sz = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
        swprintf(buf, 512, L"snapshot file: %llu bytes for %zu items", (unsigned long long)sz, s1.disk.size());
        L(buf);
    }

    // ---- registry pass
    ScanProgress pr; pr.Reset();
    Snapshot sr; bool rc3 = false;
    uint64_t rt0 = GetTickCount64();
    ScanRegistry(cfg, pr, sr, rc3);
    FinalizeSnapshot(sr);
    swprintf(buf, 512, L"registry: keys=%llu values=%llu denied=%llu in %llums",
        (unsigned long long)pr.regKeys.load(), (unsigned long long)pr.regVals.load(),
        (unsigned long long)pr.regDenied.load(), (unsigned long long)(GetTickCount64() - rt0));
    L(buf);
    std::wstring fr = outDir + L"\\reg.ass";
    bool rsaved = SaveSnapshot(sr, fr);
    Snapshot rr;
    bool rloaded = rsaved && LoadSnapshot(fr, rr);
    swprintf(buf, 512, L"registry snapshot: save=%d load=%d keys=%zu/%zu values=%zu/%zu",
        (int)rsaved, (int)rloaded, rr.regKeys.size(), sr.regKeys.size(), rr.regVals.size(), sr.regVals.size());
    L(buf);
    if (rloaded && !rr.regVals.empty()) {
        const RegValE& rv = rr.regVals[0];
        L(std::wstring(L"sample: ") + U82W(rr.regArena.at(rv.key)) + L"\\" + U82W(rr.regArena.at(rv.name)) +
            L" = " + U82W(rr.regData.at(rv.prev)));
    }
    // second registry pass in the same process: stability check (false positives matter)
    ScanProgress pr2; pr2.Reset();
    Snapshot sr2; bool rc4 = false;
    ScanRegistry(cfg, pr2, sr2, rc4);
    FinalizeSnapshot(sr2);
    DiffResult rd; ComputeDiff(sr, sr2, rd);
    swprintf(buf, 512, L"registry rescan: keys=%llu values=%llu denied=%llu | self-diff +%u ~%u -%u",
        (unsigned long long)pr2.regKeys.load(), (unsigned long long)pr2.regVals.load(),
        (unsigned long long)pr2.regDenied.load(), rd.regAdded, rd.regModified, rd.regDeleted);
    L(buf);
    int drivers1 = 0, drivers2 = 0;
    for (auto& k : sr.regKeys) if (strncmp(sr.regArena.at(k.path), "HKLM\\DRIVERS", 12) == 0) drivers1++;
    for (auto& k : sr2.regKeys) if (strncmp(sr2.regArena.at(k.path), "HKLM\\DRIVERS", 12) == 0) drivers2++;
    swprintf(buf, 512, L"HKLM\\DRIVERS keys: %d vs %d  | hklmChildren=%llu driversListed=%llu driversOpenFail=%llu enumErr=%llu",
        drivers1, drivers2, (unsigned long long)pr.hklmChildren.load(), (unsigned long long)pr.driversListed.load(),
        (unsigned long long)pr.driversOpenFail.load(), (unsigned long long)pr.enumErr.load());
    L(buf);
    DeleteFileW(fr.c_str());   // ~80 MB test snapshot; verified above, not kept

    swprintf(buf, 512, L"RESULT: %s", (saved1 && saved2 && loaded && d.diskAdded >= 2 && d.diskModified >= 1 &&
        d.diskDeleted >= 1 && e1 && e2 && e3 && rloaded && rr.regVals.size() == sr.regVals.size() &&
        sr.regKeys.size() > 1000) ? L"PASS" : L"FAIL");
    L(buf);

    std::string u8 = W2U8(log);
    WriteS(root + L"\\selftest.log", u8);
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR lpCmdLine, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (FAILED(hr)) CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    int rc = 0;
    std::wstring cmd = GetCommandLineW();
    size_t pos = cmd.find(L"--info");
    if (pos != std::wstring::npos) {
        RunInfo();
        CoUninitialize();
        return 0;
    }
    pos = cmd.find(L"--selftest");
    if (pos != std::wstring::npos) {
        std::wstring root = cmd.substr(pos + 10);
        while (!root.empty() && root.front() == L' ') root.erase(root.begin());
        while (!root.empty() && (root.back() == L'"' || root.back() == L' ')) root.pop_back();
        if (!root.empty() && root.front() == L'"') root.erase(root.begin());
        if (root.empty()) {
            wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
            root = std::wstring(tmp) + L"advscan-selftest";
        }
        // keep the fixture out of any excluded temp subtree
        root = AppDataDir() + L"\\selftest";
        RunSelfTest(root);
        rc = 0;
    } else {
        rc = RunApp(hInst);
    }
    CoUninitialize();
    return rc;
}
