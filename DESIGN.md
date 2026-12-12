# LCOS Software Center: design notes (mockup)

Status: **mockup / prototype**. It is a gtkmm 3 program that runs, with a real
curated catalog. Installs and removals are **simulated**. Nothing calls apt, and
the privileged helper only prints what it would run.

## 1. UX

Classic chrome, the same as LCOS Command Center: WM title bar (xfwm4), a menu bar
(`_File _Edit _View _Software _Help`, with a different mnemonic letter for each),
a toolbar (Back, Forward, Home, Installed, and search on the right) and a status bar.
There is no HeaderBar and no client-side decoration. Colours come from the active GTK
theme (`@theme_*` names in the CSS). The few fixed colours are the amber "Alpha"
accent, the red Remove button and the white text on the banner.

* **Sidebar:** Home, Installed, then 8 categories with counts (Internet,
  Office, Graphics, Sound & Video, Games, Programming, Accessories, System Tools).
* **Home:** a featured banner that cycles through Steam, Ladybird, LibreOffice
  and Lunduke City, then "LCOS Picks" tiles and a "Games" row.
* **Tiles:** a 64 px icon, the name, a two-line summary, and one chip that shows the
  source (Devuan / LCOS / Brave repository / Valve .deb / Alpha) or a green
  "Installed" tick. Clicking a tile opens the detail page.
