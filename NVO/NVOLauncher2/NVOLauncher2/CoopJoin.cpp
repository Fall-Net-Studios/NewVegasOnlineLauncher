#include "CoopJoin.h"

#define NOMINMAX
#include <windows.h>
#include <wincrypt.h>
#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>

#pragma comment(lib, "advapi32.lib")

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::string Lower(std::string s)
{
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

bool SameName(const std::string& a, const std::string& b) { return _stricmp(a.c_str(), b.c_str()) == 0; }

bool Listed(const std::vector<std::string>& list, const std::string& name)
{
    for (const auto& n : list) if (SameName(n, name)) return true;
    return false;
}

std::string Text(const json& j, const char* key)
{
    auto it = j.find(key);
    return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

int Int(const json& j, const char* key, int fallback = 0)
{
    auto it = j.find(key);
    return (it != j.end() && it->is_number_integer()) ? it->get<int>() : fallback;
}

bool Bool(const json& j, const char* key)
{
    auto it = j.find(key);
    return it != j.end() && it->is_boolean() && it->get<bool>();
}

std::uint64_t Big(const json& j, const char* key)
{
    auto it = j.find(key);
    return (it != j.end() && it->is_number_unsigned()) ? it->get<std::uint64_t>() : 0;
}

const std::vector<std::string>& VanillaMasters()
{
    static const std::vector<std::string> masters = {
        "FalloutNV.esm", "DeadMoney.esm", "HonestHearts.esm", "OldWorldBlues.esm", "LonesomeRoad.esm",
        "GunRunnersArsenal.esm", "CaravanPack.esm", "ClassicPack.esm", "MercenaryPack.esm", "TribalPack.esm"
    };
    return masters;
}

const char* const kPrograms[] = { ".exe", ".bat", ".cmd", ".com", ".ps1", ".vbs", ".js", ".msi", ".scr", ".lnk",
                                  ".reg", ".hta", ".pif", ".cpl", ".jar", ".py", ".sh" };

std::string Extension(const std::string& path)
{
    const size_t slash = path.find_last_of('/');
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return std::string();
    return Lower(path.substr(dot));
}

std::string Utf8(const fs::path& p)
{
    const std::u8string u = p.generic_u8string();
    return std::string(reinterpret_cast<const char*>(u.data()), u.size());
}

fs::path FromUtf8(const std::string& s)
{
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

size_t WriteText(void* data, size_t size, size_t n, void* out)
{
    static_cast<std::string*>(out)->append(static_cast<char*>(data), size * n);
    return size * n;
}

bool UseCaFile(CURL* curl)
{
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return false;
    const fs::path ca = fs::path(exe).parent_path() / L"cacert.pem";
    std::error_code ec;
    if (!fs::exists(ca, ec)) return false;
    const std::string caUtf8 = ca.string();
    curl_easy_setopt(curl, CURLOPT_CAINFO, caUtf8.c_str());
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    return true;
}

}

bool ParseCoopList(const std::string& body, std::vector<CoopServerEntry>& out, std::string& why)
{
    out.clear();
    const json j = json::parse(body, nullptr, false);
    if (!j.is_object() || !j.contains("servers") || !j["servers"].is_array()) { why = "NV:O's co-op list could not be read."; return false; }
    for (const auto& s : j["servers"]) {
        if (!s.is_object()) continue;
        CoopServerEntry e;
        e.id = Text(s, "server_id");
        e.name = Text(s, "name");
        e.host = Text(s, "host");
        e.address = Text(s, "address");
        e.port = Int(s, "port");
        e.voicePort = Int(s, "voice_port");
        e.players = Int(s, "players");
        e.maxPlayers = Int(s, "max_players");
        e.protocol = Int(s, "protocol");
        e.password = Bool(s, "password");
        e.nvoContent = Bool(s, "nvo_content");
        e.hosted = Bool(s, "hosted");
        if (s.contains("reachable") && s["reachable"].is_boolean()) e.reachable = s["reachable"].get<bool>() ? 1 : 0;
        if (s.contains("mods") && s["mods"].is_object()) {
            e.plugins = Int(s["mods"], "plugins");
            e.files = Int(s["mods"], "files");
            e.bytes = Big(s["mods"], "bytes");
        }
        if (e.id.empty() || e.name.empty()) continue;
        out.push_back(e);
    }
    std::stable_sort(out.begin(), out.end(), [](const CoopServerEntry& a, const CoopServerEntry& b) {
        if (a.players != b.players) return a.players > b.players;
        return Lower(a.name) < Lower(b.name);
    });
    return true;
}

bool CoopManifestPathOk(const std::string& path)
{
    if (path.size() < 6 || path.size() > 245 || path.compare(0, 5, "Data/") != 0) return false;
    if (path.find('\\') != std::string::npos || path.find(':') != std::string::npos) return false;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t slash = path.find('/', start);
        const std::string part = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ') return false;
        for (unsigned char c : part) if (c < 32 || std::strchr("<>\"|?*", c)) return false;
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    const std::string ext = Extension(path);
    for (const char* bad : kPrograms) if (ext == bad) return false;
    return true;
}

bool ParseCoopManifest(const std::string& body, CoopManifest& out, std::string& why)
{
    out = CoopManifest();
    const json j = json::parse(body, nullptr, false);
    if (!j.is_object() || !j.contains("files") || !j["files"].is_array()) { why = "The host's server sent a list of mods that could not be read."; return false; }
    out.nvoContent = Bool(j, "nvo_content");
    std::set<std::string> seen;
    for (const auto& f : j["files"]) {
        if (!f.is_object()) { why = "The host's list of mods holds something that is not a file."; return false; }
        CoopFile file;
        file.path = Text(f, "path");
        file.size = Big(f, "size");
        file.sha256 = Lower(Text(f, "sha256"));
        if (!CoopManifestPathOk(file.path)) { why = "The host's server offered a file this launcher will not write: " + file.path.substr(0, 120); return false; }
        if (file.sha256.size() != 64 || file.sha256.find_first_not_of("0123456789abcdef") != std::string::npos) {
            why = "The host's server sent no proper hash for " + file.path.substr(0, 120) + ".";
            return false;
        }
        if (!seen.insert(Lower(file.path)).second) { why = "The host's server named " + file.path.substr(0, 120) + " twice."; return false; }
        out.bytes += file.size;
        out.files.push_back(file);
    }
    if (j.contains("load_order") && j["load_order"].is_array()) {
        for (const auto& p : j["load_order"]) {
            if (!p.is_string()) continue;
            const std::string name = p.get<std::string>();
            const std::string ext = Extension("Data/" + name);
            if (name.find('/') != std::string::npos || (ext != ".esp" && ext != ".esm") || !seen.count(Lower("Data/" + name))) {
                why = "The host's load order names " + name.substr(0, 120) + ", which it does not send.";
                return false;
            }
            if (!Listed(out.loadOrder, name)) out.loadOrder.push_back(name);
        }
    }
    return true;
}

std::vector<std::string> CoopManifestDlls(const CoopManifest& m)
{
    std::vector<std::string> out;
    for (const auto& f : m.files) if (Extension(f.path) == ".dll") out.push_back(f.path.substr(5));
    return out;
}

std::string CoopConsentKey(const std::string& serverId, const CoopManifest& m)
{
    std::vector<std::string> parts;
    for (const auto& f : m.files) if (Extension(f.path) == ".dll") parts.push_back(Lower(f.path) + "=" + f.sha256);
    std::sort(parts.begin(), parts.end());
    std::string all = serverId;
    for (const auto& p : parts) all += "|" + p;

    unsigned long long h = 1469598103934665603ULL;
    for (unsigned char c : all) { h ^= c; h *= 1099511628211ULL; }
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%s-%016llx", serverId.substr(0, 20).c_str(), h);
    return buf;
}

bool CoopManifestHasStewieIni(const CoopManifest& m)
{
    for (const auto& f : m.files) if (SameName(f.path, "Data/NVSE/Plugins/nvse_stewie_tweaks.ini")) return true;
    return false;
}

bool CoopPackFileWanted(const std::string& packPath, bool nvoContent)
{
    if (nvoContent) return true;
    const std::string p = Lower(packPath);
    if (p.find('/') == std::string::npos) return true;
    static const char* const kEngine[] = {
        "data/nvse/", "data/menus/prefabs/lstewieal/", "data/textures/lstewieal/", "data/uio/", "data/shaders/loose/",
    };
    for (const char* prefix : kEngine) {
        if (p.compare(0, std::strlen(prefix), prefix) != 0) continue;
        if (p.compare(0, 26, "data/nvse/plugins/scripts/") == 0) return false;
        if (p.compare(0, 30, "data/nvse/plugins/tweaks/inis/") == 0) return false;
        return true;
    }
    return false;
}

size_t PruneCoopPack(const fs::path& extracted, bool nvoContent)
{
    if (nvoContent) return 0;
    std::vector<fs::path> gone;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(extracted, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        const std::string rel = Utf8(fs::relative(it->path(), extracted, ec));
        if (!CoopPackFileWanted(rel, false)) gone.push_back(it->path());
    }
    size_t n = 0;
    for (const auto& p : gone) {
        SetFileAttributesW(p.wstring().c_str(), FILE_ATTRIBUTE_NORMAL);
        if (fs::remove(p, ec)) n++;
    }
    return n;
}

bool CoopPluginReady(const fs::path& dll)
{
    std::ifstream in(dll, std::ios::binary);
    if (!in) return false;
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return bytes.find("/api/coop/ticket") != std::string::npos;
}

std::vector<std::string> CoopHostDllsUnderPack(const fs::path& extracted, const CoopManifest& m)
{
    std::vector<std::string> under;
    std::error_code ec;
    for (const auto& f : m.files)
        if (Extension(f.path) == ".dll" && fs::exists(extracted / FromUtf8(f.path), ec)) under.push_back(f.path);
    return under;
}

std::vector<std::string> CoopPluginMasters(const fs::path& plugin)
{
    std::vector<std::string> masters;
    std::ifstream in(plugin, std::ios::binary);
    if (!in) return masters;
    char sig[4] = {};
    in.read(sig, 4);
    if (in.gcount() != 4 || std::memcmp(sig, "TES4", 4) != 0) return masters;
    std::uint32_t dataSize = 0;
    in.read(reinterpret_cast<char*>(&dataSize), 4);
    if (!in || dataSize == 0 || dataSize > (1u << 20)) return masters;
    in.seekg(16, std::ios::cur);
    std::vector<char> body(dataSize);
    in.read(body.data(), (std::streamsize)dataSize);
    if ((std::uint32_t)in.gcount() != dataSize) return masters;
    size_t i = 0;
    while (i + 6 <= body.size()) {
        std::uint16_t size = 0;
        std::memcpy(&size, body.data() + i + 4, sizeof(size));
        if (i + 6 + size > body.size()) break;
        if (std::memcmp(body.data() + i, "MAST", 4) == 0 && size > 0) {
            std::string name(body.data() + i + 6, size);
            while (!name.empty() && name.back() == '\0') name.pop_back();
            if (!name.empty()) masters.push_back(name);
        }
        i += 6 + size;
    }
    return masters;
}

std::vector<std::string> CoopNvoPlugins(const fs::path& dataFolder)
{
    std::vector<std::string> out;
    std::error_code ec;
    std::set<std::string> visiting;
    std::function<void(const std::string&)> add = [&](const std::string& name) {
        if (Listed(VanillaMasters(), name) || Listed(out, name) || !visiting.insert(Lower(name)).second) return;
        if (!fs::exists(dataFolder / name, ec)) return;
        for (const auto& master : CoopPluginMasters(dataFolder / name)) add(master);
        if (!Listed(out, name)) out.push_back(name);
    };
    add("NVOPlr.esp");
    auto it = std::find_if(out.begin(), out.end(), [](const std::string& n) { return SameName(n, "NVOPlr.esp"); });
    if (it != out.end() && it != out.begin()) { const std::string first = *it; out.erase(it); out.insert(out.begin(), first); }
    return out;
}

std::vector<std::string> CoopPluginList(const fs::path& dataFolder, bool nvoContent, const std::vector<std::string>& hostOrder)
{
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& name : VanillaMasters()) if (fs::exists(dataFolder / name, ec)) out.push_back(name);
    if (nvoContent) for (const auto& name : CoopNvoPlugins(dataFolder)) if (!Listed(out, name)) out.push_back(name);
    for (const auto& name : hostOrder) if (!Listed(out, name)) out.push_back(name);
    return out;
}

bool WriteCoopPluginList(const fs::path& target, const std::vector<std::string>& names)
{
    std::ofstream out(target, std::ios::out | std::ios::trunc | std::ios::binary);
    if (!out) return false;
    out << kCoopPluginsMarker << "\r\n";
    for (const auto& n : names) out << n << "\r\n";
    return (bool)out;
}

size_t DateCoopPlugins(const fs::path& dataFolder, const std::vector<std::string>& hostOrder)
{
    std::error_code ec;
    fs::file_time_type latest = fs::file_time_type::min();
    for (const auto& entry : fs::directory_iterator(dataFolder, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = Lower(entry.path().extension().string());
        if (ext != ".esp" && ext != ".esm") continue;
        if (Listed(hostOrder, Utf8(entry.path().filename()))) continue;
        const fs::file_time_type t = entry.last_write_time(ec);
        if (!ec && t > latest) latest = t;
    }
    const fs::file_time_type now = fs::file_time_type::clock::now();
    fs::file_time_type at = (latest > now ? latest : now) + std::chrono::minutes(1);
    size_t n = 0;
    for (const auto& name : hostOrder) {
        const fs::path p = dataFolder / FromUtf8(name);
        fs::last_write_time(p, at, ec);
        if (!ec) n++;
        at += std::chrono::minutes(1);
    }
    return n;
}

std::string CoopFileSha256(const fs::path& file)
{
    HANDLE f = CreateFileW(file.wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return "";
    HCRYPTPROV prov = 0;
    HCRYPTHASH hash = 0;
    std::string out;
    if (CryptAcquireContextW(&prov, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) && CryptCreateHash(prov, CALG_SHA_256, 0, 0, &hash)) {
        std::vector<BYTE> buf(1 << 16);
        DWORD got = 0;
        bool ok = true;
        while (ReadFile(f, buf.data(), (DWORD)buf.size(), &got, nullptr) && got > 0)
            if (!CryptHashData(hash, buf.data(), got, 0)) { ok = false; break; }
        BYTE digest[32];
        DWORD len = 32;
        if (ok && CryptGetHashParam(hash, HP_HASHVAL, digest, &len, 0)) {
            static const char* d = "0123456789abcdef";
            for (DWORD i = 0; i < len; ++i) { out += d[digest[i] >> 4]; out += d[digest[i] & 15]; }
        }
    }
    if (hash) CryptDestroyHash(hash);
    if (prov) CryptReleaseContext(prov, 0);
    CloseHandle(f);
    return out;
}

CoopReply CoopRequest(const std::string& method, const std::string& url, const std::string& jsonBody,
    const std::vector<std::string>& headers, long timeoutSeconds)
{
    CoopReply r;
    CURL* curl = curl_easy_init();
    if (!curl) return r;
    struct curl_slist* h = nullptr;
    if (method == "POST") h = curl_slist_append(h, "Content-Type: application/json");
    for (const auto& line : headers) h = curl_slist_append(h, line.c_str());
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    if (method == "POST") {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonBody.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)jsonBody.size());
    }
    if (h) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteText);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &r.body);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 6L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (url.rfind("https://", 0) == 0 && !UseCaFile(curl)) {
        if (h) curl_slist_free_all(h);
        curl_easy_cleanup(curl);
        r.body = "{\"message\":\"cacert.pem is missing beside the launcher.\"}";
        return r;
    }
    r.reached = curl_easy_perform(curl) == CURLE_OK;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &r.status);
    if (h) curl_slist_free_all(h);
    curl_easy_cleanup(curl);
    return r;
}

