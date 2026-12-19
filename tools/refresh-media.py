#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Refresh bundled catalog icons, screenshots and featured banners.

Reads data/catalog.ini and writes:

    data/media/icons/<app-id>.png          128x128
    data/media/screenshots/<app-id>/N.jpg  up to 4 shots
    data/media/banners/<app-id>.jpg        featured wide art

Sources, in order:
  icons        Debian/Devuan DEP-11 128x128, vendor/Flathub/GitHub, Debian .deb,
               then the local icon theme for remaining catalog names.
  screenshots  Debian AppStream shots (screenshots.debian.net), Flathub, and
               upstream project pages. Nothing is fetched at runtime.

Usage:
    tools/refresh-media.py [--icons-only] [--shots-only]
"""

from __future__ import annotations

import argparse
import concurrent.futures
import gzip
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.error
import urllib.request
from pathlib import Path

from PIL import Image, ImageEnhance, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
CATALOG = ROOT / "data" / "catalog.ini"
MEDIA = ROOT / "data" / "media"
CACHE = Path(os.environ.get("LCOS_SC_MEDIA_CACHE", "/tmp/lcos-sc-media-cache"))
UA = "LCOSSoftwareCenter-media-refresh/1.1 (https://github.com/BryanLunduke/LCOSSoftwareCenter)"

DEP11_ICON_URLS = [
    "https://deb.debian.org/debian/dists/trixie/main/dep11/icons-128x128.tar.gz",
    "https://deb.debian.org/debian/dists/trixie/contrib/dep11/icons-128x128.tar.gz",
    "https://deb.debian.org/debian/dists/trixie/non-free/dep11/icons-128x128.tar.gz",
]

VENDOR_ICONS = {
    "brave-origin": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.brave.Browser.png",
    ],
    "ladybird": [
        "https://raw.githubusercontent.com/LadybirdBrowser/ladybird/master/UI/Icons/ladybird.png",
    ],
    "steam": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.valvesoftware.Steam.png",
    ],
    "google-chrome": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.google.Chrome.png",
    ],
    "grok-bot": [
        str(ROOT / "data/media/icons/grok-bot.png"),
    ],
    "spotify": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.spotify.Client.png",
    ],
    "vscode": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.visualstudio.code.png",
    ],
    "signal": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/org.signal.Signal.png",
    ],
    "1password": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.onepassword.OnePassword.png",
    ],
    "vivaldi": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.vivaldi.Vivaldi.png",
    ],
    "microsoft-edge": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.microsoft.Edge.png",
    ],
    "opera": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.opera.Opera.png",
    ],
    "sublime-text": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.sublimehq.SublimeText.png",
    ],
    "slack": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/com.slack.Slack.png",
    ],
    "dropbox": [
        "https://dl.flathub.org/media/com/dropbox/Client.desktop/9d11a94e52dc8a0fc1ea8aa8655f0c77/icons/128x128/com.dropbox.Client.desktop.png",
    ],
    "plex": [
        "https://dl.flathub.org/repo/appstream/x86_64/icons/128x128/tv.plex.PlexDesktop.png",
    ],
    "cursor": [
        "https://cursor.com/apple-touch-icon.png",
    ],
    "claude-desktop": [
        "https://claude.ai/apple-touch-icon.png",
    ],
    "nordvpn": [
        "https://raw.githubusercontent.com/NordSecurity/nordvpn-linux/main/assets/icon.svg",
    ],
    "docker": [
        "https://www.docker.com/app/uploads/2022/03/Moby-logo.png",
    ],
    "dillo": [],
    "gdebi": [],
    "libreoffice": [],
    "git": [
        "https://git-scm.com/images/logos/downloads/Git-Icon-1788C.png",
    ],
    "gitk": [
        "https://git-scm.com/images/logos/downloads/Git-Icon-1788C.png",
    ],
    "codeblocks": [
        "https://www.codeblocks.org/images/codeblocks.png",
    ],
    "gdb": [
        "https://www.gnu.org/graphics/heckert_gnu.png",
    ],
    "build-essential": [
        "https://www.gnu.org/graphics/heckert_gnu.png",
    ],
    "lcos-zork": [
        "https://raw.githubusercontent.com/BryanLunduke/lcos-live/master/config/packages.chroot/lcos-zork_1.1.0-1_all.deb",
    ],
    "irssi": [
        "https://raw.githubusercontent.com/irssi/irssi/master/irssi.png",
        "https://irssi.org/assets/img/logo.png",
    ],
    "lynx": [
        "https://lynx.invisible-island.net/lynx_icon.png",
    ],
    "cmus": [
        "https://cmus.github.io/cmus-logo.png",
    ],
    "lunduke-paint": [
        "https://raw.githubusercontent.com/BryanLunduke/lunduke-paint/master/data/icons/hicolor/128x128/apps/org.lunduke.LundukePaint.png",
    ],
    "lunduke-calculator": [
        "https://raw.githubusercontent.com/BryanLunduke/LundukeCalculator/master/data/icons/hicolor/128x128/apps/org.lunduke.LundukeCalculator.png",
    ],
    "lunduke-edit": [
        "https://raw.githubusercontent.com/BryanLunduke/lunduke-edit/master/data/icons/hicolor/128x128/apps/org.lunduke.LundukeEdit.png",
    ],
    "lunduke-city": [
        "https://raw.githubusercontent.com/BryanLunduke/LundukeCity/master/data/icons/hicolor/128x128/apps/lunduke-city.png",
        "https://raw.githubusercontent.com/BryanLunduke/LundukeCity/master/data/icons/hicolor/128x128/apps/org.lunduke.LundukeCity.png",
    ],
    "lunduke-terminal": [
        "https://raw.githubusercontent.com/BryanLunduke/Lunduke-Term/master/data/icons/hicolor/128x128/apps/org.lunduke.LundukeTerminal.png",
        "https://raw.githubusercontent.com/BryanLunduke/Lunduke-Term/master/data/icons/hicolor/128x128/apps/lunduke-terminal.png",
    ],
    "lcos-settings": [
        "https://raw.githubusercontent.com/BryanLunduke/lcos-settings/master/data/icons/hicolor/128x128/apps/org.lunduke.LcosSettings.png",
    ],
    "lcos-software-center": [
        str(ROOT / "data/icons/hicolor/128x128/apps/org.lunduke.LcosSoftwareCenter.png"),
    ],
}

# Extra screenshot sources when Debian has none.
VENDOR_SHOTS = {
    "ladybird": [
        "https://ladybird.org/assets/img/hero-screenshot-light.webp",
        "https://ladybird.org/assets/img/hero-screenshot-dark.webp",
    ],
    "keepassxc": [
        "https://keepassxc.org/assets/img/screenshots/database_view.png",
        "https://keepassxc.org/assets/img/screenshots/welcome_screen.png",
        "https://keepassxc.org/assets/img/screenshots/unlock_database.png",
    ],
    "nordvpn": [
        "https://fossforce.com/wp-content/uploads/2025/05/NordVPN-Linux-client-01.png",
    ],
}

FLATHUB_IDS = {
    "brave-origin": "com.brave.Browser",
    "steam": "com.valvesoftware.Steam",
    "gimp": "org.gimp.GIMP",
    "libreoffice": "org.libreoffice.LibreOffice",
    "inkscape": "org.inkscape.Inkscape",
    "krita": "org.kde.krita",
    "vlc": "org.videolan.VLC",
    "obs-studio": "com.obsproject.Studio",
    "blender": "org.blender.Blender",
    "keepassxc": "org.keepassxc.KeePassXC",
    "geany": "org.geany.Geany",
    "audacity": "org.audacityteam.Audacity",
    "google-chrome": "com.google.Chrome",
    "spotify": "com.spotify.Client",
    "vscode": "com.visualstudio.code",
    "signal": "org.signal.Signal",
    "1password": "com.onepassword.OnePassword",
    "vivaldi": "com.vivaldi.Vivaldi",
    "microsoft-edge": "com.microsoft.Edge",
    "opera": "com.opera.Opera",
    "sublime-text": "com.sublimehq.SublimeText",
    "slack": "com.slack.Slack",
    "dropbox": "com.dropbox.Client",
    "plex": "tv.plex.PlexDesktop",
    "steam": "com.valvesoftware.Steam",
}

PACKAGE_ALIASES = {
    "steam-launcher": ["steam", "steam-installer", "steam-launcher"],
    "wesnoth-1.18": ["wesnoth-1.18", "wesnoth"],
    "freeciv-client-gtk3": ["freeciv-client-gtk3", "freeciv"],
    "transmission-gtk": ["transmission-gtk", "transmission"],
    "0ad": ["0ad"],
    "luanti": ["luanti", "minetest"],
    "audacious": ["audacious", "audacious-plugins"],
    "libreoffice": ["libreoffice-common", "libreoffice", "libreoffice-writer"],
    "lazarus": ["lazarus", "lazarus-ide-4.0", "lazarus-ide"],
    "planner": ["planner", "planner-data"],
    "cmake": ["cmake", "cmake-qt-gui"],
    "grafx2": ["grafx2"],
    "maelstrom": ["maelstrom"],
    "codeblocks": ["codeblocks"],
    "git": ["git", "git-gui"],
}

FEATURED = ["steam", "ladybird", "libreoffice", "lunduke-city"]
ACCENTS = {
    "steam": (27, 40, 56),
    "ladybird": (32, 92, 110),
    "libreoffice": (24, 110, 62),
    "lunduke-city": (92, 58, 28),
}


def log(msg: str) -> None:
    print(msg, flush=True)


def fetch(url: str, dest: Path | None = None, timeout: int = 45) -> bytes | None:
    if url.startswith("/") or url.startswith("file:"):
        path = Path(url[5:] if url.startswith("file:") else url)
        if path.is_file():
            data = path.read_bytes()
            if dest is not None:
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(data)
            return data
        return None
    CACHE.mkdir(parents=True, exist_ok=True)
    key = hashlib_name(url)
    cached = CACHE / key
    if cached.is_file() and cached.stat().st_size > 0:
        data = cached.read_bytes()
        if dest is not None:
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(data)
        return data
    req = urllib.request.Request(url, headers={"User-Agent": UA})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            data = resp.read()
    except (urllib.error.URLError, TimeoutError, ValueError):
        return None
    if not data:
        return None
    cached.write_bytes(data)
    if dest is not None:
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data)
    return data


def hashlib_name(url: str) -> str:
    import hashlib

    return hashlib.sha256(url.encode()).hexdigest()


def parse_catalog(path: Path) -> list[dict]:
    apps: list[dict] = []
    current: dict | None = None
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if line.startswith("[App ") and line.endswith("]"):
            if current:
                apps.append(current)
            current = {"id": line[5:-1], "packages": [], "icons": [], "category": "", "source": ""}
            continue
        if current is None or not line or line.startswith("#") or "=" not in line:
            continue
        key, value = line.split("=", 1)
        if key == "Packages":
            current["packages"] = [p for p in value.split(";") if p]
        elif key == "Icon":
            current["icons"] = [p for p in value.split(";") if p]
        elif key == "Category":
            current["category"] = value
        elif key == "Source":
            current["source"] = value
        elif key == "Name":
            current["name"] = value
    if current:
        apps.append(current)
    return apps


def open_image(data: bytes) -> Image.Image | None:
    try:
        im = Image.open(io.BytesIO(data))
        im.load()
        return im.convert("RGBA")
    except Exception:
        return None


def save_icon(im: Image.Image, dest: Path) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    canvas = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
    fitted = im.copy()
    fitted.thumbnail((128, 128), Image.Resampling.LANCZOS)
    x = (128 - fitted.width) // 2
    y = (128 - fitted.height) // 2
    canvas.paste(fitted, (x, y), fitted)
    canvas.save(dest, format="PNG", optimize=True)
    pngquant = shutil.which("pngquant")
    if pngquant:
        subprocess.run(
            [pngquant, "--force", "--skip-if-larger", "--quality", "70-95", "--output", str(dest), str(dest)],
            check=False,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
    optipng = shutil.which("optipng")
    if optipng:
        subprocess.run([optipng, "-quiet", "-o2", str(dest)], check=False)


def save_shot(im: Image.Image, dest: Path) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    rgb = Image.new("RGB", im.size, (32, 32, 32))
    rgb.paste(im, mask=im.split()[-1] if im.mode == "RGBA" else None)
    rgb.thumbnail((960, 600), Image.Resampling.LANCZOS)
    rgb.save(dest, format="JPEG", quality=82, optimize=True, progressive=True)


def save_banner(src: Image.Image | None, accent: tuple[int, int, int], dest: Path) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    w, h = 1200, 280
    if src is not None:
        bg = src.convert("RGB")
        bg = ImageEnhance.Color(bg).enhance(1.05)
        # Cover-crop, then a light blur so the banner stays readable without going muddy.
        scale = max(w / bg.width, h / bg.height)
        bg = bg.resize((max(1, int(bg.width * scale)), max(1, int(bg.height * scale))), Image.Resampling.LANCZOS)
        left = (bg.width - w) // 2
        top = (bg.height - h) // 2
        bg = bg.crop((left, top, left + w, top + h)).filter(ImageFilter.GaussianBlur(3))
        overlay = Image.new("RGB", (w, h), accent)
        bg = Image.blend(bg, overlay, 0.12)
        shade = Image.new("L", (w, h), 0)
        # Darken the left side where the title sits.
        px = shade.load()
        for x in range(w):
            v = int(128 * (1 - x / w) + 18)
            for y in range(h):
                px[x, y] = min(255, v)
        dark = Image.new("RGB", (w, h), (8, 10, 16))
        bg = Image.composite(dark, bg, shade)
    else:
        bg = Image.new("RGB", (w, h), accent)
        px = bg.load()
        for x in range(w):
            t = x / max(1, w - 1)
            for y in range(h):
                u = y / max(1, h - 1)
                px[x, y] = (
                    int(accent[0] * (0.55 + 0.35 * t) * (0.85 + 0.15 * u)),
                    int(accent[1] * (0.55 + 0.35 * t) * (0.85 + 0.15 * u)),
                    int(accent[2] * (0.50 + 0.40 * t) * (0.85 + 0.15 * u)),
                )
    bg.save(dest, format="JPEG", quality=84, optimize=True, progressive=True)


def extract_dep11() -> tuple[dict[str, Path], dict[str, Path]]:
    by_pkg: dict[str, Path] = {}
    by_icon: dict[str, Path] = {}
    icon_dir = CACHE / "dep11-icons"
    icon_dir.mkdir(parents=True, exist_ok=True)
    for url in DEP11_ICON_URLS:
        data = fetch(url)
        if not data:
            log(f"warn: could not fetch {url}")
            continue
        with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
            tar.extractall(icon_dir)
    for path in icon_dir.rglob("*.png"):
        stem = path.stem
        if "_" in stem:
            pkg, icon = stem.split("_", 1)
            by_pkg.setdefault(pkg, path)
            by_icon.setdefault(icon, path)
        else:
            by_icon.setdefault(stem, path)
    log(f"DEP-11 icons: {len(by_pkg)} packages, {len(by_icon)} names")
    return by_pkg, by_icon


def theme_icon(name: str) -> Path | None:
    roots = [
        Path("/usr/share/icons/hicolor"),
        Path("/usr/share/icons/Humanity"),
        Path("/usr/share/icons/Adwaita"),
        Path("/usr/share/icons/WhiteSur"),
        Path("/usr/share/pixmaps"),
    ]
    sizes = ["128x128", "64x64", "256x256", "48x48", "scalable", "48", "64", "32", "128"]
    folders = ("apps", "applications", "categories", "mimetypes")
    for root in roots:
        if root.name == "pixmaps":
            for ext in (".png", ".svg", ".xpm"):
                cand = root / f"{name}{ext}"
                if cand.is_file():
                    return cand
            continue
        for size in sizes:
            for folder in folders:
                for ext in (".png", ".svg"):
                    cand = root / size / folder / f"{name}{ext}"
                    if cand.is_file():
                        return cand
        for folder in ("apps", "categories", "legacy"):
            for ext in (".png", ".svg"):
                cand = root / "scalable" / folder / f"{name}{ext}"
                if cand.is_file():
                    return cand
                cand = root / folder / "scalable" / f"{name}{ext}"
                if cand.is_file():
                    return cand
        # Humanity stores categories as categories/48/name.svg
        for folder in folders:
            for size in ("128", "64", "48", "32"):
                for ext in (".png", ".svg"):
                    cand = root / folder / size / f"{name}{ext}"
                    if cand.is_file():
                        return cand
    return None


def load_path_image(path: Path) -> Image.Image | None:
    if path.suffix.lower() == ".svg":
        rsvg = shutil.which("rsvg-convert")
        if not rsvg:
            return None
        with tempfile.NamedTemporaryFile(suffix=".png") as tmp:
            subprocess.run([rsvg, "-w", "128", "-h", "128", "-o", tmp.name, str(path)], check=False)
            try:
                return Image.open(tmp.name).convert("RGBA")
            except Exception:
                return None
    try:
        im = Image.open(path)
        im.load()
        return im.convert("RGBA")
    except Exception:
        convert = shutil.which("convert")
        if convert:
            out = Path(tempfile.mkdtemp()) / "icon.png"
            subprocess.run([convert, str(path), str(out)], check=False,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            try:
                im = Image.open(out)
                im.load()
                return im.convert("RGBA")
            except Exception:
                return None
        return None


def debian_deb_icon(package: str) -> Image.Image | None:
    page = fetch(f"https://packages.debian.org/trixie/amd64/{package}/download")
    if not page:
        page = fetch(f"https://packages.debian.org/trixie/all/{package}/download")
    if not page:
        return None
    html = page.decode("utf-8", "replace")
    match = re.search(r'href="(https?://[^"]+/' + re.escape(package) + r'_[^"]+_amd64\.deb)"', html)
    if not match:
        match = re.search(r'href="(https?://[^"]+/' + re.escape(package) + r'_[^"]+_all\.deb)"', html)
    if not match:
        return None
    deb = fetch(match.group(1), timeout=90)
    if not deb:
        return None
    with tempfile.TemporaryDirectory() as tmp:
        deb_path = Path(tmp) / "pkg.deb"
        deb_path.write_bytes(deb)
        extract = Path(tmp) / "root"
        extract.mkdir()
        subprocess.run(["dpkg-deb", "-x", str(deb_path), str(extract)], check=False)
        candidates: list[Path] = []
        for pattern in (
            "usr/share/icons/hicolor/128x128/apps/*",
            "usr/share/icons/hicolor/256x256/apps/*",
            "usr/share/icons/hicolor/64x64/apps/*",
            "usr/share/icons/hicolor/scalable/apps/*",
            "usr/share/pixmaps/*",
            "usr/share/*/icons/*",
        ):
            candidates.extend(extract.glob(pattern))
        if not candidates:
            candidates.extend(extract.rglob("*.png"))
            candidates.extend(extract.rglob("*.svg"))
            candidates.extend(extract.rglob("*.xpm"))
        ranked = []
        for cand in candidates:
            im = load_path_image(cand)
            if im is None or im.width < 32:
                continue
            ranked.append((im.width * im.height, im))
        if ranked:
            ranked.sort(key=lambda item: item[0], reverse=True)
            return ranked[0][1]
    return None


def refresh_icons(apps: list[dict]) -> None:
    by_pkg, by_icon = extract_dep11()
    missing = []
    for app in apps:
        dest = MEDIA / "icons" / f"{app['id']}.png"
        im = None
        for url in VENDOR_ICONS.get(app["id"], []):
            data = fetch(url)
            if data:
                im = open_image(data)
                if im:
                    break
        if im is None:
            pkgs = []
            for pkg in app["packages"]:
                pkgs.extend(PACKAGE_ALIASES.get(pkg, [pkg]))
            for pkg in pkgs:
                path = by_pkg.get(pkg)
                if path:
                    im = load_path_image(path)
                    if im:
                        break
        if im is None:
            for name in app["icons"] + app["packages"] + [app["id"]]:
                path = by_icon.get(name)
                if path:
                    im = load_path_image(path)
                    if im:
                        break
        if im is None:
            tried = []
            for pkg in app["packages"]:
                tried.extend([pkg, pkg + "-common", pkg + "-data", pkg + "-gtk"])
            for pkg in tried:
                im = debian_deb_icon(pkg)
                if im:
                    break
        if im is None:
            fallback_names = app["icons"] + [app["id"]]
            if app.get("category") == "games":
                fallback_names.append("applications-games")
            elif app.get("category") == "terminal":
                fallback_names.append("utilities-terminal")
            elif app.get("category") == "internet":
                fallback_names.append("applications-internet")
            for name in fallback_names:
                path = theme_icon(name)
                if path:
                    im = load_path_image(path)
                    if im:
                        break
        if im is None:
            missing.append(app["id"])
            continue
        save_icon(im, dest)
        log(f"icon {app['id']}")
    if missing:
        log("missing icons: " + ", ".join(missing))
    log(f"icons written: {len(apps) - len(missing)}/{len(apps)}")


def debian_shots(package: str) -> list[str]:
    data = fetch(f"https://screenshots.debian.net/json/package/{package}")
    if not data:
        return []
    try:
        payload = json.loads(data.decode())
    except json.JSONDecodeError:
        return []
    urls = []
    seen_versions = []
    for shot in payload.get("screenshots") or []:
        url = shot.get("screenshot_image_url") or shot.get("small_image_url")
        if url:
            urls.append(url)
            seen_versions.append(shot.get("version"))
        if len(urls) >= 4:
            break
    return urls


def flathub_shots(app_id: str) -> list[str]:
    fid = FLATHUB_IDS.get(app_id)
    if not fid:
        return []
    # The AppStream media endpoint is not stable; try a few common layouts.
    urls = []
    xml = fetch(f"https://dl.flathub.org/repo/appstream/x86_64/appstream.xml.gz")
    if xml:
        try:
            text = gzip.decompress(xml).decode("utf-8", "replace")
        except OSError:
            text = xml.decode("utf-8", "replace")
        block_start = text.find(f"<id>{fid}</id>")
        if block_start != -1:
            block = text[block_start : block_start + 20000]
            for match in re.finditer(r"<image[^>]*>(https://[^<]+)</image>", block):
                src = match.group(1)
                src = re.sub(r"image-(\d+)_[^/]+\.png$", r"image-\1_orig.png", src)
                urls.append(src)
                if len(urls) >= 4:
                    break
    return urls


def refresh_shots(apps: list[dict]) -> None:
    have = 0

    def one(app: dict) -> tuple[str, int]:
        urls: list[str] = []
        for pkg in app["packages"]:
            for alias in PACKAGE_ALIASES.get(pkg, [pkg]):
                urls.extend(debian_shots(alias))
                if urls:
                    break
            if urls:
                break
        if not urls:
            urls.extend(flathub_shots(app["id"]))
        if not urls:
            urls.extend(VENDOR_SHOTS.get(app["id"], []))
        saved = 0
        out_dir = MEDIA / "screenshots" / app["id"]
        if out_dir.exists():
            shutil.rmtree(out_dir)
        for url in urls:
            if saved >= 4:
                break
            data = fetch(url, timeout=60)
            if not data:
                continue
            im = open_image(data)
            if im is None or im.width < 400 or im.height < 240:
                continue
            aspect = im.width / max(1, im.height)
            if aspect < 0.7 or aspect > 2.8:
                continue
            # Prefer orig Flathub shots when a thumbnail URL was returned.
            save_shot(im, out_dir / f"{saved + 1}.jpg")
            saved += 1
        return app["id"], saved

    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        for app_id, saved in pool.map(one, apps):
            if saved:
                have += 1
                log(f"shots {app_id}: {saved}")
    log(f"apps with screenshots: {have}/{len(apps)}")


def refresh_banners(apps: list[dict]) -> None:
    by_id = {app["id"]: app for app in apps}
    banner_dir = MEDIA / "banners"
    if banner_dir.exists():
        shutil.rmtree(banner_dir)
    banner_dir.mkdir(parents=True, exist_ok=True)
    for app_id in FEATURED:
        src = None
        shot_dir = MEDIA / "screenshots" / app_id
        if shot_dir.is_dir():
            shots = sorted(shot_dir.glob("*.jpg"))
            if shots:
                src = Image.open(shots[0]).convert("RGB")
        if src is None:
            icon = MEDIA / "icons" / f"{app_id}.png"
            if icon.is_file():
                src = Image.open(icon).convert("RGBA")
        accent = ACCENTS.get(app_id, (40, 70, 110))
        save_banner(src, accent, banner_dir / f"{app_id}.jpg")
        log(f"banner {app_id} ({'screenshot' if src is not None else 'accent'})")
        _ = by_id.get(app_id)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--icons-only", action="store_true")
    parser.add_argument("--shots-only", action="store_true")
    args = parser.parse_args()
    apps = parse_catalog(CATALOG)
    MEDIA.mkdir(parents=True, exist_ok=True)
    if not args.shots_only:
        refresh_icons(apps)
    if not args.icons_only:
        refresh_shots(apps)
        refresh_banners(apps)
    (MEDIA / "README.md").write_text(
        "# Bundled catalog media\n\n"
        "Icons, screenshots and featured banners shipped with the Software Center.\n"
        "Refresh with `tools/refresh-media.py`. Nothing is downloaded at runtime.\n",
        encoding="utf-8",
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
