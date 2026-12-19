# LCOS Software Center

Status: **working installer**. The window is the approved mockup. Install and
remove call apt through `lcos-software-center-priv`, started with pkexec.

## 1. UX

Classic chrome, the same as LCOS Command Center: WM title bar (xfwm4), a menu bar
(`_File _Edit _View _Software _Help`, with a different mnemonic letter for each),
a toolbar (Back, Forward, Home, Installed, and search on the right) and a status bar.
There is no HeaderBar and no client-side decoration. Colours come from the active GTK
theme (`@theme_*` names in the CSS). The few fixed colours are the amber "Alpha"
accent, the red Remove button, the white text on the banner, and the monospace apt log.

* **Sidebar:** Home, Installed, then 9 categories with counts. Terminal is
  command-line programs only. Terminal emulators live under System Tools.
* **Home:** a featured banner (Steam, Ladybird, LibreOffice, Lunduke City) with
  per-app artwork and a gentle auto-crossfade, then "LCOS Picks" and a "Games" row.
* **Tiles:** a 64 px icon, the name, a two-line summary, and one chip for the
  source, or a green "Installed" tick. Hovering a tile lifts it and shows
  Install, Open or Queued. Clicking a tile opens the detail page. The hover
  Install button opens the confirmation dialog; Open launches the program.
* **Detail page:** header card, one Install or Remove button, a notice bar,
  a gallery of bundled screenshots (click to enlarge), a Details card and the
  description. The page opens at once with catalog (or dpkg) numbers. Live
  version and size come from `apt-cache show` and `apt-get -s install` on a
  worker thread; a small spinner sits on the size line until those finish.
  Stale results are ignored if the user has already left the page.
* **Installed:** programs dpkg says are installed. Protected components that are
  actually installed are listed under "Part of LCOS" with a lock and no button.
* **Pages:** Home, category, search, Installed and each detail page are kept
  and reused. Search filters the existing tiles in place. Typing in Search
  does not push a Back-history entry on every keystroke. After an install or
  remove, the Installed badge on a tile is updated in place.
* **Transaction dialog:** a numbered confirmation built from the same plan the
  helper runs, then a progress view. The confirmation opens immediately with
  catalog sizes; live apt sizes and unused-package lists fill in from a
  worker thread. The helper writes `STEP`, `PROGRESS`, `RATE` and
  `LOG` lines; the progress bar shows percent, download speed and ETA. The
  log is monospace (Clearlooks does not style `textview.monospace` on its
  own). A second Install or Remove while one is running is queued, and the
  button and status bar say so.
* **Keyboard:** app tiles can take focus, arrow keys move inside a grid, and
  Ctrl+F jumps to the search entry.
* **Package lists:** an install skips `apt-get update` when the lists were
  updated within the last hour. Adding a new vendor repository, and File →
  Refresh, always run `apt-get update`.

Icons load from the bundled catalog art in `data/media/icons/`, then the
installed icon theme (LCOS uses `elementary-xfce`), then a generic package
icon or a drawn monogram. Screenshots and featured banners live under
`data/media/` and are never fetched at runtime. Refresh them with
`tools/refresh-media.py`.

## 2. Catalog (`data/catalog.ini`)

GKeyFile. Featured, picks, categories, `[Repo id]` and `[App id]` groups, as in
the original mockup. Categories, in sidebar order: Internet, Office, Graphics,
Sound & Video, Games, Programming, Accessories, Terminal and System Tools.
Terminal holds text-only programs. Lunduke Terminal, Cool Retro Term, XTerm and
the other terminal emulators are System Tools, and the protected Xfce Terminal
stays there too. The full `brave-browser` package is not in the catalog.
Brave Origin stays, and it is removable. Ladybird uses the Ubuntu noble suite
and keeps the alpha badge. Signing keys are stored under `/usr/share/keyrings`.

Version and size fields are fallbacks. The window asks apt and dpkg at run time.

## 3. Install backends

| Source | Example | What the helper does |
|---|---|---|
| `devuan` / `lcos` | LibreOffice | `apt-get update` when the lists are older than an hour, simulate, `apt-get install -y` |
| `vendor-repo` | Brave Origin, Ladybird | If not preconfigured: fetch the key over HTTPS into `/usr/share/keyrings`, write a deb822 `.sources` file with `Signed-By` (never `apt-key`, never `trusted=yes`), `apt-get update`, install |
| `vendor-deb` | Steam | `apt-get update`, download the `.deb` over https from Valve hosts only, check the signed index and the control fields, `apt-get install -y ./file.deb` |

**Steam.** `https://repo.steampowered.com/steam/archive/stable/steam_latest.deb`
(package `steam-launcher`). The helper does not run `dpkg --add-architecture i386`
and does not install `steam-libs-i386`. Steam asks for its 32-bit libraries on
first launch. `apt-get update` runs first so the terminal, zenity and python3-apt
dependencies can be found. apt's normal Recommends behaviour still applies, so
a recommendation such as `steam-libs-amd64` can be pulled in by apt itself.
`remove` leaves the package's configuration files, then deletes Valve's source
list and `/usr/share/keyrings/steam.gpg`. Ladybird's source, key and apt pin
are removed the same way. Brave's source and key belong to `brave-keyring`,
which stays.