namespace {

struct DownloadState {
    FILE* file = nullptr;
    CURL* curl = nullptr;
    std::uint64_t written = 0;
    std::uint64_t limit = 0;
    bool resuming = false;
    bool checked = false;
    long refused = 0;
    bool tooMuch = false, diskFull = false;
    const std::function<void(std::uint64_t)>* progress = nullptr;
};

size_t WriteToFile(void* data, size_t size, size_t n, void* user)
{
    DownloadState* s = static_cast<DownloadState*>(user);
    const size_t bytes = size * n;
    if (!s->checked) {
        long status = 0;
        curl_easy_getinfo(s->curl, CURLINFO_RESPONSE_CODE, &status);
        if (status != (s->resuming ? 206 : 200)) { s->refused = status; return 0; }
        s->checked = true;
    }
    if (s->written + bytes > s->limit) { s->tooMuch = true; return 0; }
    const size_t put = fwrite(data, 1, bytes, s->file);
    s->written += put;
    if (put != bytes) s->diskFull = true;
    if (s->progress && *s->progress) (*s->progress)(s->written);
    return put;
}

}

CoopGot CoopDownloadFile(const std::string& url, const std::string& session, const CoopFile& file, const fs::path& into,
    const std::function<void(std::uint64_t)>& progress, std::string& why)
{
    std::error_code ec;
    fs::create_directories(into.parent_path(), ec);
    fs::path part = into;
    part += FromUtf8("." + file.sha256.substr(0, 12) + ".part");
    std::uint64_t have = 0;
    if (fs::exists(part, ec)) have = (std::uint64_t)fs::file_size(part, ec);
    if (ec || have > file.size) { fs::remove(part, ec); have = 0; }
    if (file.size == 0) {
        FILE* empty = nullptr;
        if (_wfopen_s(&empty, part.wstring().c_str(), L"wb") != 0 || !empty) { why = "could not write " + Utf8(part); return CoopGot::LocalError; }
        fclose(empty);
    }

    for (int pass = 0; have < file.size; ++pass) {
        if (pass == 2) { why = "the host's server would not go on from where it stopped"; return CoopGot::Stopped; }
        DownloadState s;
        s.limit = file.size;
        s.written = have;
        s.resuming = have > 0;
        s.progress = &progress;
        if (_wfopen_s(&s.file, part.wstring().c_str(), have ? L"ab" : L"wb") != 0 || !s.file) { why = "could not write " + Utf8(part); return CoopGot::LocalError; }
        CURL* curl = curl_easy_init();
        if (!curl) { fclose(s.file); why = "curl would not start"; return CoopGot::LocalError; }
        s.curl = curl;
        const std::string header = "X-Coop-Session: " + session;
        struct curl_slist* h = curl_slist_append(nullptr, header.c_str());
        curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, h);
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteToFile);
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &s);
        curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
        curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
        curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
        if (have) curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, (curl_off_t)have);
        const CURLcode rc = curl_easy_perform(curl);
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        curl_slist_free_all(h);
        curl_easy_cleanup(curl);
        fclose(s.file);

        if (status == 401) { why = "the host's server had forgotten this player"; return CoopGot::NoSession; }
        if (s.resuming && (status == 200 || (rc == CURLE_RANGE_ERROR && status / 100 == 2))) {
            fs::remove(part, ec);
            have = 0;
            continue;
        }
        if (s.diskFull) { why = "it could not be written here (is the drive full?)"; return CoopGot::LocalError; }
        if (s.tooMuch) { fs::remove(part, ec); why = "the host's server sent more than its size"; return CoopGot::Corrupt; }
        have = s.written;
        if (rc != CURLE_OK || have != file.size) {
            why = (status != 0 && status != 200 && status != 206) ? "the host's server answered " + std::to_string(status)
                : rc != CURLE_OK ? std::string(curl_easy_strerror(rc)) : std::string("it stopped short");
            return CoopGot::Stopped;
        }
    }
    if (CoopFileSha256(part) != file.sha256) {
        fs::remove(part, ec);
        why = "it did not match its hash";
        return CoopGot::Corrupt;
    }
    SetFileAttributesW(into.wstring().c_str(), FILE_ATTRIBUTE_NORMAL);
    fs::remove(into, ec);
    fs::rename(part, into, ec);
    if (ec) { why = "it could not be put in place"; return CoopGot::LocalError; }
    return CoopGot::Done;
}

