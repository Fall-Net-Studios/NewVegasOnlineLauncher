#include "PackInstall.h"

#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <fstream>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace {

fs::path RecordPath(const fs::path& root) { return root / "NVO" / "installed_files.txt"; }
fs::path OriginalsPath(const fs::path& root) { return root / "NVO" / "Originals"; }

std::string ToUtf8(const fs::path& p)
{
    const std::u8string u = p.u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

fs::path FromUtf8(const std::string& s)
{
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::wstring Lower(std::wstring s)
{
    for (auto& c : s) c = (wchar_t)std::towlower(c);
    return s;
}

bool Forbidden(const fs::path& rel)
{
    if (rel.empty() || rel.is_absolute() || rel.has_root_name() || rel.has_root_directory()) return true;
    bool first = true;
    for (const auto& part : rel) {
        const std::wstring w = part.wstring();
        if (w == L".." || w == L".") return true;
        if (first && Lower(w) == L"nvo") return true;
        first = false;
    }
    return false;
}

bool DeleteForce(const fs::path& p)
{
    const std::wstring w = p.wstring();
    if (DeleteFileW(w.c_str())) return true;
    const DWORD attrs = GetFileAttributesW(w.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
    if (attrs & FILE_ATTRIBUTE_READONLY) {
        SetFileAttributesW(w.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
        if (DeleteFileW(w.c_str())) return true;
    }
    return false;
}

bool Move(const fs::path& from, const fs::path& to)
{
    return MoveFileExW(from.wstring().c_str(), to.wstring().c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
}

bool Exists(const fs::path& p)
{
    return GetFileAttributesW(p.wstring().c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool IsDirectory(const fs::path& p)
{
    const DWORD a = GetFileAttributesW(p.wstring().c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool DirectoryIsEmpty(const fs::path& p)
{
    std::error_code ec;
    return fs::is_empty(p, ec) && !ec;
}

std::string LastErrorWords()
{
    const DWORD code = GetLastError();
    char* text = nullptr;
    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, code, 0, reinterpret_cast<char*>(&text), 0, nullptr);
    std::string s = text ? text : ("error " + std::to_string(code));
    if (text) LocalFree(text);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '.')) s.pop_back();
    return s;
}

struct Entry { char tag; fs::path rel; };

std::vector<Entry> ReadRecord(const fs::path& root, bool* found)
{
    std::vector<Entry> out;
    std::ifstream in(RecordPath(root), std::ios::binary);
    *found = (bool)in;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 3 || line[1] != '\t') continue;
        const char tag = line[0];
        if (tag != 'F' && tag != 'O' && tag != 'D') continue;
        const fs::path rel = FromUtf8(line.substr(2));
        if (Forbidden(rel)) continue;
        out.push_back({ tag, rel });
    }
    return out;
}

}

bool PackIsInstalled(const fs::path& fnvRoot)
{
    return Exists(RecordPath(fnvRoot));
}

std::vector<std::string> PackInstalledPaths(const fs::path& fnvRoot)
{
    bool found = false;
    std::vector<std::string> out;
    for (const Entry& e : ReadRecord(fnvRoot, &found)) {
        if (e.tag == 'D') continue;
        const std::u8string u = e.rel.generic_u8string();
        std::string p(reinterpret_cast<const char*>(u.data()), u.size());
        for (char& c : p) c = (char)std::tolower((unsigned char)c);
        out.push_back(p);
    }
    return out;
}

PackInstallResult InstallPack(const fs::path& extracted, const fs::path& root)
{
    PackInstallResult r;
    std::error_code ec;
    fs::create_directories(root / "NVO", ec);

    std::ofstream record(RecordPath(root), std::ios::binary | std::ios::app);
    if (!record) {
        r.error = "could not write " + ToUtf8(RecordPath(root));
        return r;
    }
    auto note = [&](char tag, const fs::path& rel) {
        const std::string line = std::string(1, tag) + "\t" + ToUtf8(rel) + "\n";
        record.write(line.data(), (std::streamsize)line.size());
        record.flush();
        return (bool)record;
    };
    auto fail = [&](const std::string& why) {
        r.error = why;
        record.close();
        RemovePack(root);
        r.installed = 0;
        r.setAside = 0;
        return r;
    };

    std::vector<fs::path> files;
    for (auto it = fs::recursive_directory_iterator(extracted, fs::directory_options::none, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (it->is_symlink(ec)) { ++r.skipped; continue; }
        if (it->is_regular_file(ec)) files.push_back(it->path());
    }
    if (ec) return fail("could not read the unpacked content pack: " + ec.message());

    const fs::path originals = OriginalsPath(root);
    std::set<std::wstring> madeDirs;

    for (const auto& file : files) {
        const fs::path rel = fs::relative(file, extracted, ec);
        if (ec || Forbidden(rel)) { ec.clear(); ++r.skipped; continue; }
        const std::wstring name = file.filename().wstring();
        if (!name.empty() && (name.back() == L'.' || name.back() == L' ')) { ++r.skipped; continue; }
        const fs::path dest = root / rel;

        fs::path walk;
        for (const auto& part : rel.parent_path()) {
            walk /= part;
            const fs::path dir = root / walk;
            if (IsDirectory(dir)) continue;
            if (Exists(dir)) return fail("a file is where the pack needs a folder: " + ToUtf8(walk));
            if (!madeDirs.insert(Lower(walk.wstring())).second) continue;
            if (!note('D', walk)) return fail("could not write to the install record");
            if (!CreateDirectoryW(dir.wstring().c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
                return fail("could not make the folder " + ToUtf8(walk) + ": " + LastErrorWords());
        }

        char tag = 'F';
        if (Exists(dest)) {
            if (IsDirectory(dest)) return fail("a folder is where the pack has a file: " + ToUtf8(rel));
            const fs::path aside = originals / rel;
            if (Exists(aside)) {
                if (!DeleteForce(dest)) return fail("could not replace " + ToUtf8(rel) + ": " + LastErrorWords());
            }
            else {
                fs::create_directories(aside.parent_path(), ec);
                ec.clear();
                if (!Move(dest, aside)) return fail("could not move your " + ToUtf8(rel) + " out of the way: " + LastErrorWords());
                ++r.setAside;
            }
            tag = 'O';
        }
        if (!note(tag, rel)) return fail("could not write to the install record");
        if (!Move(file, dest)) return fail("could not put " + ToUtf8(rel) + " into the game: " + LastErrorWords());
        ++r.installed;
    }

    r.ok = true;
    return r;
}

PackRemoveResult RemovePack(const fs::path& root)
{
    PackRemoveResult r;
    bool found = false;
    const std::vector<Entry> entries = ReadRecord(root, &found);
    r.hadRecord = found;
    std::vector<Entry> keep;
    auto failed = [&](const Entry& e) {
        ++r.failed;
        if (r.firstFailure.empty()) r.firstFailure = ToUtf8(e.rel) + ": " + LastErrorWords();
        keep.push_back(e);
    };

    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (it->tag == 'D') continue;
        const fs::path dest = root / it->rel;
        if (!Exists(dest)) continue;
        if (IsDirectory(dest)) continue;
        if (DeleteForce(dest)) ++r.removed;
        else failed(*it);
    }

    const fs::path originals = OriginalsPath(root);
    std::error_code ec;
    if (IsDirectory(originals)) {
        std::vector<fs::path> aside;
        for (auto it = fs::recursive_directory_iterator(originals, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_regular_file(ec)) aside.push_back(it->path());
        for (const auto& file : aside) {
            const fs::path rel = fs::relative(file, originals, ec);
            if (ec || Forbidden(rel)) { ec.clear(); continue; }
            const fs::path dest = root / rel;
            if (Exists(dest) && !IsDirectory(dest) && !DeleteForce(dest)) { failed({ 'O', rel }); continue; }
            fs::create_directories(dest.parent_path(), ec);
            ec.clear();
            if (Move(file, dest)) ++r.restored;
            else failed({ 'O', rel });
        }
        std::vector<fs::path> dirs;
        for (auto it = fs::recursive_directory_iterator(originals, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
            if (it->is_directory(ec)) dirs.push_back(it->path());
        std::sort(dirs.begin(), dirs.end(), [](const fs::path& a, const fs::path& b) { return a.wstring().size() > b.wstring().size(); });
        for (const auto& d : dirs) if (DirectoryIsEmpty(d)) RemoveDirectoryW(d.wstring().c_str());
        if (DirectoryIsEmpty(originals)) RemoveDirectoryW(originals.wstring().c_str());
    }

    const bool filesLeft = !keep.empty();
    for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
        if (it->tag != 'D') continue;
        const fs::path dir = root / it->rel;
        if (!IsDirectory(dir)) continue;
        if (DirectoryIsEmpty(dir)) RemoveDirectoryW(dir.wstring().c_str());
        if (filesLeft && IsDirectory(dir)) keep.push_back(*it);
    }

    if (keep.empty()) {
        DeleteForce(RecordPath(root));
    }
    else {
        std::ofstream out(RecordPath(root), std::ios::binary | std::ios::trunc);
        for (auto it = keep.rbegin(); it != keep.rend(); ++it) {
            const std::string line = std::string(1, it->tag == 'D' ? 'D' : 'F') + "\t" + ToUtf8(it->rel) + "\n";
            out.write(line.data(), (std::streamsize)line.size());
        }
    }
    return r;
}

namespace {

struct ZipEntry {
    fs::path rel;
    std::uint64_t size = 0;
    std::uint32_t crc = 0;
};

std::uint16_t U16(const unsigned char* p) { return (std::uint16_t)(p[0] | (p[1] << 8)); }
std::uint32_t U32(const unsigned char* p) { return (std::uint32_t)p[0] | ((std::uint32_t)p[1] << 8) | ((std::uint32_t)p[2] << 16) | ((std::uint32_t)p[3] << 24); }
std::uint64_t U64(const unsigned char* p) { return (std::uint64_t)U32(p) | ((std::uint64_t)U32(p + 4) << 32); }

bool ReadZipDirectory(const fs::path& zip, std::vector<ZipEntry>& out)
{
    std::ifstream in(zip, std::ios::binary | std::ios::ate);
    if (!in) return false;
    const std::uint64_t fileSize = (std::uint64_t)in.tellg();
    if (fileSize < 22) return false;

    const std::uint64_t tailSize = std::min<std::uint64_t>(fileSize, 65535 + 22);
    std::vector<unsigned char> tail((size_t)tailSize);
    in.seekg((std::streamoff)(fileSize - tailSize));
    in.read(reinterpret_cast<char*>(tail.data()), (std::streamsize)tailSize);
    if (!in) return false;

    long long eocd = -1;
    for (long long i = (long long)tailSize - 22; i >= 0; --i)
        if (U32(&tail[(size_t)i]) == 0x06054b50) { eocd = i; break; }
    if (eocd < 0) return false;

    std::uint64_t entries = U16(&tail[(size_t)eocd + 10]);
    std::uint64_t cdSize = U32(&tail[(size_t)eocd + 12]);
    std::uint64_t cdOffset = U32(&tail[(size_t)eocd + 16]);
    if (entries == 0xFFFF || cdSize == 0xFFFFFFFF || cdOffset == 0xFFFFFFFF) {
        if (eocd < 20 || U32(&tail[(size_t)eocd - 20]) != 0x07064b50) return false;
        const std::uint64_t z64 = U64(&tail[(size_t)eocd - 20 + 8]);
        unsigned char rec[56];
        in.seekg((std::streamoff)z64);
        in.read(reinterpret_cast<char*>(rec), sizeof(rec));
        if (!in || U32(rec) != 0x06064b50) return false;
        entries = U64(rec + 32);
        cdSize = U64(rec + 40);
        cdOffset = U64(rec + 48);
    }
    if (cdSize > (64ull << 20) || cdOffset + cdSize > fileSize) return false;

    std::vector<unsigned char> cd((size_t)cdSize);
    in.seekg((std::streamoff)cdOffset);
    in.read(reinterpret_cast<char*>(cd.data()), (std::streamsize)cdSize);
    if (!in) return false;

    size_t at = 0;
    for (std::uint64_t n = 0; n < entries && at + 46 <= cd.size(); ++n) {
        const unsigned char* h = &cd[at];
        if (U32(h) != 0x02014b50) return false;
        const std::uint16_t flags = U16(h + 8);
        const std::uint32_t crc = U32(h + 16);
        std::uint64_t size = U32(h + 24);
        const std::uint32_t compressed = U32(h + 20);
        const std::uint16_t nameLen = U16(h + 28), extraLen = U16(h + 30), commentLen = U16(h + 32);
        if (at + 46 + nameLen + extraLen + commentLen > cd.size()) return false;
        const std::string name(reinterpret_cast<const char*>(h + 46), nameLen);
        if (size == 0xFFFFFFFF) {
            size_t e = at + 46 + nameLen;
            const size_t end = e + extraLen;
            while (e + 4 <= end) {
                const std::uint16_t id = U16(&cd[e]), len = U16(&cd[e + 2]);
                if (id == 0x0001 && len >= 8) { size = U64(&cd[e + 4]); break; }
                e += 4 + len;
            }
        }
        (void)compressed;
        at += 46 + nameLen + extraLen + commentLen;
        if (name.empty() || name.back() == '/' || name.back() == '\\') continue;

        const UINT codePage = (flags & 0x0800) ? CP_UTF8 : 437;
        const int wlen = MultiByteToWideChar(codePage, 0, name.data(), (int)name.size(), nullptr, 0);
        std::wstring wide((size_t)std::max(0, wlen), L'\0');
        if (wlen > 0) MultiByteToWideChar(codePage, 0, name.data(), (int)name.size(), wide.data(), wlen);
        for (auto& c : wide) if (c == L'/') c = L'\\';
        out.push_back({ fs::path(wide), size, crc });
    }
    return true;
}

std::uint32_t Crc32Of(const fs::path& file, std::uint64_t* bytesDone)
{
    static std::uint32_t t[8][256];
    static bool built = false;
    if (!built) {
        for (std::uint32_t i = 0; i < 256; ++i) {
            std::uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[0][i] = c;
        }
        for (std::uint32_t i = 0; i < 256; ++i)
            for (int s = 1; s < 8; ++s) t[s][i] = (t[s - 1][i] >> 8) ^ t[0][t[s - 1][i] & 0xFF];
        built = true;
    }
    HANDLE h = CreateFileW(file.wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return 0;
    std::vector<unsigned char> buf(1 << 20);
    std::uint32_t crc = 0xFFFFFFFFu;
    DWORD got = 0;
    while (ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr) && got > 0) {
        const unsigned char* p = buf.data();
        size_t n = got;
        while (n >= 8) {
            std::uint32_t lo, hi;
            std::memcpy(&lo, p, 4);
            std::memcpy(&hi, p + 4, 4);
            lo ^= crc;
            crc = t[7][lo & 0xFF] ^ t[6][(lo >> 8) & 0xFF] ^ t[5][(lo >> 16) & 0xFF] ^ t[4][lo >> 24]
                ^ t[3][hi & 0xFF] ^ t[2][(hi >> 8) & 0xFF] ^ t[1][(hi >> 16) & 0xFF] ^ t[0][hi >> 24];
            p += 8;
            n -= 8;
        }
        while (n--) crc = t[0][(crc ^ *p++) & 0xFF] ^ (crc >> 8);
        if (bytesDone) *bytesDone += got;
    }
    CloseHandle(h);
    return crc ^ 0xFFFFFFFFu;
}

bool Protected(const fs::path& rel)
{
    const std::wstring w = Lower(rel.wstring());
    return w.rfind(L"data\\music\\", 0) == 0 || w.rfind(L"data\\video\\", 0) == 0;
}

}

LeftoverScan FindLeftovers(const fs::path& root, const std::vector<fs::path>& packs, std::atomic<float>* progress,
    const std::atomic<bool>* cancel)
{
    LeftoverScan scan;
    struct Candidate { fs::path rel; std::uint64_t size; std::uint32_t crc; };
    std::vector<Candidate> candidates;
    std::set<std::wstring> seen;
    std::uint64_t total = 0;

    for (const auto& pack : packs) {
        std::vector<ZipEntry> entries;
        if (!Exists(pack) || !ReadZipDirectory(pack, entries)) continue;
        scan.packFound = true;
        for (const auto& e : entries) {
            if (Forbidden(e.rel) || Protected(e.rel)) continue;
            const fs::path disk = root / e.rel;
            WIN32_FILE_ATTRIBUTE_DATA info{};
            if (!GetFileAttributesExW(disk.wstring().c_str(), GetFileExInfoStandard, &info)) continue;
            if (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            const std::uint64_t size = ((std::uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
            if (size != e.size) continue;
            const std::wstring key = Lower(e.rel.wstring()) + L"|" + std::to_wstring(e.crc);
            if (!seen.insert(key).second) continue;
            candidates.push_back({ e.rel, size, e.crc });
            total += size;
        }
    }

    std::uint64_t done = 0;
    std::set<std::wstring> taken;
    for (const auto& c : candidates) {
        if (cancel && cancel->load()) {
            scan = LeftoverScan();
            scan.cancelled = true;
            return scan;
        }
        if (taken.count(Lower(c.rel.wstring()))) { done += c.size; continue; }
        const std::uint32_t crc = Crc32Of(root / c.rel, &done);
        if (progress && total > 0) progress->store((float)((double)done / (double)total));
        if (crc != c.crc) continue;
        taken.insert(Lower(c.rel.wstring()));
        scan.paths.push_back(c.rel);
        scan.sizes.push_back(c.size);
        scan.crcs.push_back(c.crc);
        scan.bytes += c.size;
    }
    scan.files = scan.paths.size();
    if (progress) progress->store(1.0f);
    return scan;
}

fs::path RemovedLeftoversFolder(const fs::path& root)
{
    return root / "NVO" / "RemovedLeftovers";
}

LeftoverRemoval RemoveLeftovers(const fs::path& root, const LeftoverScan& scan)
{
    LeftoverRemoval r;
    std::set<std::wstring> parents;
    const fs::path away = RemovedLeftoversFolder(root);
    std::error_code ec;
    for (size_t i = 0; i < scan.paths.size(); ++i) {
        const fs::path& rel = scan.paths[i];
        if (Forbidden(rel) || Protected(rel)) continue;
        const fs::path file = root / rel;

        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (!GetFileAttributesExW(file.wstring().c_str(), GetFileExInfoStandard, &info)) continue;
        const std::uint64_t size = ((std::uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
        if ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || i >= scan.sizes.size() || size != scan.sizes[i]
            || Crc32Of(file, nullptr) != scan.crcs[i]) {
            ++r.changed;
            continue;
        }

        const fs::path dest = away / rel;
        fs::create_directories(dest.parent_path(), ec);
        ec.clear();
        if (Move(file, dest)) {
            ++r.moved;
            r.bytes += size;
            for (fs::path p = rel.parent_path(); !p.empty(); p = p.parent_path()) parents.insert(p.wstring());
        }
        else if (r.firstFailure.empty()) {
            r.firstFailure = ToUtf8(rel) + ": " + LastErrorWords();
        }
    }
    std::vector<std::wstring> dirs(parents.begin(), parents.end());
    std::sort(dirs.begin(), dirs.end(), [](const std::wstring& a, const std::wstring& b) { return a.size() > b.size(); });
    for (const auto& d : dirs) {
        if (Lower(d) == L"data") continue;
        const fs::path dir = root / d;
        if (IsDirectory(dir) && DirectoryIsEmpty(dir)) RemoveDirectoryW(dir.wstring().c_str());
    }
    return r;
}
