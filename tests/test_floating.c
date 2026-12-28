#include "native_panel.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                       \
  do {                                                                         \
    if (!(condition)) {                                                        \
      fprintf(stderr, "check failed at line %d: %s\n", __LINE__, #condition);  \
      exit(EXIT_FAILURE);                                                      \
    }                                                                          \
  } while (0)

static xcb_atom_t atom(xcb_connection_t *connection, const char *name) {
  xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(
      connection,
      xcb_intern_atom(connection, 0, (uint16_t)strlen(name), name),
      NULL);
  CHECK(reply != NULL);
  xcb_atom_t result = reply->atom;
  free(reply);
  return result;
}

static uint32_t
pixelAt(xcb_connection_t *c, xcb_window_t w, int16_t x, int16_t y) {
  xcb_get_image_reply_t *r = xcb_get_image_reply(
      c,
      xcb_get_image(c, XCB_IMAGE_FORMAT_Z_PIXMAP, w, x, y, 1, 1, UINT32_MAX),
      NULL);
  CHECK(r && r->depth == 32 && xcb_get_image_data_length(r) == 4);
  uint32_t value;
  memcpy(&value, xcb_get_image_data(r), 4);
  free(r);
  return value;
}

static bool hit(NativePanel *p, int x, int y) {
  xcb_button_press_event_t e = {0};
  e.response_type = XCB_BUTTON_PRESS;
  e.event = nativePanelWindow(p);
  e.event_x = (int16_t)x;
  e.event_y = (int16_t)y;
  e.detail = 1;
  char command[64] = {0};
  bool redraw = false;
  bool handled = nativePanelHandleEvent(
      p, (xcb_generic_event_t *)&e, command, sizeof(command), &redraw);
  CHECK(!handled || !strcmp(command, "test"));
  return handled;
}

int main(void) {
  xcb_connection_t *c = xcb_connect(NULL, NULL);
  CHECK(!xcb_connection_has_error(c));
  xcb_screen_t *screen = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
  PanelConfig cfg;
  configDefaults(&cfg);
  cfg.panelTransparent = true;
  cfg.moduleTray = MODULE_AUTO;
  cfg.height = 40;
  cfg.moduleRadius = 10;
  cfg.moduleMarginY = 4;
  cfg.panelMarginX = 8;
  strcpy(cfg.colorPanelBg, "#14141E");
  char error[256];
  NativePanel *panel = nativePanelCreate(c, screen, &cfg, error, sizeof(error));
  CHECK(panel);
  PanelState state = {0};
  strcpy(state.launcher, "%{B#123456}%{A1:test:}%{O10}Text%{O10}%{A}%{B-}");
  CHECK(nativePanelDraw(panel, &state) == 0);
  xcb_window_t w = nativePanelWindow(panel);
  CHECK(pixelAt(c, w, 0, 0) == 0xff14141eU);
  CHECK(!nativePanelOwnsTray(panel));
  nativePanelTick(panel);
  CHECK(!nativePanelOwnsTray(panel));
  nativePanelTick(panel);
  CHECK(nativePanelOwnsTray(panel));
  int left, width;
  CHECK(nativePanelActionBounds(panel, "test", &left, &width));
  CHECK(left == 8 && width > 20);
  int right = left + width - 1;
  CHECK(!hit(panel, left, 4) && !hit(panel, right, 4));
  CHECK(!hit(panel, left, 35) && !hit(panel, right, 35));
  CHECK(hit(panel, left, 20) && hit(panel, right, 20));
  CHECK(hit(panel, left + 10, 4) && !hit(panel, left + 10, 3));
  CHECK(!hit(panel, right + 1, 20));
  xcb_atom_t cm = atom(c, "_NET_WM_CM_S0");
  for (unsigned i = 0; i < 3; i++) {
    bool on = i != 1;
    xcb_set_selection_owner(c, on ? w : XCB_NONE, cm, XCB_CURRENT_TIME);
    nativePanelTick(panel);
    CHECK(nativePanelDraw(panel, &state) == 0);
    CHECK(pixelAt(c, w, 0, 0) == (on ? 0U : 0xff14141eU));
  }
  nativePanelDestroy(panel);
  cfg.moduleRadius = 0;
  cfg.panelTransparent = false;
  panel = nativePanelCreate(c, screen, &cfg, error, sizeof(error));
  CHECK(panel && nativePanelDraw(panel, &state) == 0);
  CHECK(hit(panel, left, 4) && hit(panel, right, 35));
  nativePanelDestroy(panel);
  cfg.panelTransparent = true;
  cfg.underline = 0;
  strcpy(state.launcher,
         "%{B#123456}%{U#ABCDEF}%{+u}%{A1:test:}    %{A}%{-u}%{B-}");
  strcpy(state.workspace,
         "%{B#123456}%{U#ABCDEF}%{+w}%{A1:ws:}    %{A}%{-u}%{B-}");
  static const struct {
    int requested, height, expected;
  } LINES[] = {{0, 40, 0},
               {2, 40, 2},
               {3, 40, 3},
               {32, 40, 4},
               {32, 50, 5},
               {32, 24, 2}};
  for (size_t i = 0; i < sizeof(LINES) / sizeof(LINES[0]); i++) {
    cfg.workspaceUnderline = LINES[i].requested;
    cfg.height = LINES[i].height;
    int bottom = cfg.height - cfg.moduleMarginY - 1;
    int thickness = LINES[i].expected;
    panel = nativePanelCreate(c, screen, &cfg, error, sizeof(error));
    CHECK(panel && nativePanelDraw(panel, &state) == 0);
    w = nativePanelWindow(panel);
    CHECK(nativePanelActionBounds(panel, "test", &left, &width));
    CHECK(pixelAt(c, w, (int16_t)(left + width / 2), (int16_t)bottom) ==
          0xff123456U);
    CHECK(nativePanelActionBounds(panel, "ws", &left, &width));
    for (int row = 0; row <= thickness; row++)
      CHECK(
          pixelAt(c, w, (int16_t)(left + width / 2), (int16_t)(bottom - row)) ==
          (row < thickness ? 0xffabcdefU : 0xff123456U));
    nativePanelDestroy(panel);
  }
  xcb_disconnect(c);
  return 0;
}
