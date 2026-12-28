import hashlib
import http.server
import io
import os
import re
import shutil
import socketserver
import struct
import subprocess
import sys
import tempfile
import threading
import time
import winreg
import zipfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
SRC = os.path.join(REPO, "NVOLauncher2")
IMGUI = os.path.join(REPO, "ImGui")
ASSETS = os.path.join(REPO, "x64", "Release")
WORK = os.path.join(tempfile.gettempdir(), "nvo_launcher_selftest")
VCPKG = r"C:\tools\vcpkg\installed\x64-windows"
PORT = 38571

WEBVIEW2 = os.path.join(REPO, "packages", "Microsoft.Web.WebView2.1.0.4129.50", "build", "native")
FLAGS = ('/nologo /std:c++20 /permissive- /sdl /W3 /EHsc /DUNICODE /D_UNICODE /DNDEBUG /D_CONSOLE /MD /O2 /Zc:__cplusplus '
         '/I"%s" /I"%s\\include" /I"%s\\include"' % (REPO, VCPKG, WEBVIEW2))
LIBS = ('"%s\\x64\\WebView2LoaderStatic.lib" version.lib "%s\\lib\\libcurl.lib" d3d11.lib d3dcompiler.lib dxgi.lib dwmapi.lib version.lib '
        "kernel32.lib user32.lib gdi32.lib winspool.lib comdlg32.lib advapi32.lib shell32.lib ole32.lib oleaut32.lib uuid.lib") % (WEBVIEW2, VCPKG)

failures = []


def check(cond, what):
    print(("  ok    " if cond else "  FAIL  ") + what)
    if not cond:
        failures.append(what)


def vcvars():
    for base in (os.environ.get("ProgramFiles(x86)", ""), os.environ.get("ProgramFiles", "")):
        vswhere = os.path.join(base, "Microsoft Visual Studio", "Installer", "vswhere.exe")
        if not os.path.exists(vswhere):
            continue
        out = subprocess.run([vswhere, "-latest", "-prerelease", "-products", "*", "-property", "installationPath"],
                             capture_output=True, text=True, errors="replace").stdout.strip().splitlines()
        if out:
            path = os.path.join(out[0].strip(), "VC", "Auxiliary", "Build", "vcvars64.bat")
            if os.path.exists(path):
                return path
    sys.exit("Visual Studio's vcvars64.bat was not found.")


def run(setup, line):
    os.makedirs(WORK, exist_ok=True)
    bat = os.path.join(WORK, "_run.bat")
    with open(bat, "w", newline="\r\n") as f:
        f.write('@echo off\ncall "%s" >nul 2>nul\nset VSLANG=1033\n%s\nexit /b %%ERRORLEVEL%%\n' % (setup, line))
    p = subprocess.run(["cmd", "/c", bat], capture_output=True, text=True, errors="replace")
    text = "\n".join(l for l in ((p.stdout or "") + (p.stderr or "")).splitlines()
                     if l.strip() and not re.fullmatch(r"[\w.]+\.c(pp)?", l.strip()) and l.strip() != "Generating Code...")
    return p.returncode, text


def compile_objects(setup, sources, obj, extra=""):
    os.makedirs(obj, exist_ok=True)
    code, text = run(setup, 'cl %s %s /c /Fo"%s\\\\" %s' % (FLAGS, extra, obj, " ".join('"%s"' % s for s in sources)))
    if text:
        print(text)
    if code != 0:
        sys.exit("did not compile")
    return [os.path.join(obj, os.path.splitext(os.path.basename(s))[0] + ".obj") for s in sources]


def imgui_objects(setup, with_win32):
    names = ["imgui.cpp", "imgui_draw.cpp", "imgui_widgets.cpp", "imgui_tables.cpp", "imgui_impl_dx11.cpp", "imgui_impl_win32.cpp"]
    obj = os.path.join(WORK, "obj_imgui")
    want = [os.path.join(obj, os.path.splitext(n)[0] + ".obj") for n in names]
    if any(not os.path.exists(o) for o in want):
        compile_objects(setup, [os.path.join(IMGUI, n) for n in names], obj)
    return want if with_win32 else want[:-1]


def link(setup, objs, exe, libs=LIBS):
    code, text = run(setup, 'link /nologo /SUBSYSTEM:CONSOLE /OUT:"%s" %s %s' % (exe, " ".join('"%s"' % o for o in objs), libs))
    if code != 0:
        print(text)
        sys.exit("did not link")
    return exe


def to_png(raw, png):
    data = open(raw, "rb").read()
    w, h = struct.unpack_from("<II", data, 0)
    px = data[8:]
    rows = b"".join(b"\x00" + px[y * w * 4:(y + 1) * w * 4] for y in range(h))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    with open(png, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(rows, 6)) + chunk(b"IEND", b""))


def read16(path):
    raw = open(path, "rb").read()
    return raw[2:].decode("utf-16-le").replace("\r\n", "\n") if raw[:2] == b"\xff\xfe" else raw.decode("utf-8-sig").replace("\r\n", "\n")


def write16(path, text):
    open(path, "wb").write(b"\xff\xfe" + text.replace("\n", "\r\n").encode("utf-16-le"))


def game_folder():
    def is_game(p):
        return p and os.path.exists(os.path.join(p, "FalloutNV.exe"))
    if is_game(os.environ.get("NVO_GAME", "")):
        return os.environ["NVO_GAME"]
    prefs = os.path.join(ASSETS, "NVOPrefs.ini")
    if os.path.exists(prefs):
        m = re.search(r"(?im)^\s*FNVRoot\s*=\s*(.+?)\s*$", open(prefs, encoding="utf-8", errors="replace").read())
        if m and is_game(m.group(1)):
            return m.group(1)
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam") as k:
            steam = winreg.QueryValueEx(k, "SteamPath")[0]
        vdf = open(os.path.join(steam, "steamapps", "libraryfolders.vdf"), encoding="utf-8", errors="replace").read()
        for lib in [steam] + [p.replace("\\\\", "\\") for p in re.findall(r'"path"\s+"([^"]+)"', vdf)]:
            p = os.path.join(lib, "steamapps", "common", "Fallout New Vegas")
            if is_game(p):
                return p
    except OSError:
        pass
    return ""


