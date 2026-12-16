// Access to the RGB panel's ESP-IDF handle, which Arduino_ESP32RGBPanel keeps private.
// Needed to call esp_lcd_rgb_panel_restart() after flash (NVS) writes: while flash is
// being written the bounce-buffer refill can't run, and the picture can stay shifted
// with noise until the LCD DMA is restarted.
//
// Uses the explicit-template-instantiation rule (access checks don't apply to the
// template arguments of an explicit instantiation), so the library stays unmodified.
#pragma once
#include <Arduino_GFX_Library.h>
#include <esp_lcd_panel_rgb.h>

struct RgbPanelHandleTag {
  typedef esp_lcd_panel_handle_t Arduino_ESP32RGBPanel::*type;
  friend type rgbHandleMember(RgbPanelHandleTag);
};
template <typename Tag, typename Tag::type M>
struct RgbPanelRob { friend typename Tag::type rgbHandleMember(Tag) { return M; } };
template struct RgbPanelRob<RgbPanelHandleTag, &Arduino_ESP32RGBPanel::_panel_handle>;

inline esp_lcd_panel_handle_t rgbPanelHandle(Arduino_ESP32RGBPanel *p) { return p->*rgbHandleMember(RgbPanelHandleTag()); }
