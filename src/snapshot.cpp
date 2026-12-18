// Snapshot serialization + LZNT1 compression (ntdll, no external deps)
#include "core.h"
#include <vector>

#pragma comment(lib, "ntdll.lib")

extern "C" {
    LONG __stdcall RtlGetCompressionWorkSpaceSize(USHORT fmt, PULONG wsSize, PULONG fragSize);
    LONG __stdcall RtlCompressBuffer(USHORT fmt, PUCHAR src, ULONG srcLen, PUCHAR dst, ULONG dstLen,
        ULONG chunkSize, PULONG finalLen, PVOID ws);
    LONG __stdcall RtlDecompressBuffer(USHORT fmt, PUCHAR dst, ULONG dstLen, PUCHAR src, ULONG srcLen, PULONG finalLen);
}

static const char kMagic[8] = { 'A','S','S','N','P','3',0,0 };
static const uint32_t kVersion = 3;
static const size_t kChunk = 1u << 20;   // 1 MiB raw blocks

// stream ids stored in the block table
enum : uint8_t { ST_DISK = 0, ST_REGKEY = 1, ST_REGVAL = 2, ST_RAW = 0x80 };

static bool CompressBlock(const uint8_t* src, size_t n, std::vector<uint8_t>& out) {
    ULONG wsSize = 0, frag = 0;
    if (RtlGetCompressionWorkSpaceSize(COMPRESSION_FORMAT_LZNT1, &wsSize, &frag) != 0) return false;
    std::vector<uint8_t> ws(wsSize);
    ULONG cap = (ULONG)(n + n / 8 + 4096);
    out.resize(cap);
    ULONG final = 0;
    LONG st = RtlCompressBuffer(COMPRESSION_FORMAT_LZNT1, (PUCHAR)src, (ULONG)n, out.data(), cap, 4096, &final, ws.data());
    if (st != 0) return false;
    out.resize(final);
    return true;
}
static bool DecompressBlock(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstLen) {
    ULONG final = 0;
    LONG st = RtlDecompressBuffer(COMPRESSION_FORMAT_LZNT1, dst, (ULONG)dstLen, (PUCHAR)src, (ULONG)srcLen, &final);
    return st == 0 && final == dstLen;
}

// ---------------------------------------------------------------- serialize
static void EncodeDisk(const Snapshot& s, std::vector<uint8_t>& o) {
    PutVarint(o, s.disk.size());
    for (const auto& e : s.disk) {
        const char* p = s.diskArena.at(e.path);
        PutStr(o, p);
        PutVarint(o, e.size);
        PutVarint(o, e.mtime);
        PutVarint(o, e.attrs);
    }
}
static void EncodeRegKeys(const Snapshot& s, std::vector<uint8_t>& o) {
    PutVarint(o, s.regKeys.size());
    for (const auto& e : s.regKeys) PutStr(o, s.regArena.at(e.path));
}
static void EncodeRegVals(const Snapshot& s, std::vector<uint8_t>& o) {
    PutVarint(o, s.regVals.size());
    for (const auto& e : s.regVals) {
        PutStr(o, s.regArena.at(e.key));
        PutStr(o, s.regArena.at(e.name));
        PutVarint(o, e.type);
        PutVarint(o, e.dataSize);
        PutVarint(o, e.hash);
        PutVarint(o, e.prevLen);
        PutBytes(o, s.regData.at(e.prev), e.prevLen);
    }
}

struct BlockEnt { uint8_t stream; uint32_t rawSize; uint32_t compSize; };

static bool WriteAll(HANDLE h, const void* p, size_t n) {
    const uint8_t* q = (const uint8_t*)p;
    while (n) {
        DWORD w = 0;
        if (!WriteFile(h, q, (DWORD)n, &w, nullptr) || w == 0) return false;
        q += w; n -= w;
    }
    return true;
}