def reference_ini():
    text = read16(os.path.join(SRC, "FalloutIniReference.h"))
    body = text.split("kReferenceFalloutIni[] = {", 1)[1].split("\n};", 1)[0]
    lines = [bytes(m, "ascii").decode("unicode_escape") for m in re.findall(r'^\s*"((?:[^"\\]|\\.)*)",?\s*$', body, re.M)]
    return "".join(l + "\r\n" for l in lines)


SCENES = {}
for _t, _n in ((0, "robco"), (1, "classic"), (2, "modern")):
    for _scene, _secs in (("boot", 1.2), ("terms", 2.5), ("folder", 2.5), ("login", 3.0), ("waiting", 2.0), ("dash", 4.0),
                          ("prompt", 4.0), ("launching", 3.0), ("playing", 3.0), ("blocked", 4.0), ("full", 4.0),
                          ("coop", 4.0), ("coop_empty", 4.0), ("coop_password", 4.0), ("coop_dlls", 4.0),
                          ("fallnet_login", 3.0), ("fallnet_signup", 3.0)):
        SCENES["%s_%s" % (_n, _scene)] = (_t, _scene, _secs, 1920, 1080, None)
    SCENES[_n + "_small"] = (_t, "dash", 4.0, 1366, 768, None)
    for _scene, _secs in (("dash", 4.0), ("login", 3.0), ("old", 2.0), ("pack", 3.0), ("coop_missing", 4.0)):
        SCENES["%s_nexus_%s" % (_n, _scene)] = (_t, "nexus_" + _scene, _secs, 1920, 1080, None)
for _page in (1, 2, 3, 4):
    SCENES["modern_page%d" % _page] = (2, "dash", 3.0, 1920, 1080, (42, 120 + _page * 72 + 36))
SCENES["modern_big"] = (2, "dash", 4.0, 2560, 1440, None)
for _t, _n in ((0, "robco"), (1, "classic"), (2, "modern")):
    for _name, _scene in (("settings", "dash@settings"), ("settings_player", "dash@settings:Player interface"),
                          ("settings_graphics", "dash@settings:Graphics"), ("settings_security", "dash@settings:Security & Privacy"),
                          ("settings_voice", "dash@settings:Voice chat"), ("settings_files", "dash@settings:Game files"),
                          ("logs", "dash@logs"), ("map", "dash@map"), ("factions", "dash@factions"), ("map_offline", "dash@map+offline"),
                          ("moderation", "dash@moderation+mod"), ("moderation_tabs", "dash+mod"),
                          ("playing_settings", "playing@settings"), ("bigtext", "dash+big"),
                          ("bigtext_settings", "dash@settings+big"), ("still", "dash+still")):
        SCENES["%s_%s" % (_n, _name)] = (_t, _scene, 4.0, 1920, 1080, None)
    SCENES[_n + "_small_settings"] = (_t, "dash@settings:Player interface", 4.0, 1366, 768, None)
SCENES["modern_nexus_page3"] = (2, "nexus_dash", 3.0, 1920, 1080, (42, 120 + 3 * 72 + 36))
SCENES["classic_open_setup"] = (1, "dash", 4.0, 1920, 1080, (100, 328, 2.5))


def pictures(setup):
    print("pictures of every screen")
    objs = imgui_objects(setup, False) + compile_objects(setup, [os.path.join(SRC, "LauncherScreens.cpp"), os.path.join(SRC, "LauncherSettings.cpp"), os.path.join(HERE, "preview.cpp")],
                                                          os.path.join(WORK, "obj_preview"), '/I"%s"' % SRC)
    exe = link(setup, objs, os.path.join(WORK, "preview.exe"), "d3d11.lib d3dcompiler.lib dxgi.lib user32.lib gdi32.lib winmm.lib kernel32.lib")
    out = os.path.join(WORK, "pictures")
    os.makedirs(out, exist_ok=True)
    env = dict(os.environ, NVO_SELFTEST_ASSETS=ASSETS)
    for name, (theme, scene, secs, w, h, click) in SCENES.items():
        raw = os.path.join(out, name + ".rgba")
        s = max(0.7, min(2.5, min(w / 1920.0, h / 1080.0)))
        args = [exe, str(theme), scene, str(secs), str(w), str(h), raw, "-1000", "-1000"]
        if click:
            args += [str(click[0] * s), str(click[1] * s)] + ([str(click[2])] if len(click) > 2 else [])
        p = subprocess.run(args, capture_output=True, text=True, timeout=120, env=env)
        check(p.returncode == 0 and os.path.exists(raw), "drew " + name)
        if os.path.exists(raw):
            to_png(raw, os.path.join(out, name + ".png"))
            os.remove(raw)
    print("  pictures are in " + out)


