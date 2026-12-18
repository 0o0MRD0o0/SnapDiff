// Diff engine + report export
#include "core.h"
#include <vector>
#include <string>

static const size_t kMaxChanges = 250000;

static std::wstring RegDisplayType(DWORD t) {
    switch (t) {
    case REG_NONE: return L"REG_NONE";
    case REG_SZ: return L"REG_SZ";
    case REG_EXPAND_SZ: return L"REG_EXPAND_SZ";
    case REG_BINARY: return L"REG_BINARY";
    case REG_DWORD: return L"REG_DWORD";
    case REG_DWORD_BIG_ENDIAN: return L"REG_DWORD_BE";
    case REG_LINK: return L"REG_LINK";
    case REG_MULTI_SZ: return L"REG_MULTI_SZ";
    case REG_RESOURCE_LIST: return L"REG_RESOURCE_LIST";
    case REG_FULL_RESOURCE_DESCRIPTOR: return L"REG_FULL_RESOURCE_DESCRIPTOR";
    case REG_RESOURCE_REQUIREMENTS_LIST: return L"REG_RESOURCE_REQUIREMENTS_LIST";
    case REG_QWORD: return L"REG_QWORD";
    default: return L"REG_" + std::to_wstring(t);
    }
}

static void Push(DiffResult& r, Change&& c) {
    r.total++;
    if (r.changes.size() < kMaxChanges) r.changes.push_back(std::move(c));
    else r.truncated = true;
}

void ComputeDiff(const Snapshot& a, const Snapshot& b, DiffResult& out) {
    out = DiffResult();

    // ---------------- disk
    size_t i = 0, j = 0;
    while (i < a.disk.size() || j < b.disk.size()) {
        int cmp;
        if (i >= a.disk.size()) cmp = 1;
        else if (j >= b.disk.size()) cmp = -1;
        else cmp = CmpPath(a.diskArena.at(a.disk[i].path), b.diskArena.at(b.disk[j].path));

        if (cmp == 0) {
            const DiskEntry& x = a.disk[i];
            const DiskEntry& y = b.disk[j];
            bool isDir = (x.attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
            bool changed = isDir ? (x.attrs != y.attrs)
                : (x.size != y.size || x.mtime != y.mtime || x.attrs != y.attrs);
            if (changed) {
                Change c;
                c.domain = DOM_DISK; c.type = CH_MODIFIED; c.sub = isDir ? SUB_DIR : SUB_FILE;
                c.path = U82W(b.diskArena.at(y.path));
                c.oldSize = x.size; c.newSize = y.size;
                c.oldTime = x.mtime; c.newTime = y.mtime;
                out.diskModified++;
                if (y.size > x.size) out.bytesAdded += y.size - x.size;
                else out.bytesRemoved += x.size - y.size;
                Push(out, std::move(c));
            }
            ++i; ++j;
        } else if (cmp < 0) {
            const DiskEntry& x = a.disk[i];
            Change c;
            c.domain = DOM_DISK; c.type = CH_DELETED;
            c.sub = (x.attrs & FILE_ATTRIBUTE_DIRECTORY) ? SUB_DIR : SUB_FILE;
            c.path = U82W(a.diskArena.at(x.path));
            c.oldSize = x.size; c.oldTime = x.mtime;
            out.diskDeleted++;
            out.bytesRemoved += x.size;
            Push(out, std::move(c));
            ++i;
        } else {
            const DiskEntry& y = b.disk[j];
            Change c;
            c.domain = DOM_DISK; c.type = CH_ADDED;
            c.sub = (y.attrs & FILE_ATTRIBUTE_DIRECTORY) ? SUB_DIR : SUB_FILE;
            c.path = U82W(b.diskArena.at(y.path));
            c.newSize = y.size; c.newTime = y.mtime;
            out.diskAdded++;
            out.bytesAdded += y.size;
            Push(out, std::move(c));
            ++j;
        }
    }

    // ---------------- registry keys
    i = j = 0;
    while (i < a.regKeys.size() || j < b.regKeys.size()) {
        int cmp;
        if (i >= a.regKeys.size()) cmp = 1;
        else if (j >= b.regKeys.size()) cmp = -1;
        else cmp = CmpPath(a.regArena.at(a.regKeys[i].path), b.regArena.at(b.regKeys[j].path));

        if (cmp == 0) { ++i; ++j; continue; }
        Change c;
        c.domain = DOM_REG; c.sub = SUB_KEY;
        if (cmp < 0) {
            c.type = CH_DELETED;
            c.path = U82W(a.regArena.at(a.regKeys[i].path));
            out.regDeleted++;
            ++i;
        } else {
            c.type = CH_ADDED;
            c.path = U82W(b.regArena.at(b.regKeys[j].path));
            out.regAdded++;
            ++j;
        }
        Push(out, std::move(c));
    }

    // ---------------- registry values
    i = j = 0;
    while (i < a.regVals.size() || j < b.regVals.size()) {
        int cmp;
        if (i >= a.regVals.size()) cmp = 1;
        else if (j >= b.regVals.size()) cmp = -1;
        else {
            cmp = CmpPath(a.regArena.at(a.regVals[i].key), b.regArena.at(b.regVals[j].key));
            if (cmp == 0) cmp = CmpPath(a.regArena.at(a.regVals[i].name), b.regArena.at(b.regVals[j].name));
        }

        if (cmp == 0) {
            const RegValE& x = a.regVals[i];
            const RegValE& y = b.regVals[j];
            if (x.hash != y.hash || x.type != y.type || x.dataSize != y.dataSize) {
                Change c;
                c.domain = DOM_REG; c.type = CH_MODIFIED; c.sub = SUB_VALUE;
                c.path = U82W(b.regArena.at(y.key));
                c.name = U82W(b.regArena.at(y.name));
                c.oldType = x.type; c.newType = y.type;
                c.oldDataSize = x.dataSize; c.newDataSize = y.dataSize;
                c.oldData = U82W(a.regData.at(x.prev));
                c.newData = U82W(b.regData.at(y.prev));
                out.regModified++;
                Push(out, std::move(c));
            }
            ++i; ++j;
        } else if (cmp < 0) {
            const RegValE& x = a.regVals[i];
            Change c;
            c.domain = DOM_REG; c.type = CH_DELETED; c.sub = SUB_VALUE;
            c.path = U82W(a.regArena.at(x.key));
            c.name = U82W(a.regArena.at(x.name));
            c.oldType = x.type; c.oldDataSize = x.dataSize;
            c.oldData = U82W(a.regData.at(x.prev));
            out.regDeleted++;
            Push(out, std::move(c));
            ++i;
        } else {
            const RegValE& y = b.regVals[j];
            Change c;
            c.domain = DOM_REG; c.type = CH_ADDED; c.sub = SUB_VALUE;
            c.path = U82W(b.regArena.at(y.key));
            c.name = U82W(b.regArena.at(y.name));
            c.newType = y.type; c.newDataSize = y.dataSize;
            c.newData = U82W(b.regData.at(y.prev));
            out.regAdded++;
            Push(out, std::move(c));
            ++j;
        }
    }
}

// ---------------------------------------------------------------- export
static std::string EscJson(const std::wstring& w) {
    std::string s = W2U8(w), o;
    o.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; sprintf(b, "\\u%04x", c); o += b; }
            else o += (char)c;
        }
    }
    return o;
}
static std::string EscCsv(const std::wstring& w) {
    std::string s = W2U8(w), o;
    bool q = s.find_first_of(",\"\r\n") != std::string::npos;
    if (!q) return s;
    o = "\"";
    for (char c : s) { if (c == '"') o += "\"\""; else o += c; }
    o += "\"";
    return o;
}
static const wchar_t* TypeStr(uint8_t t) {
    return t == CH_ADDED ? L"added" : t == CH_MODIFIED ? L"modified" : L"deleted";
}
static const wchar_t* SubStr(uint8_t s) {
    switch (s) {
    case SUB_FILE: return L"file";
    case SUB_DIR: return L"directory";
    case SUB_KEY: return L"key";
    default: return L"value";
    }
}

