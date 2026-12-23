// SPDX-License-Identifier: GPL-3.0-or-later

#include "style.hpp"

namespace lcos {
namespace sc {

// Layout only. Every colour is a theme colour (or derived from one), so the
// window follows Clearlooks-Phenix, LCOS Clearlooks Dark or any other theme.
// textview.monospace is set in code, and repeated here, because Clearlooks
// does not give that class a monospace font. Without this rule the apt log
// is drawn in the theme's proportional font.
const char kCss[] = R"CSS(
.sc-page { padding: 18px 16px 22px 16px; }
.sc-content, .sc-content viewport { background-color: @theme_base_color; }
.sc-sidebar { background-color: @theme_bg_color; }
.sc-sidebar row { border-radius: 0; }
.sc-sidebar-heading { opacity: 0.6; }
.sc-count {
  padding: 0 7px; border-radius: 9px;
  background-color: alpha(@theme_fg_color, 0.08);
}
.sc-sidebar row:selected .sc-count { background-color: alpha(@theme_selected_fg_color, 0.25); }
.sc-section { font-size: 1.15em; }
button.sc-tile {
  background-image: none;
  background-color: @theme_base_color;
  border: 1px solid alpha(@theme_fg_color, 0.16);
  border-radius: 5px;
  box-shadow: 0 1px 2px alpha(black, 0.10);
  padding: 0;
}
button.sc-tile:hover {
  background-color: mix(@theme_base_color, @theme_selected_bg_color, 0.10);
  border-color: @theme_selected_bg_color;
  box-shadow: 0 6px 14px alpha(black, 0.18);
}
button.sc-tile-action {
  padding: 3px 12px;
  border-radius: 4px;
  background-image: linear-gradient(to bottom, shade(@theme_selected_bg_color, 1.12), shade(@theme_selected_bg_color, 0.82));
  border: 1px solid shade(@theme_selected_bg_color, 0.62);
  color: @theme_selected_fg_color;
}
button.sc-tile-action label { color: @theme_selected_fg_color; }
button.sc-shot-thumb {
  padding: 2px;
  border-radius: 3px;
}
button.sc-tile:active {
  background-color: mix(@theme_base_color, @theme_selected_bg_color, 0.22);
  border-color: @theme_selected_bg_color;
  box-shadow: inset 0 1px 3px alpha(black, 0.18);
}
button.sc-tile:focus {
  border-color: @theme_selected_bg_color;
  box-shadow: 0 0 0 2px alpha(@theme_selected_bg_color, 0.45);
}
.sc-chip {
  padding: 1px 8px; border-radius: 9px;
  background-color: alpha(@theme_fg_color, 0.07);
  border: 1px solid alpha(@theme_fg_color, 0.12);
}
.sc-chip-vendor {
  background-color: alpha(@theme_selected_bg_color, 0.18);
  border-color: alpha(@theme_selected_bg_color, 0.55);
}
.sc-chip-alpha {
  background-color: alpha(#e8a33a, 0.22);
  border-color: alpha(#c98510, 0.7);
}
.sc-installed { color: mix(@theme_fg_color, #2e8b3a, 0.7); font-weight: bold; }
.sc-card {
  padding: 18px;
  border-radius: 6px;
  background-color: mix(@theme_base_color, @theme_bg_color, 0.55);
  border: 1px solid alpha(@theme_fg_color, 0.14);
}
.sc-note, .sc-note-warn {
  padding: 10px 14px; border-radius: 5px;
  background-color: alpha(@theme_selected_bg_color, 0.14);
  border: 1px solid alpha(@theme_selected_bg_color, 0.5);
}
.sc-note-warn {
  background-color: alpha(#e8a33a, 0.16);
  border-color: alpha(#c98510, 0.6);
}
.sc-step-number {
  background-color: @theme_selected_bg_color;
  border-radius: 10px;
  min-width: 20px;
}
.sc-statusbar { padding: 3px 10px; }
.sc-list row { border-bottom: 1px solid alpha(@theme_fg_color, 0.08); }
button.sc-big-button { border-radius: 5px; }

button.sc-big-button.suggested-action, .sc-go.suggested-action {
  background-image: linear-gradient(to bottom, shade(@theme_selected_bg_color, 1.12), shade(@theme_selected_bg_color, 0.82));
  border: 1px solid shade(@theme_selected_bg_color, 0.62);
  color: @theme_selected_fg_color;
  box-shadow: inset 0 1px alpha(white, 0.35);
}
button.sc-big-button.suggested-action:hover, .sc-go.suggested-action:hover {
  background-image: linear-gradient(to bottom, shade(@theme_selected_bg_color, 1.22), shade(@theme_selected_bg_color, 0.9));
}
button.sc-big-button.suggested-action:active, .sc-go.suggested-action:active {
  background-image: linear-gradient(to bottom, shade(@theme_selected_bg_color, 0.82), shade(@theme_selected_bg_color, 0.7));
  box-shadow: inset 0 1px 3px alpha(black, 0.28);
}
button.sc-big-button.destructive-action:active, .sc-go.destructive-action:active {
  background-image: linear-gradient(to bottom, #a8352b, #7d241c);
  box-shadow: inset 0 1px 3px alpha(black, 0.28);
}
button.sc-big-button.suggested-action label, .sc-go.suggested-action label { color: @theme_selected_fg_color; }
button.sc-big-button.destructive-action, .sc-go.destructive-action {
  background-image: linear-gradient(to bottom, #d9655a, #a8352b);
  border: 1px solid #7d241c;
  color: white;
}
button.sc-big-button.destructive-action label, .sc-go.destructive-action label { color: white; }
button.sc-remove {
  background-image: linear-gradient(to bottom, shade(@theme_bg_color, 1.06), shade(@theme_bg_color, 0.94));
  border: 1px solid alpha(@theme_fg_color, 0.28);
  border-radius: 4px;
}

textview.sc-log,
textview.sc-log text,
textview.monospace,
textview.monospace text {
  font-family: monospace;
}
)CSS";

}  // namespace sc
}  // namespace lcos