def logic(setup):
    print("the logic, on folders made for it")
    sandbox = os.path.join(WORK, "logic")
    if os.path.exists(sandbox):
        shutil.rmtree(sandbox, onerror=lambda f, p, _: (os.chmod(p, 0o666), f(p)))
    os.makedirs(sandbox)
    zpath = os.path.join(sandbox, "pack.zip")
    with zipfile.ZipFile(zpath, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("Data/meshes/x/a.nif", "AAAA identical")
        z.writestr("Data/textures/b.dds", "BBBB identical")
        z.writestr("Data/NVSE/Plugins/c.dll", "CCCC identical")
        z.writestr("Data/sound/d.wav", "DDDD original")
        z.writestr("Data/Music/Special/MainTitle.mp3", "MMMM identical")
        z.writestr("Data/meshes/", "")
    objs = compile_objects(setup, [os.path.join(HERE, "logic_tests.cpp"), os.path.join(SRC, "GameSetup.cpp"), os.path.join(SRC, "PackInstall.cpp"),
                                   os.path.join(SRC, "CoopJoin.cpp")],
                           os.path.join(WORK, "obj_logic"), '/I"%s"' % SRC)
    exe = link(setup, objs, os.path.join(WORK, "logic_tests.exe"))
    p = subprocess.run([exe, sandbox, game_folder() or sandbox, zpath], capture_output=True, text=True, timeout=900)
    print("\n".join("  " + l for l in (p.stdout + p.stderr).strip().splitlines()))
    check(p.returncode == 0, "the logic tests passed")


def sub(text, old, new, what, count=1):
    n = text.count(old)
    assert n == count, "%s: found %d times, wanted %d" % (what, n, count)
    return text.replace(old, new)


def make_test_copy(dest):
    shutil.rmtree(dest, ignore_errors=True)
    os.makedirs(dest)
    for name in os.listdir(SRC):
        if name.lower().endswith((".cpp", ".h", ".rc", ".rc2", ".ico")):
            shutil.copyfile(os.path.join(SRC, name), os.path.join(dest, name))
    p2p = os.path.join(os.path.dirname(os.path.dirname(SRC)), "NVOCoopServer", "P2P")
    os.makedirs(os.path.join(dest, "kcp"))
    for name in ("P2PLink.cpp", "P2PLink.h", os.path.join("kcp", "ikcp.c"), os.path.join("kcp", "ikcp.h")):
        shutil.copyfile(os.path.join(p2p, name), os.path.join(dest, name))
    base = "http://127.0.0.1:%d" % PORT

    p = os.path.join(dest, "launcher.h")
    t = read16(p)
    t = re.sub(r'inline const std::string BASE_URL = "[^"]*";', 'inline const std::string BASE_URL = "%s";' % base, t)
    t = re.sub(r'inline const std::string MULTIPLAYER_SERVER_URL = "[^"]*";', 'inline const std::string MULTIPLAYER_SERVER_URL = "%s";' % base, t)
    t = t.replace("https://nvo.newvegasonline.com", base)
    write16(p, t)

    p = os.path.join(dest, "LauncherUI.cpp")
    t = read16(p)
    t = sub(t, '#include "PackInstall.h"\n', '#include "PackInstall.h"\nvoid TestAutopilot(const LauncherView&, LauncherActions&);\nHRESULT TestLocalAppData(char* out);\n', "decl")
    t = sub(t, "SHGetFolderPathA(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, localAppData)", "TestLocalAppData(localAppData)", "appdata", count=4)
    t = sub(t, "    LauncherActions a;\n    DrawLauncher(view, a);\n", "    LauncherActions a;\n    DrawLauncher(view, a);\n    TestAutopilot(view, a);\n", "autopilot")
    write16(p, t)

    p = os.path.join(dest, "GameSetup.cpp")
    t = read16(p)
    t = sub(t, "fs::path MyGamesFolder()\n{", 'fs::path MyGamesFolder()\n{\n    wchar_t test[MAX_PATH];\n    if (GetEnvironmentVariableW(L"NVO_TEST_MYGAMES", test, MAX_PATH)) return fs::path(test);', "mygames")
    write16(p, t)

    p = os.path.join(dest, "launcher_utils.cpp")
    t = read16(p)
    t = re.sub(r'bool OpenUrl\(const std::string& url\) \{.*?\n\}',
               'bool OpenUrl(const std::string& url) {\n    FILE* f = nullptr;\n    fopen_s(&f, "opened_urls.txt", "a");\n'
               '    if (f) { fprintf(f, "%s\\\\n", url.c_str()); fclose(f); }\n    return true;\n}', t, count=1, flags=re.S)
    write16(p, t)

    p = os.path.join(dest, "main.cpp")
    t = read16(p)
    t = sub(t, '#include "launcher.h" ', '#include "launcher.h" \nstruct ID3D11Device; struct ID3D11DeviceContext; struct IDXGISwapChain;\n'
            'void TestCapture(ID3D11Device*, ID3D11DeviceContext*, IDXGISwapChain*);', "capture declaration")
    t = sub(t, 'L"Local\\\\NVOLauncher.SingleInstance"', 'L"Local\\\\NVOLauncher.SingleInstance.Test"', "mutex")
    t = re.sub(r'HWND hwnd = ::CreateWindowExW\(0, wc\.lpszClassName, (L"[^"]*"), WS_POPUP \| WS_VISIBLE, 0, 0, screenWidth, screenHeight,',
               r'HWND hwnd = ::CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, \1, WS_POPUP | WS_VISIBLE, -4000, -4000, 1600, 900,', t, count=1)
    t = sub(t, "::ShowWindow(hwnd, SW_SHOWDEFAULT);", "::ShowWindow(hwnd, SW_SHOWNOACTIVATE);", "show")
    t = sub(t, "        g_pSwapChain->Present(1, 0);", "        TestCapture(g_pd3dDevice, g_pd3dDeviceContext, g_pSwapChain);\n        g_pSwapChain->Present(1, 0);", "capture")
    write16(p, t)


def tes4(masters):
    body = b"HEDR" + struct.pack("<H", 12) + struct.pack("<fII", 1.34, 0, 0)
    for m in masters:
        name = m.encode() + b"\0"
        body += b"MAST" + struct.pack("<H", len(name)) + name + b"DATA" + struct.pack("<H", 8) + b"\0" * 8
    return b"TES4" + struct.pack("<I", len(body)) + b"\0" * 16 + body


def unpatched_exe():
    pe = bytearray(4096)
    pe[0:2] = b"MZ"
    pe[0x3C] = 0x40
    pe[0x40:0x44] = b"PE\0\0"
    pe[0x44:0x46] = b"\x4c\x01"
    pe[0x56:0x58] = b"\x02\x01"
    return bytes(pe)


PACK = {
    "Data/NVOPlr.esp": tes4(["FalloutNV.esm"]),
    "Data/NVSE/Plugins/NVOPh2.dll": b"pack plugin that asks for /api/coop/ticket",
    "Data/NVSE/Plugins/jip_nvse.dll": b"pack jip",
    "Data/NVSE/Plugins/nvse_stewie_tweaks.ini": b"[Tweaks]\r\nbModifySkillPointsEarned=0\r\n",
    "Data/NVSE/Plugins/NVTF.ini": b"[Main]\r\nbModifyDirectXBehavior = 1 ; Enables the DirectX section.\r\n"
                                  b"bUseDefaultPoolForTextures = 0 ; Required if using texture mods\r\n",
    "Data/meshes/left/left.nif": b"LEFTOVER identical",
    "Data/textures/new/x.dds": b"pack texture",
    "Data/sound/fx/y.wav": b"pack sound",
}


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, "wb").write(data if isinstance(data, bytes) else data.encode())