static bool WriteTextFile(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    bool ok = WriteFile(h, data.data(), (DWORD)data.size(), &w, nullptr) != 0;
    CloseHandle(h);
    return ok && w == data.size();
}

bool ExportJSON(const DiffResult& d, const SnapshotInfo& a, const SnapshotInfo& b, const std::wstring& path) {
    std::string o;
    o.reserve(d.changes.size() * 200 + 4096);
    o += "{\n  \"tool\": \"SnapDiff\",\n";
    o += "  \"baseline\": {\"label\":\"" + EscJson(a.label) + "\",\"created\":\"" + EscJson(FmtTime(a.created)) + "\",\"items\":" + std::to_string(a.diskCount) + "},\n";
    o += "  \"current\": {\"label\":\"" + EscJson(b.label) + "\",\"created\":\"" + EscJson(FmtTime(b.created)) + "\",\"items\":" + std::to_string(b.diskCount) + "},\n";
    o += "  \"summary\": {\"diskAdded\":" + std::to_string(d.diskAdded) + ",\"diskModified\":" + std::to_string(d.diskModified) +
        ",\"diskDeleted\":" + std::to_string(d.diskDeleted) + ",\"regAdded\":" + std::to_string(d.regAdded) +
        ",\"regModified\":" + std::to_string(d.regModified) + ",\"regDeleted\":" + std::to_string(d.regDeleted) + "},\n";
    o += "  \"changes\": [\n";
    for (size_t i = 0; i < d.changes.size(); ++i) {
        const Change& c = d.changes[i];
        o += "    {\"domain\":\"";
        o += (c.domain == DOM_DISK ? "disk" : "registry");
        o += "\",\"change\":\""; o += W2U8(TypeStr(c.type));
        o += "\",\"kind\":\""; o += W2U8(SubStr(c.sub));
        o += "\",\"path\":\""; o += EscJson(c.path);
        if (c.sub == SUB_VALUE) { o += "\",\"value\":\""; o += EscJson(c.name); }
        o += "\"";
        if (c.domain == DOM_DISK) {
            o += ",\"oldSize\":" + std::to_string(c.oldSize) + ",\"newSize\":" + std::to_string(c.newSize);
            o += ",\"oldTime\":\"" + EscJson(FmtTime(c.oldTime)) + "\",\"newTime\":\"" + EscJson(FmtTime(c.newTime)) + "\"";
        } else {
            o += ",\"oldType\":\"" + W2U8(RegDisplayType(c.oldType)) + "\",\"newType\":\"" + W2U8(RegDisplayType(c.newType)) + "\"";
            if (c.type == CH_MODIFIED || c.type == CH_DELETED) { o += ",\"oldData\":\"" + EscJson(c.oldData) + "\""; }
            if (c.type == CH_MODIFIED || c.type == CH_ADDED) { o += ",\"newData\":\"" + EscJson(c.newData) + "\""; }
        }
        o += "}";
        if (i + 1 < d.changes.size()) o += ",";
        o += "\n";
    }
    o += "  ]\n}\n";
    return WriteTextFile(path, o);
}