bool SaveSnapshot(const Snapshot& s, const std::wstring& filePath) {
    // encode three streams
    std::vector<uint8_t> raw[3];
    EncodeDisk(s, raw[0]);
    EncodeRegKeys(s, raw[1]);
    EncodeRegVals(s, raw[2]);

    // compress in blocks
    std::vector<BlockEnt> blocks;
    std::vector<std::vector<uint8_t>> payload;
    for (int st = 0; st < 3; ++st) {
        size_t off = 0;
        if (raw[st].empty()) continue;
        while (off < raw[st].size()) {
            size_t n = (std::min)((size_t)kChunk, raw[st].size() - off);
            BlockEnt be; be.stream = (uint8_t)st; be.rawSize = (uint32_t)n;
            std::vector<uint8_t> comp;
            if (n > 4096 && CompressBlock(raw[st].data() + off, n, comp) && comp.size() < n) {
                be.compSize = (uint32_t)comp.size();
                blocks.push_back(be);
                payload.push_back(std::move(comp));
            } else {
                be.stream = (uint8_t)(st | ST_RAW);
                be.compSize = (uint32_t)n;
                blocks.push_back(be);
                payload.emplace_back(raw[st].begin() + off, raw[st].begin() + off + n);
            }
            off += n;
        }
    }

    // header
    std::vector<uint8_t> hdr;
    hdr.insert(hdr.end(), kMagic, kMagic + 8);
    PutVarint(hdr, kVersion);
    PutVarint(hdr, NowFileTime());          // header write time (unused)
    PutVarint(hdr, s.created);
    PutVarint(hdr, s.durationMs);
    PutVarint(hdr, s.osBuild);
    PutVarint(hdr, s.flags);
    PutVarint(hdr, s.skipped);
    PutVarint(hdr, s.denied);
    PutStr(hdr, W2U8(s.label).c_str());
    PutStr(hdr, W2U8(s.machine).c_str());
    PutVarint(hdr, s.roots.size());
    for (const auto& r : s.roots) PutStr(hdr, W2U8(r).c_str());
    PutVarint(hdr, s.disk.size());
    PutVarint(hdr, s.regKeys.size());
    PutVarint(hdr, s.regVals.size());
    PutVarint(hdr, blocks.size());
    for (const auto& b : blocks) {
        hdr.push_back(b.stream);
        PutBytes(hdr, &b.rawSize, 4);
        PutBytes(hdr, &b.compSize, 4);
    }

    std::wstring tmp = filePath + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    bool ok = WriteAll(h, hdr.data(), hdr.size());
    for (size_t i = 0; ok && i < payload.size(); ++i) ok = WriteAll(h, payload[i].data(), payload[i].size());
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), filePath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- parse
struct ParsedHeader {
    uint64_t created = 0, durationMs = 0, skipped = 0, denied = 0;
    uint32_t osBuild = 0, flags = 0;
    std::string label, machine;
    std::vector<std::string> roots;
    uint64_t diskCount = 0, regKeyCount = 0, regValCount = 0;
    std::vector<BlockEnt> blocks;
    size_t blocksOffset = 0;   // file offset where payload begins
};

