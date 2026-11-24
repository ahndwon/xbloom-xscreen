// compiled into the native back-chevron test (test_build_src = no)
#define XB_BOARD_TRGB21 1
#include <lvgl.h>
// The native LVGL is built without the QR-code extra (LV_USE_QRCODE 0): a same-size placeholder
// box keeps the Setup layout (the chevron overlap check sees the real geometry).
static lv_obj_t* lv_qrcode_create(lv_obj_t* parent, lv_coord_t size, lv_color_t, lv_color_t) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, size, size);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  return o;
}
static lv_res_t lv_qrcode_update(lv_obj_t*, const void*, uint32_t) { return LV_RES_OK; }
#include "../../src/ui/screens_setup.cpp"