bool ExportCSV(const DiffResult& d, const std::wstring& path) {
    std::string o = "\xEF\xBB\xBF";
    o += "Domain,Change,Kind,Path,ValueName,OldSize,NewSize,SizeDelta,OldModified,NewModified,OldType,NewType,OldData,NewData\r\n";
    for (const Change& c : d.changes) {
        o += (c.domain == DOM_DISK ? "disk" : "registry"); o += ",";
        o += W2U8(TypeStr(c.type)); o += ",";
        o += W2U8(SubStr(c.sub)); o += ",";
        o += EscCsv(c.path); o += ",";
        o += EscCsv(c.name); o += ",";
        if (c.domain == DOM_DISK) {
            o += std::to_string(c.oldSize) + "," + std::to_string(c.newSize) + "," +
                std::to_string((int64_t)c.newSize - (int64_t)c.oldSize) + ",";
            o += EscCsv(FmtTime(c.oldTime)) + "," + EscCsv(FmtTime(c.newTime)) + ",,,";
        } else {
            o += ",,,";
            o += W2U8(RegDisplayType(c.oldType)) + "," + W2U8(RegDisplayType(c.newType)) + ",";
            o += EscCsv(c.oldData) + "," + EscCsv(c.newData);
        }
        o += "\r\n";
    }
    return WriteTextFile(path, o);
}

bool ExportTXT(const DiffResult& d, const SnapshotInfo& a, const SnapshotInfo& b, const std::wstring& path) {
    std::wstring o;
    o += L"SnapDiff \u2014 change report\r\n";
    o += L"Baseline : " + a.label + L"  (" + FmtTime(a.created) + L")\r\n";
    o += L"Current  : " + b.label + L"  (" + FmtTime(b.created) + L")\r\n";
    o += L"Totals   : " + FmtCount(d.total) + L" changes\r\n";
    wchar_t line[512];
    swprintf(line, 512, L"Disk     : +%u  ~%u  -%u\r\n", d.diskAdded, d.diskModified, d.diskDeleted); o += line;
    swprintf(line, 512, L"Registry : +%u  ~%u  -%u\r\n\r\n", d.regAdded, d.regModified, d.regDeleted); o += line;

    uint8_t curDom = 255;
    for (const Change& c : d.changes) {
        if (c.domain != curDom) {
            curDom = c.domain;
            o += c.domain == DOM_DISK ? L"\r\n== DISK ==\r\n" : L"\r\n== REGISTRY ==\r\n";
        }
        wchar_t tag[8];
        swprintf(tag, 8, L"%s ", c.type == CH_ADDED ? L"+" : c.type == CH_MODIFIED ? L"~" : L"-");
        o += tag;
        o += c.path;
        if (c.sub == SUB_VALUE) { o += L"\\"; o += c.name.empty() ? L"(Default)" : c.name; }
        if (c.domain == DOM_DISK) {
            swprintf(line, 512, L"  [%s]", FmtSize(c.newSize ? c.newSize : c.oldSize).c_str());
            o += line;
        } else {
            o += L"  [";
            o += RegDisplayType(c.newType ? c.newType : c.oldType);
            o += L"]";
            if (!c.newData.empty() || !c.oldData.empty()) {
                o += L"\r\n     old: "; o += c.oldData;
                o += L"\r\n     new: "; o += c.newData;
            }
        }
        o += L"\r\n";
    }
    std::string u8 = W2U8(o);
    std::string bom = "\xEF\xBB\xBF";
    return WriteTextFile(path, bom + u8);
}