static bool ParseHeader(const uint8_t* p, const uint8_t* e, ParsedHeader& h, size_t& needMore) {
    needMore = 0;
    if ((size_t)(e - p) < 10) { needMore = 4096; return false; }
    if (memcmp(p, kMagic, 8) != 0) return false;
    const uint8_t* q = p + 8;
    uint64_t ver = GetVarint(q, e);
    if (ver != kVersion) return false;
    if (q >= e) { needMore = 4096; return false; }
    GetVarint(q, e); // write time
    h.created = GetVarint(q, e);
    h.durationMs = GetVarint(q, e);
    h.osBuild = (uint32_t)GetVarint(q, e);
    h.flags = (uint32_t)GetVarint(q, e);
    h.skipped = GetVarint(q, e);
    h.denied = GetVarint(q, e);
    auto readStr = [&](std::string& out) -> bool {
        if (q >= e) { needMore = 65536; return false; }
        uint64_t n = GetVarint(q, e);
        if (q + n > e) { needMore = (size_t)((q - p) + (ptrdiff_t)n + 1024); return false; }
        out.assign((const char*)q, (size_t)n);
        q += n;
        return true;
    };
    if (!readStr(h.label)) return false;
    if (!readStr(h.machine)) return false;
    if (q >= e) { needMore = 65536; return false; }
    uint64_t rc = GetVarint(q, e);
    h.roots.resize((size_t)rc);
    for (uint64_t i = 0; i < rc; ++i) if (!readStr(h.roots[(size_t)i])) return false;
    if (q >= e) { needMore = 65536; return false; }
    h.diskCount = GetVarint(q, e);
    h.regKeyCount = GetVarint(q, e);
    h.regValCount = GetVarint(q, e);
    h.blocksOffset = (size_t)(q - p);
    uint64_t bc = GetVarint(q, e);
    if ((uint64_t)(e - q) < bc * 9) { needMore = (size_t)(q - p) + 64 + (size_t)bc * 9; return false; }
    h.blocks.resize((size_t)bc);
    for (uint64_t i = 0; i < bc; ++i) {
        h.blocks[(size_t)i].stream = *q++;
        memcpy(&h.blocks[(size_t)i].rawSize, q, 4); q += 4;
        memcpy(&h.blocks[(size_t)i].compSize, q, 4); q += 4;
    }
    h.blocksOffset = (size_t)(q - p);
    return true;
}

static bool ReadFileAll(const std::wstring& path, std::vector<uint8_t>& data, size_t maxBytes = 0) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; if (!GetFileSizeEx(h, &sz)) { CloseHandle(h); return false; }
    if (maxBytes && (uint64_t)sz.QuadPart > maxBytes) {
        // read only prefix for metadata
        data.resize(maxBytes);
        DWORD r = 0; ReadFile(h, data.data(), (DWORD)maxBytes, &r, nullptr);
        data.resize(r);
        CloseHandle(h);
        return true;
    }
    data.resize((size_t)sz.QuadPart);
    size_t got = 0;
    while (got < data.size()) {
        DWORD r = 0;
        if (!ReadFile(h, data.data() + got, (DWORD)(std::min)((size_t)1 << 30, data.size() - got), &r, nullptr) || r == 0) break;
        got += r;
    }
    data.resize(got);
    CloseHandle(h);
    return got > 0;
}

bool LoadSnapshotInfo(const std::wstring& filePath, SnapshotInfo& info) {
    std::vector<uint8_t> data;
    if (!ReadFileAll(filePath, data, 512 * 1024)) return false;
    ParsedHeader h; size_t more = 0;
    if (!ParseHeader(data.data(), data.data() + data.size(), h, more)) {
        if (!more) return false;
        data.clear();
        if (!ReadFileAll(filePath, data)) return false;
        if (!ParseHeader(data.data(), data.data() + data.size(), h, more)) return false;
    }
    info.file = filePath;
    info.label = U82W(h.label.c_str());
    info.machine = U82W(h.machine.c_str());
    info.created = h.created; info.durationMs = h.durationMs;
    info.skipped = h.skipped; info.denied = h.denied;
    info.osBuild = h.osBuild; info.flags = h.flags;
    info.diskCount = h.diskCount; info.regKeyCount = h.regKeyCount; info.regValCount = h.regValCount;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(filePath.c_str(), GetFileExInfoStandard, &fad))
        info.fileBytes = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
    if (info.label.empty()) info.label = L"Snapshot";
    return true;
}