def snapshot(root):
    out = {}
    for d, _, files in os.walk(root):
        for f in files:
            p = os.path.join(d, f)
            out[os.path.relpath(p, root).replace("\\", "/")] = hashlib.sha256(open(p, "rb").read()).hexdigest()
    return out


COOP_SESSION = "coop-session-1"
COOP_PASSWORD = "hunter2"
COOP_FILES = {
    "Data/CoopMod.esp": tes4(["FalloutNV.esm"]),
    "Data/textures/coop/t.dds": b"host texture",
    "Data/NVSE/Plugins/coop_hook.dll": b"host library",
    "Data/NVSE/Plugins/jip_nvse.dll": b"host jip",
    "Data/CoopMod - Main.bsa": bytes(range(256)) * 12288,
    "Data/CoopMod - Sounds.bsa": bytes(range(255, -1, -1)) * 4096,
}
BIG = ("Data/CoopMod - Main.bsa", "Data/CoopMod - Sounds.bsa")


def coop_manifest():
    files = [{"path": p, "size": len(d), "sha256": hashlib.sha256(d).hexdigest()} for p, d in COOP_FILES.items()]
    return {"ok": True, "protocol": 1, "nvo_content": False, "load_order": ["CoopMod.esp"], "files": files,
            "bytes": sum(len(d) for d in COOP_FILES.values())}


class Server(http.server.BaseHTTPRequestHandler):
    pack = b""
    joins = 0
    coop_tickets = 0
    coop_joins = []
    coop_files = 0
    coop_session = COOP_SESSION
    coop_joined = 0
    coop_big = []
    newer = ""
    update_zip = b""
    updates = 0
    lists = []
    fallnet_logins = []
    devices = []

    def log_message(self, *a):
        pass

    def reply(self, body, kind="application/json"):
        data = body if isinstance(body, bytes) else body.encode()
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = self.path.split("?")[0]
        if path.endswith("/launcher_version.txt"):
            if Server.newer:
                return self.reply(Server.newer, "text/plain")
            return self.reply(self.version, "text/plain")
        if path.endswith("/NVOLauncher_Update.zip"):
            Server.updates += 1
            Server.newer = ""
            return self.reply(Server.update_zip, "application/zip")
        if path.endswith("/nvo_allowedlist.txt"):
            Server.lists.append(path)
            return self.reply("NVOPlr.esp\n", "text/plain")
        if path == "/login/status":
            return self.reply('{"account_id":"acc12345678","discord_id":"discord1","steam_id":"steam1","has_account":true,"complete":true}')
        if path == "/auth/validate":
            import urllib.parse as _up
            Server.devices.append(("validate", _up.parse_qs(_up.urlsplit(self.path).query).get("device", [""])[0]))
            return self.reply('{"valid":true,"roles":[]}')
        if path.endswith("/ping"):
            return self.reply('{"players":3,"max_players":64}')
        if path == "/api/coop/list":
            import json as _json
            return self.reply(_json.dumps({"ok": True, "protocol": 1, "servers": [{
                "server_id": "CS_test", "name": "Stand-in Co-op", "host": "tester", "address": "127.0.0.1", "port": PORT,
                "voice_port": PORT + 1, "players": 1, "max_players": 4, "password": True, "nvo_content": False, "protocol": 1,
                "hosted": False, "reachable": True, "mods": {"plugins": 1, "files": len(COOP_FILES), "bytes": 100}}]}))
        if path == "/coop/manifest":
            import json as _json
            if self.headers.get("X-Coop-Session") != Server.coop_session:
                self.send_response(401)
                self.end_headers()
                return
            return self.reply(_json.dumps(coop_manifest()))
        if path == "/coop/file":
            from urllib.parse import parse_qs, urlparse
            want = parse_qs(urlparse(self.path).query).get("path", [""])[0]
            if want not in COOP_FILES:
                self.send_response(404)
                self.end_headers()
                return
            if self.headers.get("X-Coop-Session") != Server.coop_session:
                if want in BIG:
                    Server.coop_big.append(("main" if "Main" in want else "sounds") + " 401")
                self.send_response(401)
                self.end_headers()
                return
            if want in BIG:
                return self.big_file(want)
            Server.coop_files += 1
            return self.reply(COOP_FILES[want], "application/octet-stream")
        if path.endswith("/nvo_1_hash.txt"):
            return self.reply(hashlib.sha256(Server.pack).hexdigest(), "text/plain")
        if path.endswith("/NVO_1.zip"):
            return self.reply(Server.pack, "application/zip")
        self.send_response(404)
        self.end_headers()

    def big_file(self, want):
        data = COOP_FILES[want]
        rng = self.headers.get("Range", "")
        start = int(rng.split("=")[1].split("-")[0]) if rng.startswith("bytes=") else 0
        label = "main" if "Main" in want else "sounds"
        if not any(b.startswith(label + " ") for b in Server.coop_big):
            Server.coop_big.append(label + " cut")
            if label == "main":
                Server.coop_session = None
            return self.send_bytes(data, 0, cut=len(data) // 3)
        if label == "sounds" and start and "sounds 200 to a resume" not in Server.coop_big:
            Server.coop_big.append("sounds 200 to a resume")
            return self.send_bytes(data, 0)
        Server.coop_big.append(label + (" 206" if start else " whole"))
        return self.send_bytes(data, start)

    def send_bytes(self, data, start, cut=None):
        body = data[start:]
        self.send_response(206 if start else 200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(body)))
        if start:
            self.send_header("Content-Range", "bytes %d-%d/%d" % (start, len(data) - 1, len(data)))
        self.end_headers()
        self.wfile.write(body if cut is None else body[:cut])
        self.close_connection = True

    def do_POST(self):
        import json as _json
        body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
        try:
            sent = _json.loads(body or b"{}")
        except ValueError:
            sent = {}
        if self.path == "/auth/fallnet/login":
            Server.fallnet_logins.append((sent.get("username"), sent.get("password")))
            Server.devices.append(("login", sent.get("device", "")))
            return self.reply(_json.dumps({"ok": True, "session_id": "fallnet-session-1", "account_id": "acc12345678",
                                           "username": "JohnDoe123"}))
        if self.path == "/auth/fallnet/me":
            return self.reply(_json.dumps({"ok": True, "username": "JohnDoe123", "has_password": True}))
        if self.path == "/api/coop/ticket":
            Server.coop_tickets += 1
            return self.reply(_json.dumps({"ok": True, "ticket": "ticket-%d" % Server.coop_tickets,
                                           "server": {"address": "127.0.0.1", "port": PORT, "voice_port": PORT + 1}}))
        if self.path.endswith("/join") and isinstance(sent, dict) and "ticket" in sent:
            Server.coop_joins.append(sent.get("password", ""))
            if sent.get("password") != COOP_PASSWORD:
                data = b'{"ok":false,"reason":"password","message":"Wrong password."}'
                self.send_response(403)
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
                return
            Server.coop_joined += 1
            Server.coop_session = "coop-session-%d" % Server.coop_joined
            return self.reply(_json.dumps({"ok": True, "session": Server.coop_session, "player": "CP_tester", "name": "tester",
                                           "features": {"pvp": False, "npc_sync": True}}))
        if self.path.endswith("/join"):
            Server.joins += 1
        self.reply('{"ok":true}')


