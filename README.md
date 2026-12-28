# New Vegas Online Launcher

The launcher for **New Vegas Online (NV:O)**, a multiplayer mod for Fallout: New Vegas. It:

- installs the New Vegas Online mod into your game and keeps it up to date,
- logs you in with your Fall-Net account (or Discord or Steam, if you linked them),
- sets up the game's load order and settings for online play, then starts the game,
- lists co-op servers hosted by other players and connects you to them.

Downloads are on the [Releases](https://github.com/Fall-Net-Studios/NewVegasOnlineLauncher/releases) page.

## Two versions

| Folder | Version | Builds | Updates itself |
|--------|---------|--------|----------------|
| [`NVO`](NVO) | Original | `NVOLauncher2.exe` | Yes |
| [`Nexus`](Nexus) | Nexus Mods | `NVOLauncher_Nexus.exe` | No (get new versions from Nexus Mods) |

The Nexus Mods version follows Nexus Mods' rules: it never replaces itself, asks before downloading the mod, never downloads files from co-op hosts and sends no problem reports.

## Building

You need Windows 10 or 11 (64-bit), Visual Studio with "Desktop development with C++" and [vcpkg](https://vcpkg.io).

1. Install the libraries:
   ```
   vcpkg install curl:x64-windows nlohmann-json:x64-windows
   vcpkg integrate install
   ```
2. Open `NVO\NVOLauncher2\NVOLauncher2.slnx` (or the same file under `Nexus`) in Visual Studio. The WebView2 package is restored from NuGet.
3. Build **Release | x64** for the original version, or **Nexus | x64** in the `Nexus` folder for the Nexus Mods version.

Put `cacert.pem`, the fonts, the pictures and curl's DLLs beside the exe to run it. The release zips already contain them.

## Third-party code

- [Dear ImGui](https://github.com/ocornut/imgui) (MIT), in `ImGui`
- [stb_image](https://github.com/nothings/stb) (public domain or MIT)
- [KCP](https://github.com/skywind3000/kcp) (MIT), in `NVOCoopServer\P2P\kcp`
- [libcurl](https://curl.se) (curl licence), with OpenSSL (Apache 2.0) and zlib (zlib licence), through vcpkg
- [nlohmann/json](https://github.com/nlohmann/json) (MIT), through vcpkg
- [Microsoft WebView2 SDK](https://www.nuget.org/packages/Microsoft.Web.WebView2), through NuGet; it uses the WebView2 runtime that is part of Windows

## Licence

See [LICENSE](LICENSE).

## Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org).

- Committers and reviewers: [Members team](https://github.com/orgs/Fall-Net-Studios/people)
- Approvers: [Owners](https://github.com/orgs/Fall-Net-Studios/people?query=role%3Aowner)

Only builds made by this repository's GitHub Actions workflow from its own source are signed, and every release is approved by hand before it is signed.

## Privacy

What the launcher, the game and the website collect, and why, is in our [privacy policy](https://ngnm.newvegasonline.com/privacy.html).