static bool DecompressStream(const std::vector<uint8_t>& fileData, size_t payloadOff,
    const ParsedHeader& h, uint8_t stream, std::vector<uint8_t>& out) {
    // concatenate raw blocks for the stream
    size_t off = payloadOff;
    for (const auto& b : h.blocks) {
        bool raw = (b.stream & ST_RAW) != 0;
        uint8_t st = b.stream & 0x7F;
        const uint8_t* src = fileData.data() + off;
        if (off + b.compSize > fileData.size()) return false;
        off += b.compSize;
        if (st != stream) continue;
        size_t base = out.size();
        out.resize(base + b.rawSize);
        if (raw) memcpy(out.data() + base, src, b.rawSize);
        else if (!DecompressBlock(src, b.compSize, out.data() + base, b.rawSize)) return false;
    }
    return true;
}

bool LoadSnapshot(const std::wstring& filePath, Snapshot& s) {
    std::vector<uint8_t> data;
    if (!ReadFileAll(filePath, data)) return false;
    ParsedHeader h; size_t more = 0;
    if (!ParseHeader(data.data(), data.data() + data.size(), h, more)) return false;
    size_t payloadOff = h.blocksOffset;

    s.label = U82W(h.label.c_str());
    s.machine = U82W(h.machine.c_str());
    s.created = h.created; s.durationMs = h.durationMs;
    s.skipped = h.skipped; s.denied = h.denied;
    s.osBuild = h.osBuild; s.flags = h.flags;
    s.roots.clear();
    for (auto& r : h.roots) s.roots.push_back(U82W(r.c_str()));

    // ---- disk
    std::vector<uint8_t> raw;
    if (!DecompressStream(data, payloadOff, h, ST_DISK, raw)) return false;
    {
        const uint8_t* q = raw.data(); const uint8_t* e = q + raw.size();
        uint64_t n = GetVarint(q, e);
        s.disk.reserve((size_t)n);
        for (uint64_t i = 0; i < n && q < e; ++i) {
            uint64_t pl = GetVarint(q, e);
            DiskEntry de{}; de.path = s.diskArena.add((const char*)q, (size_t)pl); q += pl;
            de.size = GetVarint(q, e);
            de.mtime = GetVarint(q, e);
            de.attrs = (uint32_t)GetVarint(q, e);
            s.disk.push_back(de);
        }
    }
    // ---- reg keys
    raw.clear();
    if (!DecompressStream(data, payloadOff, h, ST_REGKEY, raw)) return false;
    {
        const uint8_t* q = raw.data(); const uint8_t* e = q + raw.size();
        uint64_t n = GetVarint(q, e);
        s.regKeys.reserve((size_t)n);
        for (uint64_t i = 0; i < n && q < e; ++i) {
            uint64_t pl = GetVarint(q, e);
            RegKeyE ke{}; ke.path = s.regArena.add((const char*)q, (size_t)pl); q += pl;
            s.regKeys.push_back(ke);
        }
    }
    // ---- reg values
    raw.clear();
    if (!DecompressStream(data, payloadOff, h, ST_REGVAL, raw)) return false;
    {
        const uint8_t* q = raw.data(); const uint8_t* e = q + raw.size();
        uint64_t n = GetVarint(q, e);
        s.regVals.reserve((size_t)n);
        for (uint64_t i = 0; i < n && q < e; ++i) {
            uint64_t kl = GetVarint(q, e);
            RegValE rv{}; rv.key = s.regArena.add((const char*)q, (size_t)kl); q += kl;
            uint64_t nl = GetVarint(q, e);
            rv.name = s.regArena.add((const char*)q, (size_t)nl); q += nl;
            rv.type = (uint32_t)GetVarint(q, e);
            rv.dataSize = (uint32_t)GetVarint(q, e);
            rv.hash = GetVarint(q, e);
            rv.prevLen = (uint32_t)GetVarint(q, e);
            rv.prev = (uint32_t)s.regData.size();
            s.regData.buf.insert(s.regData.buf.end(), (const char*)q, (const char*)q + rv.prevLen);
            s.regData.buf.push_back(0);
            q += rv.prevLen;
            s.regVals.push_back(rv);
        }
    }
    return true;
}