**Brave.** The Brave repository is `Preconfigured=true` on LCOS (brave-keyring
ships on the ISO). Brave Origin is installed with `apt-get install brave-origin`
and can be removed, so a computer can have no browser. The full `brave-browser`
package is not offered. brave-keyring stays on the denylist.

**Ladybird.** Alpha. The noble suite at `https://apt.ladybird.org/`, key
`https://apt.ladybird.org/ladybird.asc`, written to
`/usr/share/keyrings/ladybird-archive-keyring.asc`. There is no Debian suite.
The detail page keeps the alpha warning. An apt pin
(`/etc/apt/preferences.d/lcos-sc-ladybird.pref`) lets only the `ladybird`
package come from that noble archive, so it cannot replace Devuan packages.
Bryan's call: ship the noble repo and see if it works.

Before an install, the helper runs `apt-get -s install` and refuses the change
if it would remove a protected, essential, required or important package, or
`lcos-base` or `lcos-desktop`.

## 4. Privilege model

* The window runs as the user and never runs apt.
* It runs `pkexec /usr/libexec/lcos-software-center-priv install|remove <app-id>`
  or `recover` (which is only `dpkg --configure -a`). One polkit action,
  `org.lunduke.lcos-software-center.manage` (`auth_admin_keep`), with `exec.path`
  pointing at the helper. The helper does not keep the caller's GUI
  (`allow_gui` is not set).
* The helper takes only a catalog id, plus the fixed token `no-autoremove` on
  a removal the user declined to clean up. It reads
  `/usr/share/lcos-software-center/catalog.ini` (or the `/usr/local` equivalent).
  That file must be a regular file owned by root, not a symlink, and not
  writable by group or other, and every directory above it up to `/usr` must
  be the same. There is no build-tree fallback. It ignores `LCOS_SC_CATALOG`.
  The window may use that variable to display another catalog; the helper
  will not act on it.
* apt runs with `DEBIAN_FRONTEND=noninteractive` and `LC_ALL=C`, and the helper
  calls `setlocale(LC_ALL, "C")`. Status goes to fd 3 (`APT::Status-Fd`) and is
  turned into `PROGRESS` lines. Fractions are parsed without `atof`, so a comma
  locale cannot change them. A dpkg lock is reported as "Another program is
  installing software." If `apt-get update` reports a fetch failure it stops
  with a network message even when apt exits 0.
* Downloads use `curl` with `--proto =https`, `--tlsv1.2` and no automatic
  redirect. Each redirect must stay on https and on an allowed host. Steam's
  `.deb` is checked against Valve's signed InRelease (keys
  `BA1816EF8E75005FCF5E27A1F24AEA9FB05498B7` and
  `DB23C56BF0F377FD02970A2A84706F31879D59CB`) and the package control fields.

## 5. Protecting critical packages

Three layers:

1. **The catalog.** Core entries have `Removable=false` and, when installed,
   show under "Part of LCOS" with a lock.
2. **A denylist** in `protected_packages()`: apt, dpkg, sudo, pkexec, polkitd,
   sysvinit-core, elogind, eudev, the kernel and display pieces, the XFCE core,
   network-manager, pulseaudio, the `lcos-*` base packages, and brave-keyring.
3. **apt's own data.** Before a removal (and before an install, in case it would
   remove something) the helper runs `apt-get -s`. It refuses if any package that
   would be removed is `Essential: yes`, `Protected: yes`, `Priority: required`
   or `important`, on the denylist, or is `lcos-base` or `lcos-desktop`. A package
   it cannot check is refused too. The removal itself is `apt-get remove`, never
   `purge`, so settings survive. `autoremove` runs only when a second simulation
   says it is safe; otherwise it is skipped and the log says why.

## 6. Building

```sh
meson setup _build && meson compile -C _build && meson test -C _build
./_build/lcos-software-center
sudo ./_build/lcos-software-center-priv install galculator
packaging/build-deb.sh
```

`meson test` runs the catalog, safety, responsiveness and visual tests with no
display. The GUI test skips (exit 77) when `DISPLAY` and `WAYLAND_DISPLAY` are unset.

Screenshot flags: `--show=home|installed|cat:<id>|app:<id>`, `--confirm=<id>`,
`--progress=<id>:0.62` (draws the dialog and does not call pkexec), `--maximize`.
`--fresh-state` is accepted and ignored.

## 7. Decisions

* **Ladybird:** official apt repo, Ubuntu noble suite, alpha badge kept.
* **Brave:** Brave Origin only, and it is removable. Not the full brave-browser
  package. brave-keyring and the Brave repo stay.
* **Steam:** Valve's `.deb`, then Steam handles i386 itself.
* **Curation:** the rest of the catalog is unchanged. A later list can add or
  drop programs.

## 8. Still open

* Whether the Software Center should show an Updates view, or leave that to
  lcos-updates / "Check for updates…". It does not show one now.
* Whether a later catalog pass should add screenshots for the remaining LCOS
  programs that do not yet have a public capture. Those pages keep a quiet
  fallback.
* Proprietary software besides Steam. Steam keeps its Proprietary chip.
* Ladybird's noble build on a Devuan system. The dependencies were checked
  against trixie; running it is the remaining question.