* **Detail page:** a header card with a 96 px icon, name, summary and chips, plus
  **one big Install or Remove button** and its size. Next comes a notice bar (for
  example Ladybird's alpha warning, Steam's proprietary/account note, or Brave
  Origin's default-browser note). Then a screenshot area (a drawn placeholder),
  a Details card (version, sizes, source, packages, suite, signed-by, file,
  license, website, alternatives) and the description.
* **Installed:** "Programs you can remove", each with Remove…. Below that,
  "Part of LCOS" lists the protected components with a lock and no button.
* **Transaction dialog:** a confirmation that lists, numbered, exactly what will
  happen (built from the same plan the helper runs). It shows the download and disk
  size and "You will be asked for your password". Then a progress view: step N of
  M, a progress bar, and a Details expander with the apt log.

The icons come from the installed icon theme (LCOS uses `elementary-xfce`).
Apps whose icon the theme lacks get a drawn **monogram tile**. No logos are
bundled. Once an app is installed its own icon shows up, because packages install
their icons into hicolor. For the real thing I suggest using Debian's DEP-11
AppStream icon tarballs (`dists/*/main/dep11/icons-64x64.tar.gz`) and the
screenshot URLs from AppStream.

## 2. Catalog format (`data/catalog.ini`, GKeyFile)

```ini
[Catalog]
Featured=steam;ladybird;libreoffice;lunduke-city
Picks=...
Categories=internet;office;graphics;multimedia;games;development;utilities;system

[Category games]
Name=Games
Icon=applications-games          ; theme icon name
Blurb=From Steam to solitaire to Zork.

[Repo brave]                     ; vendor apt repositories (deb822 fields)
Sources=/etc/apt/sources.list.d/brave-browser-release.sources
URIs=https://brave-browser-apt-release.s3.brave.com
Suites=stable
Components=main
Architectures=amd64
KeyUrl=https://brave-browser-apt-release.s3.brave.com/brave-browser-archive-keyring.gpg
SignedBy=/usr/share/keyrings/brave-browser-archive-keyring.gpg
Preconfigured=true               ; already on the LCOS ISO

[App steam]
Name=Steam
Category=games
Summary=... / Description=... (\n paragraphs)
Icon=steam                       ; ;-list, first one the theme has wins
Source=vendor-deb                ; devuan | lcos | vendor-repo | vendor-deb
Packages=steam-launcher          ; what dpkg will know it as
DebUrl=https://repo.steampowered.com/steam/archive/stable/steam_latest.deb
AddsRepo=/etc/apt/sources.list.d/steam-stable.list
Repo=                            ; for vendor-repo: id of a [Repo x] group
Default=true                     ; ships on the ISO
Removable=false                  ; core component
Experimental=true                ; alpha badge + warning
Note=...                         ; notice bar text
AltMethod=...                    ; e.g. Ladybird AppImage
Version= / InstalledSize= / DebDownload= / License= / Website=
```

The catalog has 54 user-facing apps and 4 protected core entries. "Default"
follows the LCOS 1.0.0 package source list (LCOS-10-PackageSourceList.md):
abiword, gnumeric, lunduke-edit, lunduke-paint, ristretto, simple-scan, vlc,
lunduke-city, lcos-zork, aisleriot, maelstrom, frotz, cool-retro-term, galculator,
xarchiver, htop, gparted, synaptic, gdebi and brave-origin all ship on it. Every
Devuan package name was checked with `apt-cache` against Debian 13 "trixie"
(Devuan 6 is trixie-based). Versions and sizes are **display values for the
mockup**. The real backend asks apt (`apt-cache show`, `apt-get -s`) at run time.

## 3. Install backends

All four end in apt/dpkg, so dependencies, `apt list --installed` and
"System > Check for updates" all keep working the same way.

| Source | Example | What the helper does |
|---|---|---|
| `devuan` / `lcos` | LibreOffice (`libreoffice`, `libreoffice-gtk3`) | `apt-get update`, `apt-get install -y <pkgs>` |
| `vendor-repo` | Brave, Brave Origin, Ladybird | If not set up yet: fetch the key over HTTPS to `SignedBy`, write a deb822 `.sources` file with `Signed-By:` (never `apt-key`, never trusted=yes), `apt-get update`, install |
| `vendor-deb` | Steam | Fetch the `.deb` over HTTPS to `/var/cache/lcos-software-center/`, `apt-get install -y ./file.deb` (the FAQ's `sudo apt install ./steam_latest.deb`) |

**Steam (verified 2026-12-11).** `https://repo.steampowered.com/steam/archive/stable/steam_latest.deb`
and the store page's link `https://cdn.fastly.steamstatic.com/client/installer/steam.deb` serve the same file
(same ETag, 20,379,390 bytes). Inside it: `Package: steam-launcher`, `Version: 1:1.0.0.87`. It
depends on `xterm | gnome-terminal | konsole`, `zenity`, `python3-apt`, `pkexec | policykit-1`, and more. It ships
`/etc/apt/sources.list.d/steam-stable.list` and `/usr/share/keyrings/steam.gpg`, so after the first
install Valve's own repository keeps Steam current. The plan runs `apt-get update` first, which is what
fixes the FAQ's "Dependency is not satisfiable: xterm|gnome-terminal|konsole" problem on a fresh
install. It follows the FAQ and does **not** run `dpkg --add-architecture i386`. Steam asks for that itself
on first launch.

**Brave (verified).** Brave's repo publishes `brave-browser`, `brave-origin` and `brave-keyring`.
LCOS already ships `brave-origin` 1.98.63 and `brave-keyring` from that repo (package source list
notes). So the repo is `Preconfigured=true`, and installing full Brave is just `apt-get install
brave-browser`. The catalog's Signed-By path and URL are the ones on brave.com/linux.

**Ladybird (verified 2026-12-11).** Ladybird is in alpha (2026.50.1, published 2026-12-10). Its release
manifest (`https://download.ladybird.org/releases.json`) lists a Flatpak, an x86_64 **AppImage**, Fedora rpms, Arch
packages and **apt packages for Ubuntu only**: `apt.ladybird.org` has suites `noble` (24.04) and `resolute`
(26.04), key `https://apt.ladybird.org/ladybird.asc`, and there is no Debian/Devuan suite
(`dists/trixie` returns 404). The mockup uses the **noble** apt suite, with Experimental=true and a warning.
I checked that every `Depends:` of the noble package exists in trixie at a high enough version (glibc
2.41 ≥ 2.38, `libglib2.0-0t64`, `libpipewire-0.3-0t64`, xcb libs…). I have **not** installed or run it.
The AppImage is listed as the alternative (LCOS already ships `lcos-appimage-thumbnailer`).

## 4. Privilege model

* The GUI runs as the user and never runs apt.
* It runs `pkexec /usr/libexec/lcos-software-center-priv install|remove <app-id>`. That is one
  polkit action, `org.lunduke.lcos-software-center.manage` (`auth_admin_keep`), with `exec.path`
  pointing at the helper, the same way lcos-settings uses lcos-settings-priv.
* The helper takes **only a catalog id**. It reads the catalog from `/usr/share/lcos-software-center/`
  (never from the environment or arguments), so a hijacked session cannot use it to install an
  arbitrary package, add an arbitrary repo or run an arbitrary .deb. URLs, key paths and
  package names all come from root-owned files.
* The real helper would: run apt with `DEBIAN_FRONTEND=noninteractive` (Steam's dpkg prompts aside),
  write status lines as `STEP n/m` / `PROGRESS x` on stdout so the dialog can follow along (or use
  `apt-get -o APT::Status-Fd=3`), take the dpkg lock and report "another program is installing
  software" cleanly, and fetch with `curl --proto =https --fail`.
* In this mockup the helper prints the plan and exits. `tests/catalog_tests.cpp` checks the plans.

## 5. Protecting critical packages

Three layers:
1. **The catalog**: core entries have `Removable=false` and show under "Part of LCOS" with a lock.
   Packages not in the catalog cannot be touched at all (that is Synaptic's job).
2. **A denylist** compiled into the helper (`protected_packages()`): apt, dpkg, sudo, pkexec,
   polkitd, sysvinit-core, elogind, eudev, lunduke-linux-kernel, xlibre, lightdm, the xfce4 core,
   thunar, xfce4-terminal, network-manager, pulseaudio, all `lcos-*` base packages, brave-keyring.
3. **apt's own data**: before any removal the helper runs `apt-get -s remove <pkgs>`. It refuses if the
   simulation would remove anything that is `Essential: yes`, `Priority: required/important`, on the
   denylist, or a reverse dependency of `lcos-base` / `lcos-desktop`. That catches the metapackage
   cascade (removing one library that would take out `xfce4`). It removes with `remove`, not
   `purge`, so user settings survive, then runs `autoremove`.

Brave Origin is removable (it is not critical), but it shows a note about being the default browser. A real
build should warn if it is the last browser installed.

## 6. Building and screenshots

```sh
meson setup _build && meson compile -C _build && meson test -C _build
./_build/lcos-software-center                 # mock state in ~/.config/lcos-software-center/
./_build/lcos-software-center-priv install steam   # prints the plan
tools/screenshot.sh _build screenshots        # Xvfb 1280x800 + xfwm4, Clearlooks-Phenix
```
Demo switches: `--show=home|installed|cat:<id>|app:<id>`, `--confirm=<id>`,
`--progress=<id>:0.62`, `--fresh-state`, `--maximize`.

## 7. Open questions for Bryan

1. **Ladybird:** ship it at all while it is alpha? If yes, which mechanism: (a) Ladybird's Ubuntu
   noble apt repo (apt updates, but an Ubuntu build on Devuan, untested), (b) the AppImage in
   `~/Applications` (distro-neutral, no apt, the Software Center would need an AppImage updater),
   or (c) wait for a Debian suite, or rebuild it into the LCOS archive. Also note that Ladybird's own site
   says it moved to Rust this year and used AI tools to convert some code. You may care about both under
   "No Forced Rust Clones" / "No Built-in AI" (neither is built into the browser, but it is your call).
2. **Brave vs Brave Origin:** LCOS ships Brave Origin. Should the full `brave-browser` be offered too
   (as in this mockup), or only Origin? Is Brave Origin removable, or protected as "the" browser?
3. **Steam:** follow the FAQ exactly (download Valve's .deb and `apt install` it, as here), or install
   from Valve's repo directly / pre-enable i386 + `steam-libs-i386` so first launch skips the
   terminal "press Return" step? Or offer Debian's `steam-installer` (contrib + i386) instead?
4. Is it OK to offer proprietary software beyond Steam (none in this catalog)? Should it carry a
   "Proprietary" chip, as Steam does here?
5. Curation: which of these 54 apps stay? Do Lunduke Term and LundukeVideo belong in the LCOS archive
   (they are not in the 1.0.0 source list)?
6. Updates: should the Software Center show an "Updates" view, or leave that to lcos-updates /
   "Check for updates…"?
7. Icons and screenshots: is Debian DEP-11 AppStream data OK as the source, or should LCOS ship its own
   catalog artwork?

## 8. Not verified / mock

* Version and size numbers are display values (some taken from trixie `apt-cache`, some estimated,
  e.g. LibreOffice's ~410 MB with its dependencies).
* I checked package names against Debian trixie on this machine, not against a Devuan mirror.
* Ladybird's Ubuntu .deb has not been installed or run on Devuan/LCOS.
* The apt log in the progress dialog is made up for the demo.