std::vector<std::string> CoopAdoptOwnFiles(const fs::path& cache, const std::vector<CoopFile>& wanted,
    const std::vector<fs::path>& folders, const fs::path& skip, const std::function<void(const std::string&)>& status)
{
    std::vector<std::string> taken;
    std::map<std::string, std::vector<const CoopFile*>> byKey;
    for (const auto& f : wanted)
        if (f.size > 0) byKey[Lower(f.path.substr(f.path.find_last_of('/') + 1)) + "|" + std::to_string(f.size)].push_back(&f);
    if (byKey.empty()) return taken;
    auto lowerOf = [](const fs::path& p) { std::error_code e; return Lower(Utf8(fs::absolute(p, e).lexically_normal())); };
    const std::string skipAt = skip.empty() ? std::string() : lowerOf(skip);
    auto inside = [&](const std::string& p) { return !skipAt.empty() && (p == skipAt || p.rfind(skipAt + "/", 0) == 0); };
    std::set<std::string> done;
    for (const auto& folder : folders) {
        std::error_code ec;
        if (!fs::is_directory(folder, ec) || inside(lowerOf(folder))) continue;
        if (status) status("Looking for the host's mods in " + Utf8(folder) + "...");
        for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code e;
            if (it->is_directory(e)) {
                if (inside(lowerOf(it->path()))) it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(e)) continue;
            const std::uint64_t size = it->file_size(e);
            if (e) continue;
            const auto k = byKey.find(Lower(Utf8(it->path().filename())) + "|" + std::to_string(size));
            if (k == byKey.end()) continue;
            std::string sha;
            for (const CoopFile* f : k->second) {
                if (done.count(f->path)) continue;
                if (sha.empty()) {
                    if (status) status("Checking your copy of " + Utf8(it->path().filename()) + "...");
                    sha = CoopFileSha256(it->path());
                    if (sha.empty()) break;
                }
                if (sha != f->sha256) continue;
                const fs::path to = cache / FromUtf8(f->path);
                fs::path tmp = to;
                tmp += L".own";
                fs::create_directories(to.parent_path(), e);
                fs::copy_file(it->path(), tmp, fs::copy_options::overwrite_existing, e);
                if (!e) { SetFileAttributesW(to.wstring().c_str(), FILE_ATTRIBUTE_NORMAL); fs::remove(to, e); e.clear(); fs::rename(tmp, to, e); }
                if (e) { std::error_code r; fs::remove(tmp, r); continue; }
                done.insert(f->path);
                taken.push_back(f->path);
            }
        }
    }
    return taken;
}