def stand_in_game_running(sandbox, inside):
    op = "-like" if inside else "-notlike"
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-Process FalloutNV -ErrorAction SilentlyContinue | Where-Object { $_.Path %s '%s*' } | Measure-Object | Select-Object -ExpandProperty Count" % (op, sandbox)],
                         capture_output=True, text=True).stdout.strip()
    return out not in ("", "0")


def file_version(exe):
    p = subprocess.run(["powershell", "-NoProfile", "-Command",
                        "$v = (Get-Item -LiteralPath '%s').VersionInfo; $v.FileVersion; $v.ProductVersion" % exe],
                       capture_output=True, text=True)
    return [l.strip() for l in p.stdout.splitlines() if l.strip()][:2]


def kill_stand_in_game(sandbox):
    subprocess.run(["powershell", "-NoProfile", "-Command",
                    "Get-Process FalloutNV -ErrorAction SilentlyContinue | Where-Object { $_.Path -like '%s*' } | Stop-Process -Force" % sandbox],
                   capture_output=True)


def e2e(setup):
    print("the real launcher, end to end")
    sandbox = os.path.join(WORK, "e2e")
    run_dir, game, appdata, mygames = (os.path.join(sandbox, n) for n in ("run", "game", "appdata", "mygames"))
    real = game_folder()
    xnvse = os.path.join(real, "nvse_1_4.dll") if real else ""
    if not xnvse or not os.path.exists(xnvse):
        check(False, "xNVSE's nvse_1_4.dll was found to give the stand-in game (set NVO_GAME to the game folder)")
        return
    if stand_in_game_running(sandbox, False):
        print("  Fallout: New Vegas is running, and the launcher will not install while it does. Close it and run this again.")
        failures.append("game running")
        return

    copy = os.path.join(WORK, "testcopy")
    make_test_copy(copy)
    Server.version = read16(os.path.join(SRC, "LauncherVersion.h")).split('NVO_LAUNCHER_VERSION_TEXT "', 1)[1].split('"', 1)[0] + "\n"
    own = sorted(os.path.join(copy, f) for f in os.listdir(copy) if f.lower().endswith(".cpp")) + [os.path.join(copy, "kcp", "ikcp.c"),
                                                                                                    os.path.join(HERE, "test_autopilot.cpp")]
    objs = imgui_objects(setup, True) + compile_objects(setup, own, os.path.join(WORK, "obj_e2e"), '/I"%s"' % copy)
    res = os.path.join(WORK, "obj_e2e", "NVOLauncher2.res")
    code, text = run(setup, 'rc /nologo /fo "%s" "%s"' % (res, os.path.join(copy, "NVOLauncher2.rc")))
    if code != 0:
        print(text)
        sys.exit("the resources did not build")
    exe = link(setup, objs + [res], os.path.join(WORK, "NVOLauncher2_test.exe"))
    version = Server.version.strip()
    check(file_version(exe) == [version, version], "the exe says it is version %s, in its Properties" % version)
    built = open(exe, "rb").read()
    tells = [n for n in ("MachineGuid", "api/webhooks") if n.encode("ascii") in built or n.encode("utf-16-le") in built]
    check(not tells, "the exe has no MachineGuid read and no Discord webhook in it" + (" (%s)" % ", ".join(tells) if tells else ""))
    fakes = os.path.join(HERE, "fakes.cpp")
    for define, name in (("/DFAKE_LOADER", "fake_loader.exe"), ("", "fake_game.exe")):
        code, text = run(setup, 'cl /nologo /EHsc /O2 %s "%s" /Fo"%s\\\\" /Fe"%s"' % (define, fakes, os.path.join(WORK, "obj_e2e"), os.path.join(WORK, name)))
        if code != 0:
            print(text)
            sys.exit("the stand-ins did not build")

    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in PACK.items():
            z.writestr(name, data)
    Server.pack = buf.getvalue()

    if os.path.exists(sandbox):
        shutil.rmtree(sandbox, onerror=lambda f, p, _: (os.chmod(p, 0o666), f(p)))
    os.makedirs(run_dir)
    shutil.copyfile(exe, os.path.join(run_dir, "NVOLauncher2.exe"))
    for f in os.listdir(os.path.join(VCPKG, "bin")):
        if f.lower().endswith(".dll"):
            shutil.copyfile(os.path.join(VCPKG, "bin", f), os.path.join(run_dir, f))
    for f in ("fixedsys.ttf", "Overseer.otf", "nvo_thumbnail.png", "nvo_modern_thumbnail.png", "NVO_Logo_27.png"):
        if os.path.exists(os.path.join(ASSETS, f)):
            shutil.copyfile(os.path.join(ASSETS, f), os.path.join(run_dir, f))
    write(os.path.join(run_dir, "NVOPrefs.ini"), "[General]\r\nFNVRoot=%s\r\n[Preferences]\r\nTheme=1\r\n" % game)
    write(os.path.join(game, "FalloutNV.exe"), unpatched_exe())
    shutil.copyfile(xnvse, os.path.join(game, "nvse_1_4.dll"))
    shutil.copyfile(os.path.join(WORK, "fake_loader.exe"), os.path.join(game, "nvse_loader.exe"))
    write(os.path.join(game, "fake", "FalloutNV.exe"), open(os.path.join(WORK, "fake_game.exe"), "rb").read())
    write(os.path.join(game, "Data", "FalloutNV.esm"), tes4([]))
    write(os.path.join(game, "Data", "MyMod.esp"), tes4(["FalloutNV.esm"]))
    write(os.path.join(game, "Data", "NVSE", "Plugins", "jip_nvse.dll"), b"player jip")
    write(os.path.join(game, "Data", "meshes", "left", "left.nif"), PACK["Data/meshes/left/left.nif"])
    write(os.path.join(game, "Data", "NVSE", "Plugins", "scripts", "gr_MyMod.txt"), "player script")
    write(os.path.join(game, "Data", "MCM", "MyMod.json"), "{}")
    write(os.path.join(game, "NVO", "NVO_1.zip"), Server.pack)
    write(os.path.join(game, "NVO", "session.dat"), "sess-test\nacc12345678\nsteam1\ndiscord1\n%d\n" % int(time.time()))
    write(os.path.join(appdata, "FalloutNV", "plugins.txt"), "FalloutNV.esm\r\nMyMod.esp\r\n")
    write(os.path.join(appdata, "FalloutNV", "loadorder.txt"), "FalloutNV.esm\r\nMyMod.esp\r\n")
    write(os.path.join(mygames, "Fallout.ini"), reference_ini().replace("bUseThreadedAI=0", "bUseThreadedAI=1"))
    write(os.path.join(mygames, "FalloutPrefs.ini"), "[Display]\r\niSize W=1920\r\nbFull Screen=0\r\n")
    before = snapshot(game)
    players_list = open(os.path.join(appdata, "FalloutNV", "plugins.txt"), "rb").read()

    srv = socketserver.ThreadingTCPServer(("127.0.0.1", PORT), Server)
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()

    def launcher(plan, kill_when=None, follow_relaunch=False, during=None):
        env = dict(os.environ, NVO_TEST_PLAN=plan, NVO_TEST_APPDATA=appdata, NVO_TEST_MYGAMES=mygames, NVO_FAKE_GAME_SECONDS="6")
        log = os.path.join(run_dir, "NVO_Launcher.log")
        if os.path.exists(log):
            os.remove(log)
        p = subprocess.Popen([os.path.join(run_dir, "NVOLauncher2.exe")], cwd=run_dir, env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        start, killed = time.time(), False
        while p.poll() is None and time.time() - start < 170:
            time.sleep(0.5)
            if during and os.path.exists(log) and "Multiplayer core engine fully connected" in open(log, encoding="utf-8", errors="replace").read():
                during()
                during = None
            if kill_when and os.path.exists(log) and kill_when in open(log, encoding="utf-8", errors="replace").read():
                time.sleep(1.0)
                subprocess.run(["taskkill", "/F", "/PID", str(p.pid)], capture_output=True)
                killed = True
                break
        if p.poll() is None and not killed:
            subprocess.run(["taskkill", "/F", "/PID", str(p.pid)], capture_output=True)
            print("  (it did not finish in time)")
        if follow_relaunch:
            while time.time() - start < 120:
                if os.path.exists(log) and "[TEST] leaving after the startup" in open(log, encoding="utf-8", errors="replace").read():
                    break
                time.sleep(0.5)
            time.sleep(1.0)
            subprocess.run(["powershell", "-NoProfile", "-Command",
                            "Get-Process NVOLauncher2 -ErrorAction SilentlyContinue | Where-Object { $_.Path -like '%s*' } | Stop-Process -Force" % run_dir],
                           capture_output=True)
        kill_stand_in_game(sandbox)
        time.sleep(7 if killed else 0.5)
        text = open(log, encoding="utf-8", errors="replace").read() if os.path.exists(log) else ""
        open(os.path.join(WORK, "e2e_log_%s.txt" % plan), "w", encoding="utf-8").write(text)
        return text

    expected = dict(before)
    expected.pop("Data/meshes/left/left.nif")

    def folder_is_players(label, ignore=()):
        now = snapshot(game)
        added = sorted(k for k in set(now) - set(expected) if not k.startswith("NVO/") and k != "steam_appid.txt")
        gone = sorted(set(expected) - set(now))
        changed = sorted(k for k in expected if k in now and now[k] != expected[k] and k not in ignore)
        check(not added and not gone and not changed, label + (" %s %s %s" % (added[:3], gone[:3], changed[:3]) if added or gone or changed else ""))

    print("  s1: a first run and a whole session")
    nvtf_seen = {}

    def nvtf_while_playing():
        p = os.path.join(game, "Data", "NVSE", "Plugins", "NVTF.ini")
        nvtf_seen["text"] = open(p, "rb").read() if os.path.exists(p) else b""

    log = launcher("s1", during=nvtf_while_playing)
    check(b"bUseDefaultPoolForTextures = 1 ; Required" in nvtf_seen.get("text", b"") and "NVTF: the game runs in a window" in log,
          "the game runs in a window, so the session's NVTF.ini kept textures out of the game's memory")
    check("[TEST] accepting the terms" in log and "Terms and rules accepted" in log, "the terms were asked for, accepted and recorded")
    check("[TEST] prompt 4gb -> Later" in log, "the 4GB prompt came up for an unpatched game")
    check("[TEST] prompt ini -> Use NV:O's settings" in log and "Fallout.ini now has NV:O's settings." in log, "the Fallout.ini prompt came up and NV:O's settings were applied")
    check(os.path.exists(os.path.join(mygames, "Fallout.ini.nvo-backup")), "the player's Fallout.ini was kept")
    check("[TEST] prompt leftovers -> Remove them" in log and "Removed 1 of the 1 file older launchers left behind" in log, "the leftover was found, asked about and removed")
    check("Multiplayer core engine fully connected" in log, "Join started the stand-in game")
    check("Took NV:O's 8 files back out of the game folder and put 1 of yours back." in log, "the session's end took the pack out and put the player's file back")
    check("that are not NV:O's (2 files) are set aside for this session" in log,
          "a loose script and a menu of the player's own were set aside (a script runs with no plugin, so it could cheat)")
    check("[TEST] session over, leaving" in log, "the launcher came back to the dashboard afterwards")
    folder_is_players("the game folder is exactly the player's again")
    check(not os.path.exists(os.path.join(game, "NVO", "installed_files.txt")), "no install record is left")
    check(open(os.path.join(appdata, "FalloutNV", "plugins.txt"), "rb").read() == players_list, "the player's plugins.txt is back")
    check(Server.joins >= 2, "the stand-in server was joined at login and at launch")
    check(Server.lists and all(p == "/downloads/nvo_allowedlist.txt" for p in Server.lists),
          "the plugin list was asked of the joined server's own downloads (%s)" % ", ".join(sorted(set(Server.lists))))
    check(os.path.exists(os.path.join(run_dir, "nvo_allowedlist.txt"))
          and not os.path.exists(os.path.join(run_dir, "nvo_allowedlist_test.txt")),
          "and saved under that server's name")
    id_file = os.path.join(appdata, "NVO", "launcher_id.txt")
    first_id = open(id_file).read().strip() if os.path.exists(id_file) else ""
    check(re.fullmatch(r"[0-9a-f]{32}", first_id) is not None, "the launcher made up an id of its own for this Windows user")

    print("  s2: the launcher killed while the game runs")
    log = launcher("s2", kill_when="Multiplayer core engine fully connected")
    check("[TEST] accepting the terms" not in log, "the same launcher did not ask for the terms again")
    check("[TEST] prompt ini" not in log, "the Fallout.ini prompt did not come back once it matched")
    check(os.path.exists(os.path.join(game, "NVO", "installed_files.txt")), "the install record survived the kill")
    check(os.path.exists(os.path.join(game, "NVO", "Originals", "Data", "NVSE", "Plugins", "jip_nvse.dll")), "the player's file waits in Originals")

    print("  s3: the next start puts everything back")
    log = launcher("s3")
    check("NV:O's files were still in your game" in log and "It has been put back the way you had it." in log, "the start saw the interrupted session and said so")
    folder_is_players("the game folder is exactly the player's again")
    check(open(os.path.join(appdata, "FalloutNV", "plugins.txt"), "rb").read() == players_list, "the player's plugins.txt is back")
    check(not os.path.exists(os.path.join(run_dir, "opened_urls.txt")), "no web page was opened")
    check(os.path.exists(os.path.join(game, "NVO", "RemovedLeftovers", "Data", "meshes", "left", "left.nif")), "the removed leftover can be had back")
    check(os.path.exists(id_file) and open(id_file).read().strip() == first_id, "and kept the same id from one start to the next")

    print("  s4: a co-op server: a wrong password, the host's mods, a library agreed to, and all of it back out after")
    ini_before = open(os.path.join(mygames, "Fallout.ini"), "rb").read()
    seen = {}

    def while_playing():
        def read(p):
            return open(p, "rb").read().decode("utf-8", "replace") if os.path.exists(p) else ""
        seen["plugins"] = read(os.path.join(appdata, "FalloutNV", "plugins.txt"))
        seen["server"] = read(os.path.join(game, "NVO", "server.json"))
        seen["ini"] = read(os.path.join(mygames, "Fallout.ini"))
        seen["mod"] = os.path.exists(os.path.join(game, "Data", "CoopMod.esp"))
        seen["hook"] = os.path.exists(os.path.join(game, "Data", "NVSE", "Plugins", "coop_hook.dll"))
        seen["plugin"] = os.path.exists(os.path.join(game, "Data", "NVSE", "Plugins", "NVOPh2.dll"))
        seen["jip"] = open(os.path.join(game, "Data", "NVSE", "Plugins", "jip_nvse.dll"), "rb").read()
        seen["nvoplr"] = os.path.exists(os.path.join(game, "Data", "NVOPlr.esp"))
        seen["texture"] = os.path.exists(os.path.join(game, "Data", "textures", "new", "x.dds"))
        seen["loose"] = (os.path.exists(os.path.join(game, "Data", "NVSE", "Plugins", "scripts", "gr_MyMod.txt"))
                         or os.path.exists(os.path.join(game, "Data", "MCM", "MyMod.json")))

    log = launcher("s4", during=while_playing)
    check("[TEST] prompt coop_password_0 -> Join" in log and "[TEST] prompt coop_password_1 -> Join" in log
          and Server.coop_joins == ["wrong", COOP_PASSWORD, COOP_PASSWORD], "a wrong password was asked again with a fresh ticket (%s)" % Server.coop_joins)
    check(Server.coop_tickets == 3, "three tickets were asked of NV:O, the third to join again after the host forgot the player")
    check("[TEST] prompt coop_dlls" in log, "the host's library was named and agreed to before anything was installed")
    check(Server.coop_files == len(COOP_FILES) - len(BIG), "every one of the host's small files came down once")
    check(Server.coop_big == ["main cut", "main 401", "main 206", "sounds cut", "sounds 200 to a resume", "sounds whole"],
          "the archives went on after a cut line, a forgotten session and a host that ignored the resume (%s)" % Server.coop_big)
    cached = os.path.join(game, "NVO", "CoopCache", "CS_test", "Data")
    check(all(open(os.path.join(cached, p[5:]), "rb").read() == COOP_FILES[p] for p in BIG), "and both came out whole")
    check("Joined Stand-in Co-op again. The download goes on from where it stopped." in log, "the launcher joined the host again by itself")
    check(seen.get("mod") and seen.get("hook"), "the host's plugin and its library were in the game while it ran")
    check(seen.get("jip") == b"pack jip" and "The host's NVSE/Plugins/jip_nvse.dll is left out" in log,
          "the host's copy of a library NV:O ships was left out and NV:O's ran (it used to stop the join)")
    check(seen.get("plugin") and not seen.get("nvoplr") and not seen.get("texture"),
          "NV:O's plugin went in without NV:O's content (NVOPlr.esp and the pack's textures stayed out)")
    check(seen.get("loose") is False and "loose scripts, menus and settings (2 files) are set aside" in log,
          "the player's other mods' loose script and menu were set aside while it ran (they come back after)")
    check(seen.get("plugins", "").startswith("# Written by the NV:O launcher for a co-op session") and "CoopMod.esp" in seen.get("plugins", "")
          and "NVOPlr.esp" not in seen.get("plugins", ""), "plugins.txt held the game's masters and the host's plugin")
    check('"mode": "coop"' in seen.get("server", "") and Server.coop_session in seen.get("server", "") and "acc12345678" not in seen.get("server", "")
          and "sess-test" not in seen.get("server", ""), "server.json held the co-op session and none of the NV:O login")
    check("SLocalSavePath=NVO Coop Saves\\" in seen.get("ini", ""), "the saves went to their own folder")
    check(os.path.isdir(os.path.join(mygames, "NVO Coop Saves")), "which was made for them")
    folder_is_players("the game folder is exactly the player's again")
    check(open(os.path.join(appdata, "FalloutNV", "plugins.txt"), "rb").read() == players_list, "the player's plugins.txt is back")
    check(open(os.path.join(mygames, "Fallout.ini"), "rb").read() == ini_before, "Fallout.ini is exactly as it was, the save folder included")
    check(not os.path.exists(os.path.join(game, "NVO", "server.json")), "server.json is gone, so the game alone goes to NV:O's own server")
    check(os.path.exists(os.path.join(game, "NVO", "CoopCache", "CS_test", "Data", "CoopMod.esp")), "the host's files wait in the cache for next time")
    log = launcher("s5")
    check(Server.coop_files == len(COOP_FILES) - len(BIG) and len(Server.coop_big) == 6 and "The host's files were all here from last time." in log,
          "joining again downloads nothing that is already there")
    check("[TEST] prompt coop_dlls" not in log, "and does not ask about the same library twice")
    folder_is_players("the game folder is exactly the player's again")

    print("  s5b: the player installed the host's mods themselves")
    own = {p: d for p, d in COOP_FILES.items() if not p.endswith("jip_nvse.dll")}
    for p, d in own.items():
        write(os.path.join(game, p.replace("/", os.sep)), d)
    expected.update({p: hashlib.sha256(d).hexdigest() for p, d in own.items()})
    shutil.rmtree(os.path.join(game, "NVO", "CoopCache", "CS_test"))
    files_before, big_before = Server.coop_files, list(Server.coop_big)
    seen.clear()
    log = launcher("s5b", during=while_playing)
    check("%d of the host's files are" % len(own) in log and "already in your game folder, so they are used where they are" in log,
          "the host's files already in the game folder were found")
    check(Server.coop_files == files_before + 1 and Server.coop_big == big_before,
          "only the one file the player did not have came down (%d, %s)" % (Server.coop_files - files_before, Server.coop_big[len(big_before):]))
    check(not any(os.path.exists(os.path.join(game, "NVO", "CoopCache", "CS_test", p.replace("/", os.sep))) for p in own),
          "and the player's copies were not copied into the cache")
    check(seen.get("mod") and seen.get("hook"), "the player's own copies of the host's plugin and library were in the game while it ran")
    folder_is_players("the game folder is exactly the player's again, their copies of the host's mods untouched")
    for p in own:
        os.remove(os.path.join(game, p.replace("/", os.sep)))
        expected.pop(p)

    print("  s6: NV:O's pack with a plugin from before co-op")
    good_pack = Server.pack
    old = io.BytesIO()
    with zipfile.ZipFile(old, "w", zipfile.ZIP_DEFLATED) as z:
        for name, data in PACK.items():
            z.writestr(name, b"pack plugin from before co-op" if name.endswith("NVOPh2.dll") else data)
    Server.pack = old.getvalue()
    log = launcher("s6")
    check("[TEST] prompt coop_failed -> OK" in log, "the refusal was said on screen, not only in the log")
    check("co-op servers need an NV:O update" in log and "Multiplayer core engine fully connected" not in log,
          "the join is refused, saying an NV:O update is needed, and the game is not started")
    folder_is_players("the game folder is exactly the player's", ignore=("NVO/NVO_1.zip",))
    check(not os.path.exists(os.path.join(game, "NVO", "server.json")), "and no co-op session was written for the plugin")
    Server.pack = good_pack

    print("  s7: no saved login, so a Fall-Net username and password")
    session_file = os.path.join(game, "NVO", "session.dat")
    if os.path.exists(session_file):
        os.remove(session_file)
    log = launcher("s7")
    check("[TEST] pressing Log in" in log and "[TEST] prompt fallnet_login_0 -> Log in" in log, "the login form was asked for and filled in")
    check(Server.fallnet_logins == [("JohnDoe123", "correct horse")], "both lines of the form reached Fall-Net")
    check("Logged in as JohnDoe123." in log and "[TEST] leaving after the startup" in log, "it logged in and reached the dashboard")
    check(os.path.exists(session_file) and open(session_file, encoding="utf-8").read().split("\n")[0] == "fallnet-session-1",
          "and kept that login in session.dat")
    check("correct horse" not in log, "the password is nowhere in the log")
    sent = dict(Server.devices)
    check(re.fullmatch(r"[0-9a-f]{32}", sent.get("login", "")) and sent.get("validate") == sent.get("login"),
          "the login and the access check both carried the launcher's random id, and the same one")

    print("  s0: an update to a newer version, and the launcher it starts")
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(os.path.join(run_dir, "NVOLauncher2.exe"), "NVOLauncher2.exe")
    Server.update_zip = buf.getvalue()
    Server.newer = "99.0.0\n"
    log = launcher("s0", follow_relaunch=True)
    check(Server.updates == 1, "the update was downloaded")
    check("[TEST] leaving after the startup" in log, "the launcher the update started came up and reached the dashboard")
    srv.shutdown()

    pics = os.path.join(WORK, "e2e_pictures")
    os.makedirs(pics, exist_ok=True)
    for f in os.listdir(run_dir):
        if f.endswith(".rgba"):
            to_png(os.path.join(run_dir, f), os.path.join(pics, f[:-5] + ".png"))
    print("  pictures of the real window are in " + pics)


def main():
    parts = sys.argv[1:] or ["pictures", "logic", "e2e"]
    setup = vcvars()
    for part in parts:
        {"pictures": pictures, "logic": logic, "e2e": e2e}[part](setup)
    print("\n" + ("ALL PASSED" if not failures else "%d FAILED" % len(failures)))
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
