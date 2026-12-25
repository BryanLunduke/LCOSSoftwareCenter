# Software Install-inator

An easy, visual way to add and remove hand-picked software on the Lunduke
Computer Operating System. Sibling of LCOS Command Center.

* C++17, gtkmm 3.24, Meson, X11. App ID `org.lunduke.LcosSoftwareCenter`,
  binary `lcos-software-center`, helper `lcos-software-center-priv`.
* Catalog: `data/catalog.ini`. The helper accepts a catalog id only and reads
  that file itself. It never takes a package name or a URL from the window.
* Bundled icons, screenshots and featured banners: `data/media/`. Refresh with
  `tools/refresh-media.py`.
* Install and remove go through `pkexec` and apt. Removals use `apt-get remove`
  (never purge) and are refused when they would remove an essential, required
  or important package, or `lcos-base` or `lcos-desktop`.

```sh
meson setup _build && meson compile -C _build && meson test -C _build
./_build/lcos-software-center
packaging/build-deb.sh
```

Screenshots in `screenshots/` are the approved mockup (Clearlooks-Phenix, and
`dark-*` for LCOS Clearlooks Dark). See [DESIGN.md](DESIGN.md).

License: GPL-3.0-or-later.