bool CoopSameFiles(const CoopManifest& a, const CoopManifest& b)
{
    if (a.files.size() != b.files.size() || a.loadOrder != b.loadOrder) return false;
    auto sorted = [](const CoopManifest& m) {
        std::vector<std::string> v;
        for (const auto& f : m.files) v.push_back(f.path + "|" + std::to_string(f.size) + "|" + f.sha256);
        std::sort(v.begin(), v.end());
        return v;
    };
    return sorted(a) == sorted(b);
}

std::string CoopMessageOf(const std::string& body, const std::string& fallback)
{
    const json j = json::parse(body, nullptr, false);
    const std::string m = j.is_object() ? Text(j, "message") : std::string();
    return m.empty() ? fallback : m.substr(0, 300);
}

std::string CoopReasonOf(const std::string& body)
{
    const json j = json::parse(body, nullptr, false);
    return j.is_object() ? Text(j, "reason") : std::string();
}

std::string CoopSize(std::uint64_t bytes)
{
    char buf[32];
    if (bytes >= (1ULL << 30)) std::snprintf(buf, sizeof(buf), "%.1f GB", bytes / (double)(1ULL << 30));
    else std::snprintf(buf, sizeof(buf), "%llu MB", (unsigned long long)((bytes + (1ULL << 20) - 1) >> 20));
    return buf;
}
