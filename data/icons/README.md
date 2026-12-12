# LCOS Software Center application icon

A retail software box with a die-cut window showing a 3.5" floppy disk, as hicolor PNGs:

    data/icons/hicolor/<size>x<size>/apps/org.lunduke.LcosSoftwareCenter.png

Sizes shipped: 16, 22, 24, 32, 48, 64, 128, 256 and 512 (meson installs every one of them).

- 16, 22 and 24 are separate pixel-aligned drawings.
- 32, 48 and 64 are the simplified art (no label lines).
- 128, 256 and 512 are the full art.

Do **not** add a scalable app SVG to hicolor: GTK prefers SVG over PNG and would ignore the
hand-tuned small rasters (same approach as Lunduke Paint, Lunduke Edit and Lunduke Video Editor).

The SVG sources are in data/icons/source/ and are not installed:
org.lunduke.LcosSoftwareCenter.svg (full art, 128 to 512), -32-64.svg (simplified art, 32 to 64),
and -24/-22/-16.svg (pixel drawings).
