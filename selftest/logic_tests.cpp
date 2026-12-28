#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#include "GameSetup.h"
#include "PackInstall.h"
#include "FalloutIniReference.h"
#include "CoopJoin.h"
#include <vector>

namespace fs = std::filesystem;

static int g_fail = 0, g_pass = 0;
#define EXPECT(cond, what) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s (line %d)\n", what, __LINE__); } } while (0)

static void Write(const fs::path& p, const std::string& s)
{
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << s;
}
static std::string Read(const fs::path& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static std::string ReferenceText()
{
    std::string s;
    for (int i = 0; i < kReferenceFalloutIniLines; ++i) s += std::string(kReferenceFalloutIni[i]) + "\r\n";
    return s;
}

static void PackTests(const fs::path& sandbox)
{
    std::printf("pack install and removal\n");
    const fs::path game = sandbox / "game";
    fs::remove_all(game);
    Write(game / "FalloutNV.exe", "game");
    Write(game / "Data" / "FalloutNV.esm", "master");
    Write(game / "Data" / "NVSE" / "Plugins" / "jip_nvse.dll", "player jip");
    Write(game / "Data" / "MyMod.esp", "player mod");
    Write(game / "Data" / "Textures" / "mine.dds", "player texture");
    Write(game / "Data" / "Music" / "Special" / "MainTitle.mp3", "vanilla music");

    const fs::path ex = game / "NVO" / "temp_extract";
    Write(ex / "Data" / "NVSE" / "Plugins" / "jip_nvse.dll", "pack jip");
    Write(ex / "Data" / "nvse" / "plugins" / "kNVSE.dll", "pack knvse");
    Write(ex / "Data" / "NVOPlr.esp", "pack plr");
    Write(ex / "Data" / "meshes" / "AnimGroupOverride" / "a" / "b.kf", "pack anim");
    Write(ex / "Data" / "Textures" / "new" / "z.dds", "pack tex");
    Write(ex / "Data" / "Music" / "Special" / "MainTitle.mp3", "pack music");
    Write(ex / "zlib1.dll", "pack zlib");
    Write(ex / "NVO" / "evil.txt", "should never land");
    SetFileAttributesW((ex / "Data" / "NVOPlr.esp").wstring().c_str(), FILE_ATTRIBUTE_READONLY);

    PackInstallResult in = InstallPack(ex, game);
    EXPECT(in.ok, "install succeeds");
    EXPECT(in.installed == 7, "seven files installed");
    EXPECT(in.setAside == 2, "two of the player's files set aside");
    EXPECT(in.skipped == 1, "the file under NVO is skipped");
    EXPECT(Read(game / "Data" / "NVSE" / "Plugins" / "jip_nvse.dll") == "pack jip", "pack jip in place");
    EXPECT(Read(game / "NVO" / "Originals" / "Data" / "NVSE" / "Plugins" / "jip_nvse.dll") == "player jip", "player jip set aside");
    EXPECT(Read(game / "Data" / "Music" / "Special" / "MainTitle.mp3") == "pack music", "pack music in place");
    EXPECT(!fs::exists(game / "NVO" / "evil.txt"), "nothing written into NVO from the pack");
    EXPECT(PackIsInstalled(game), "record exists");
    EXPECT(Read(game / "Data" / "MyMod.esp") == "player mod", "unrelated player file untouched");

    PackRemoveResult out = RemovePack(game);
    EXPECT(out.hadRecord, "removal found the record");
    EXPECT(out.failed == 0, "nothing failed to come out");
    EXPECT(out.removed == 7, "seven files removed");
    EXPECT(out.restored == 2, "two files restored");
    EXPECT(Read(game / "Data" / "NVSE" / "Plugins" / "jip_nvse.dll") == "player jip", "player jip back");
    EXPECT(Read(game / "Data" / "Music" / "Special" / "MainTitle.mp3") == "vanilla music", "vanilla music back");
    EXPECT(!fs::exists(game / "Data" / "NVOPlr.esp"), "read-only pack plugin removed");
    EXPECT(!fs::exists(game / "Data" / "NVSE" / "Plugins" / "kNVSE.dll"), "pack knvse removed");
    EXPECT(!fs::exists(game / "zlib1.dll"), "root file removed");
    EXPECT(!fs::exists(game / "Data" / "meshes"), "folders the pack made are gone");
    EXPECT(!fs::exists(game / "Data" / "Textures" / "new"), "new subfolder gone");
    EXPECT(Read(game / "Data" / "Textures" / "mine.dds") == "player texture", "player's folder and file stay");
    EXPECT(fs::exists(game / "Data" / "NVSE" / "Plugins"), "folders that were there before stay");
    EXPECT(!PackIsInstalled(game), "record gone");
    EXPECT(!fs::exists(game / "NVO" / "Originals"), "originals folder gone");
    EXPECT(Read(game / "Data" / "MyMod.esp") == "player mod", "unrelated player file still untouched");

    PackRemoveResult again = RemovePack(game);
    EXPECT(!again.hadRecord && again.removed == 0 && again.restored == 0, "removing twice does nothing");

    Write(game / "NVO" / "Originals" / "Data" / "MyMod.esp", "player mod");
    Write(game / "Data" / "MyMod.esp", "pack copy that replaced it");
    Write(game / "NVO" / "installed_files.txt", "");
    PackRemoveResult stranded = RemovePack(game);
    EXPECT(stranded.restored == 1, "set-aside file restored without a record line");
    EXPECT(Read(game / "Data" / "MyMod.esp") == "player mod", "player's own copy is back");

    fs::remove_all(ex);
    Write(ex / "Data" / "locked.bsa", "pack");
    PackInstallResult in2 = InstallPack(ex, game);
    EXPECT(in2.ok, "second install");
    HANDLE h = CreateFileW((game / "Data" / "locked.bsa").wstring().c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    PackRemoveResult locked = RemovePack(game);
    EXPECT(locked.failed == 1, "locked file reported");
    EXPECT(PackIsInstalled(game), "record kept for the locked file");
    CloseHandle(h);
    PackRemoveResult unlocked = RemovePack(game);
    EXPECT(unlocked.failed == 0 && unlocked.removed == 1, "removed on the next try");
    EXPECT(!PackIsInstalled(game), "record gone after the retry");

    fs::remove_all(ex);
    Write(ex / "Data" / "fine.esp", "pack");
    Write(ex / "Data" / "MyMod.esp" / "inside.txt", "pack wants a folder where a file is");
    PackInstallResult bad = InstallPack(ex, game);
    EXPECT(!bad.ok, "install refuses a folder where a file is");
    EXPECT(!fs::exists(game / "Data" / "fine.esp"), "what it had installed is taken back out");
    EXPECT(Read(game / "Data" / "MyMod.esp") == "player mod", "player's file untouched by the failed install");
    EXPECT(!PackIsInstalled(game), "no record left by a failed install");
}

static void LeftoverTests(const fs::path& sandbox, const fs::path& zip)
{
    std::printf("leftovers from older launchers\n");
    const fs::path game = sandbox / "game_left";
    fs::remove_all(game);
    Write(game / "Data" / "meshes" / "x" / "a.nif", "AAAA identical");
    Write(game / "Data" / "textures" / "b.dds", "BBBB identical");
    Write(game / "Data" / "NVSE" / "Plugins" / "c.dll", "CCCC identical");
    Write(game / "Data" / "sound" / "d.wav", "DDDD changed!!");
    Write(game / "Data" / "Music" / "Special" / "MainTitle.mp3", "MMMM identical");
    Write(game / "Data" / "meshes" / "x" / "players_own.nif", "not in the pack");
    std::atomic<float> progress{ 0.0f };
    std::atomic<bool> stop{ true };
    LeftoverScan stopped = FindLeftovers(game, { zip }, &progress, &stop);
    EXPECT(stopped.cancelled && stopped.files == 0, "a scan told to stop finds nothing and says it stopped");
    LeftoverScan scan = FindLeftovers(game, { zip, sandbox / "missing.zip" }, &progress);
    EXPECT(scan.packFound, "pack read");
    EXPECT(scan.files == 3, "three identical files found");
    EXPECT(progress.load() == 1.0f, "progress reaches the end");
    Write(game / "Data" / "NVSE" / "Plugins" / "c.dll", "CCCC the player's own");
    const LeftoverRemoval gone = RemoveLeftovers(game, scan);
    EXPECT(gone.moved == 2, "two moved");
    EXPECT(gone.changed == 1, "the one that changed since the scan is counted");
    EXPECT(Read(game / "Data" / "NVSE" / "Plugins" / "c.dll") == "CCCC the player's own", "the player's own copy stays");
    EXPECT(Read(RemovedLeftoversFolder(game) / "Data" / "meshes" / "x" / "a.nif") == "AAAA identical", "a removed file can still be had back");
    EXPECT(fs::exists(game / "Data" / "sound" / "d.wav"), "changed file stays");
    EXPECT(fs::exists(game / "Data" / "Music" / "Special" / "MainTitle.mp3"), "music stays");
    EXPECT(fs::exists(game / "Data" / "meshes" / "x" / "players_own.nif"), "player's own file stays");
    EXPECT(!fs::exists(game / "Data" / "textures"), "emptied folder removed");
    EXPECT(fs::exists(game / "Data" / "meshes" / "x"), "folder with the player's file stays");
    EXPECT(fs::exists(game / "Data"), "Data stays");
}

static void IniTests(const fs::path& sandbox)
{
    std::printf("Fallout.ini\n");
    const fs::path folder = sandbox / "mygames";
    fs::remove_all(folder);
    fs::create_directories(folder);

    IniCheck none = CheckFalloutIni(folder);
    EXPECT(!none.exists, "missing file seen as missing");
    std::string msg;
    EXPECT(ApplyRecommendedIni(msg, folder), "creates a missing file");
    EXPECT(Read(folder / "Fallout.ini") == ReferenceText(), "created file is the reference byte for byte");
    EXPECT(!fs::exists(folder / "Fallout.ini.nvo-backup"), "no backup of a file that was not there");
    EXPECT(CheckFalloutIni(folder).differences == 0, "no differences after creating");

    std::string t = ReferenceText();
    auto set = [&](const std::string& from, const std::string& to) { const size_t at = t.find(from); if (at != std::string::npos) t.replace(at, from.size(), to); };
    set("bUseThreadedAI=0", "bUseThreadedAI=1\r\niNumHWThreads=2");
    set("uGridsToLoad=5", "uGridsToLoad=7");
    set("fDefaultFOV=75.0000", "fDefaultFOV=90.0000");
    set("sLanguage=ENGLISH", "sLanguage=GERMAN");
    set("sFontFile_1=Textures\\Fonts\\Glow_Monofonto_Large.fnt", "sFontFile_1=Textures\\Fonts\\Cyrillic_Large.fnt");
    set("fGlobalTimeMultiplier=1.0000", "fGlobalTimeMultiplier=1.0");
    set("bAlwaysRunByDefault=1", "bAlwaysRunByDefault=0");
    Write(folder / "Fallout.ini", t);
    SetFileAttributesW((folder / "Fallout.ini").wstring().c_str(), FILE_ATTRIBUTE_READONLY);

    IniCheck c = CheckFalloutIni(folder);
    EXPECT(c.exists && c.readable, "file read");
    EXPECT(c.differences == 3, "exactly the three tweaks count");
    for (const auto& l : c.lines) std::printf("    %s\n", l.c_str());

    EXPECT(ApplyRecommendedIni(msg, folder), "apply succeeds");
    std::printf("    %s\n", msg.c_str());
    const std::string after = Read(folder / "Fallout.ini");
    EXPECT(after.find("bUseThreadedAI=0") != std::string::npos, "threaded AI back to 0");
    EXPECT(after.find("iNumHWThreads") == std::string::npos, "added tweak gone");
    EXPECT(after.find("uGridsToLoad=5") != std::string::npos, "grids back to 5");
    EXPECT(after.find("fDefaultFOV=90.0000") != std::string::npos, "player's field of view kept");
    EXPECT(after.find("sLanguage=GERMAN") != std::string::npos, "language kept");
    EXPECT(after.find("Cyrillic_Large.fnt") != std::string::npos, "font kept");
    EXPECT(after.find("bAlwaysRunByDefault=0") != std::string::npos, "controls kept");
    EXPECT(Read(folder / "Fallout.ini.nvo-backup") == t, "backup is the player's file");
    EXPECT((GetFileAttributesW((folder / "Fallout.ini").wstring().c_str()) & FILE_ATTRIBUTE_READONLY) != 0, "read-only put back");
    EXPECT(CheckFalloutIni(folder).differences == 0, "no differences after applying");

    SetFileAttributesW((folder / "Fallout.ini").wstring().c_str(), FILE_ATTRIBUTE_NORMAL);
    Write(folder / "Fallout.ini", t);
    EXPECT(ApplyRecommendedIni(msg, folder), "second apply");
    EXPECT(Read(folder / "Fallout.ini.nvo-backup") == t, "first backup untouched");
    int dated = 0;
    for (const auto& e : fs::directory_iterator(folder)) if (e.path().filename().string().rfind("Fallout.ini.nvo-backup-", 0) == 0) ++dated;
    EXPECT(dated == 1, "one dated backup");

    EXPECT(ReferenceIniStamp() == ReferenceIniStamp() && ReferenceIniStamp().size() == 16, "stamp is stable");
}

static std::string Tes4(const std::vector<std::string>& masters)
{
    std::string body;
    auto sub = [&](const char* tag, const std::string& data) {
        body += tag;
        const unsigned short n = (unsigned short)data.size();
        body += (char)(n & 0xFF);
        body += (char)(n >> 8);
        body += data;
    };
    sub("HEDR", std::string(12, '\0'));
    for (const auto& m : masters) { sub("MAST", m + std::string(1, '\0')); sub("DATA", std::string(8, '\0')); }
    std::string rec = "TES4";
    const unsigned int size = (unsigned int)body.size();
    for (int i = 0; i < 4; ++i) rec += (char)((size >> (8 * i)) & 0xFF);
    rec += std::string(16, '\0');
    return rec + body;
}

static void CoopTests(const fs::path& sandbox)
{
    std::printf("co-op servers\n");
    const std::string sha = std::string(64, 'a');

    for (const char* good : { "Data/MyMod.esp", "Data/meshes/x/y.nif", "Data/NVSE/Plugins/thing.dll", "Data/Sound/a b.ogg" })
        EXPECT(CoopManifestPathOk(good), good);
    for (const char* bad : { "MyMod.esp", "Data/../x.esp", "Data/a/../../b", "Data\\x.esp", "Data/C:/x", "Data/x.exe", "Data/x.BAT",
                             "Data/dir./x", "Data/x.esp ", "Data//x", "Data/a?b", "data/x.esp", "Data/", "/Data/x" })
        EXPECT(!CoopManifestPathOk(bad), bad);

    CoopManifest m;
    std::string why;
    const std::string good = "{\"nvo_content\":false,\"load_order\":[\"B.esp\",\"A.esm\"],\"files\":["
        "{\"path\":\"Data/A.esm\",\"size\":3,\"sha256\":\"" + sha + "\"},"
        "{\"path\":\"Data/B.esp\",\"size\":5,\"sha256\":\"" + std::string(64, 'b') + "\"},"
        "{\"path\":\"Data/NVSE/Plugins/hook.dll\",\"size\":7,\"sha256\":\"" + std::string(64, 'c') + "\"}]}";
    EXPECT(ParseCoopManifest(good, m, why) && m.files.size() == 3 && m.bytes == 15 && m.loadOrder.size() == 2 && m.loadOrder[0] == "B.esp",
           "a good manifest is read, order and all");
    EXPECT(CoopManifestDlls(m).size() == 1 && CoopManifestDlls(m)[0] == "NVSE/Plugins/hook.dll", "its libraries are found by name");
    const std::string key = CoopConsentKey("CS_x", m);
    CoopManifest m2 = m;
    m2.files[2].sha256 = std::string(64, 'd');
    EXPECT(CoopConsentKey("CS_x", m2) != key, "a changed library asks again");
    m2 = m;
    m2.files[0].sha256 = std::string(64, 'e');
    EXPECT(CoopConsentKey("CS_x", m2) == key, "a changed plugin does not");
    EXPECT(!ParseCoopManifest("{\"files\":[{\"path\":\"Data/../evil.dll\",\"size\":1,\"sha256\":\"" + sha + "\"}]}", m, why), "a path that climbs out is refused");
    EXPECT(!ParseCoopManifest("{\"files\":[{\"path\":\"Data/x.esp\",\"size\":1,\"sha256\":\"nothash\"}]}", m, why), "a missing hash is refused");
    EXPECT(!ParseCoopManifest("{\"load_order\":[\"Ghost.esp\"],\"files\":[]}", m, why), "a load order naming what is not sent is refused");
    EXPECT(!ParseCoopManifest("{\"files\":[{\"path\":\"Data/x.esp\",\"size\":1,\"sha256\":\"" + sha + "\"},{\"path\":\"Data/X.ESP\",\"size\":1,\"sha256\":\"" + sha + "\"}]}", m, why),
           "the same file twice is refused");

    std::vector<CoopServerEntry> list;
    EXPECT(ParseCoopList("{\"servers\":[{\"server_id\":\"CS_a\",\"name\":\"Quiet\",\"players\":1,\"max_players\":4},"
        "{\"server_id\":\"CS_b\",\"name\":\"Busy\",\"players\":9,\"max_players\":20,\"password\":true,\"mods\":{\"plugins\":3,\"files\":40,\"bytes\":1000}}]}", list, why)
        && list.size() == 2 && list[0].name == "Busy" && list[0].password && list[0].plugins == 3, "the list is read, the busiest first");

    EXPECT(CoopPackFileWanted("Data/NVSE/Plugins/NVOPh2.dll", false) && CoopPackFileWanted("libcurl.dll", false)
        && CoopPackFileWanted("Data/menus/prefabs/lStewieAl/x.xml", false), "the plugin, its libraries and their menus go in");
    EXPECT(!CoopPackFileWanted("Data/NVOPlr.esp", false) && !CoopPackFileWanted("Data/meshes/x.nif", false)
        && !CoopPackFileWanted("Data/NVSE/Plugins/scripts/gr_TNW.txt", false), "NV:O's plugins, models and scripts stay out");
    EXPECT(!CoopPackFileWanted("Data/NVSE/Plugins/tweaks/inis/TNW_TitansSettings.ini", false)
        && CoopPackFileWanted("Data/NVSE/Plugins/tweaks/MenuConfig/AllTweaks.json", false),
        "so do the per-mod Stewie settings, but not Stewie's own");
    EXPECT(CoopPackFileWanted("Data/NVOPlr.esp", true), "all of it with NV:O's content on");
    const fs::path ex = sandbox / "coop_extract";
    fs::remove_all(ex);
    Write(ex / "Data" / "NVSE" / "Plugins" / "NVOPh2.dll", "plugin");
    Write(ex / "Data" / "NVOPlr.esp", "plr");
    Write(ex / "Data" / "meshes" / "a.nif", "mesh");
    Write(ex / "zlib1.dll", "zlib");
    EXPECT(PruneCoopPack(ex, false) == 2 && fs::exists(ex / "Data" / "NVSE" / "Plugins" / "NVOPh2.dll") && fs::exists(ex / "zlib1.dll")
        && !fs::exists(ex / "Data" / "NVOPlr.esp"), "the pack is pruned to the plugin's part");

    EXPECT(!CoopPluginReady(ex / "Data" / "NVSE" / "Plugins" / "NVOPh2.dll"), "a plugin from before co-op is not ready for it");
    Write(ex / "Data" / "NVSE" / "Plugins" / "NVOPh2.dll", std::string("MZ...") + "/api/coop/ticket" + "...");
    EXPECT(CoopPluginReady(ex / "Data" / "NVSE" / "Plugins" / "NVOPh2.dll"), "one that asks NV:O for co-op tickets is");
    EXPECT(!CoopPluginReady(ex / "nothing.dll"), "and no plugin at all is not");
    CoopManifest over;
    over.files.push_back({ "Data/NVSE/Plugins/host_hook.dll", 1, std::string(64, 'a') });
    EXPECT(CoopHostDllsUnderPack(ex, over).empty(), "a host library of its own is fine");
    over.files.push_back({ "Data/nvse/plugins/nvoph2.DLL", 1, std::string(64, 'b') });
    const std::vector<std::string> under = CoopHostDllsUnderPack(ex, over);
    EXPECT(under.size() == 1 && under[0] == "Data/nvse/plugins/nvoph2.DLL", "one on top of NV:O's plugin is found (to leave out), whatever its case");

    const fs::path own = sandbox / "coop_own";
    fs::remove_all(own);
    Write(own / "mods" / "Frontier" / "Frontier.esm", "frontier esm");
    Write(own / "mods" / "Other" / "textures" / "a.dds", "not the host's");
    Write(own / "skip" / "Hidden.esp", "hidden esp");
    const fs::path ownCache = sandbox / "coop_own_cache";
    fs::remove_all(ownCache);
    const std::vector<CoopFile> wanted = {
        { "Data/Frontier.esm", 12, CoopFileSha256(own / "mods" / "Frontier" / "Frontier.esm") },
        { "Data/textures/a.dds", 14, std::string(64, 'c') },
        { "Data/Hidden.esp", 10, CoopFileSha256(own / "skip" / "Hidden.esp") },
    };
    const std::vector<std::string> took = CoopAdoptOwnFiles(ownCache, wanted, { own }, own / "skip", nullptr);
    EXPECT(took.size() == 1 && took[0] == "Data/Frontier.esm" && CoopFileSha256(ownCache / "Data" / "Frontier.esm") == wanted[0].sha256,
        "a copy of the host's file the player has is taken; same name and size with other bytes is not, nor one in the skipped folder");
    CoopManifest sameA, sameB;
    sameA.files = wanted;
    sameB.files = { wanted[2], wanted[0], wanted[1] };
    sameA.loadOrder = sameB.loadOrder = { "Frontier.esm" };
    EXPECT(CoopSameFiles(sameA, sameB), "the same files in another order are the same mods");
    sameB.files[0].sha256 = std::string(64, 'd');
    EXPECT(!CoopSameFiles(sameA, sameB), "one file changed is not");

    const fs::path data = sandbox / "coop_data";
    fs::remove_all(data);
    Write(data / "FalloutNV.esm", Tes4({}));
    Write(data / "DeadMoney.esm", Tes4({ "FalloutNV.esm" }));
    Write(data / "NVOPlr.esp", Tes4({ "FalloutNV.esm", "Titans of The New West.esp", "NVOVendors.esp" }));
    Write(data / "Titans of The New West.esp", Tes4({ "FalloutNV.esm" }));
    Write(data / "NVOVendors.esp", Tes4({ "FalloutNV.esm", "NVOPlr.esp" }));
    Write(data / "NVOPerks.esp", Tes4({ "NVOPlr.esp" }));
    Write(data / "Host.esp", Tes4({ "FalloutNV.esm" }));
    Write(data / "HostMaster.esm", Tes4({ "FalloutNV.esm" }));
    const std::vector<std::string> nvo = CoopNvoPlugins(data);
    EXPECT(nvo.size() == 3 && nvo[0] == "NVOPlr.esp", "NVOPlr.esp and its masters, and not NVOPerks.esp");
    const std::vector<std::string> all = CoopPluginList(data, true, { "HostMaster.esm", "Host.esp" });
    EXPECT(all.size() == 7 && all[0] == "FalloutNV.esm" && all[1] == "DeadMoney.esm" && all[5] == "HostMaster.esm" && all[6] == "Host.esp",
           "the game's, NV:O's, then the host's in its order");
    const std::vector<std::string> bare = CoopPluginList(data, false, { "Host.esp" });
    EXPECT(bare.size() == 3 && bare[2] == "Host.esp", "without NV:O's content, only the game's and the host's");
    const fs::path pluginsTxt = sandbox / "coop_plugins.txt";
    EXPECT(WriteCoopPluginList(pluginsTxt, bare) && Read(pluginsTxt).rfind(kCoopPluginsMarker, 0) == 0
        && Read(pluginsTxt).find("Host.esp") != std::string::npos, "plugins.txt is written with the marker first");
    EXPECT(DateCoopPlugins(data, { "HostMaster.esm", "Host.esp" }) == 2
        && fs::last_write_time(data / "Host.esp") > fs::last_write_time(data / "HostMaster.esm")
        && fs::last_write_time(data / "HostMaster.esm") > fs::last_write_time(data / "NVOPlr.esp"), "the host's plugins are dated last, in its order");
    EXPECT(CoopPluginMasters(data / "NVOVendors.esp").size() == 2, "masters are read from a plugin's header");

    Write(sandbox / "coop_abc.txt", "abc");
    EXPECT(CoopFileSha256(sandbox / "coop_abc.txt") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 of a file");
    EXPECT(CoopMessageOf("{\"ok\":false,\"message\":\"Wrong password.\"}", "x") == "Wrong password." && CoopReasonOf("{\"reason\":\"full\"}") == "full",
           "a refusal's words and reason are read");
}

static void RealGameReadOnly(const fs::path& real)
{
    std::printf("the real game folder, read only\n");
    if (!fs::exists(real / "FalloutNV.exe")) {
        std::printf("    no game folder was found on this PC, so this part is skipped\n");
        return;
    }
    XnvseCheck x = CheckXnvse(real);
    std::printf("    xNVSE: loader=%d dll=%d version=%s tooOld=%d\n", x.loader, x.dll, x.version.c_str(), x.tooOld);
    EXPECT(!x.dll || !x.version.empty(), "a version is read from nvse_1_4.dll when it is there");
    const LargeAddress laa = CheckLargeAddress(real);
    std::printf("    FalloutNV.exe: %s, patcher %s\n", laa == LargeAddress::Patched ? "4GB patched" : laa == LargeAddress::NotPatched ? "not patched" : "unreadable",
        FindPatcher(real).empty() ? "not there" : "there");
    EXPECT(laa != LargeAddress::Unknown, "the real FalloutNV.exe header is read");
    IniCheck own = CheckFalloutIni();
    std::printf("    own Fallout.ini: exists=%d differences=%zu at %s\n", own.exists, own.differences, own.path.string().c_str());
    EXPECT(!own.exists || own.readable, "this PC's own Fallout.ini can be read");
    std::printf("    FalloutPrefs.ini: %s\n", PrefsIniExists() ? "there" : "not there");

    std::vector<fs::path> packs = { real / "NVO" / "NVO_1.zip", real / "NVO" / "NVO_1_test.zip" };
    std::atomic<float> progress{ 0.0f };
    const DWORD t0 = GetTickCount();
    LeftoverScan scan = FindLeftovers(real, packs, &progress);
    std::printf("    leftovers in the real folder: %zu files, %.1f MB, found in %lu ms\n", scan.files, scan.bytes / 1048576.0, GetTickCount() - t0);
    if (fs::exists(packs[0]) || fs::exists(packs[1])) EXPECT(scan.packFound, "the cached packs were read");
    else std::printf("    (no cached pack in NVO to compare with)\n");
}

int main(int argc, char** argv)
{
    if (argc < 4) return 2;
    const fs::path sandbox = argv[1];
    const fs::path real = argv[2];
    const fs::path zip = argv[3];
    PackTests(sandbox);
    LeftoverTests(sandbox, zip);
    IniTests(sandbox);
    CoopTests(sandbox);
    {
        const fs::path g = sandbox / "unpatched";
        fs::create_directories(g);
        auto header = [](bool large) {
            std::string pe(4096, '\0');
            pe[0] = 'M'; pe[1] = 'Z'; pe[0x3C] = 0x40;
            pe[0x40] = 'P'; pe[0x41] = 'E';
            pe[0x44] = 0x4C; pe[0x45] = 0x01;
            pe[0x56] = (char)(0x02 | (large ? 0x20 : 0)); pe[0x57] = 0x01;
            return pe;
        };
        Write(g / "FalloutNV.exe", header(false));
        EXPECT(CheckLargeAddress(g) == LargeAddress::NotPatched, "an exe without the mark is seen as unpatched");
        Write(g / "FalloutNV.exe", header(true));
        EXPECT(CheckLargeAddress(g) == LargeAddress::Patched, "an exe with the mark is seen as patched");
        EXPECT(CheckLargeAddress(sandbox / "nowhere") == LargeAddress::Unknown, "a missing exe is unknown");
        EXPECT(!CheckXnvse(g).ok(), "no xNVSE in an empty folder");
    }
    RealGameReadOnly(real);
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
