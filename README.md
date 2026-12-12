# LCOS Software Center (mockup)

An easy, visual way to add and remove hand-picked software on the Lunduke
Computer Operating System. Sibling of LCOS Command Center.

**This is a mockup.** It runs, and its catalog is real, but installs and removals
are simulated. See [DESIGN.md](DESIGN.md).

* C++17, gtkmm 3.24, Meson, X11. App ID `org.lunduke.LcosSoftwareCenter`, binary `lcos-software-center`.
* Catalog: `data/catalog.ini`. Privileged helper (mock): `lcos-software-center-priv` via pkexec.

```sh
meson setup _build && meson compile -C _build && meson test -C _build
./_build/lcos-software-center
```

Screenshots are in `screenshots/` (Clearlooks-Phenix, the LCOS default; `dark-*` use LCOS Clearlooks Dark).

License: GPL-3.0-or-later.
