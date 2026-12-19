# Bundled catalog media

The Software Center ships real icons, screenshots and featured banners so the
window never downloads artwork at runtime.

    data/media/icons/<app-id>.png
    data/media/screenshots/<app-id>/1.jpg …
    data/media/banners/<app-id>.jpg
    data/media/ui/<icon-name>.png

Refresh from Debian DEP-11, screenshots.debian.net, Flathub and upstream pages:

    tools/refresh-media.py

Icon fallback in the window: bundled real icon, then the GTK icon theme, then a
generic package icon or a drawn monogram.
