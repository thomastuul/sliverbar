#include "native_tray.h"

#include "panel.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TRAY_ICONS 64
#define SYSTEM_TRAY_REQUEST_DOCK 0
#define XEMBED_EMBEDDED_NOTIFY 0
#define XEMBED_WINDOW_ACTIVATE 1
#define XEMBED_MAPPED (1U << 0)

typedef struct {
  xcb_window_t window;
  xcb_window_t container;
  xcb_window_t anchoredMenu;
  int width;
  bool mapped;
  bool embedded;
} TrayIcon;

struct NativeTray {
  xcb_connection_t *connection;
  xcb_screen_t *screen;
  xcb_window_t panelWindow;
  xcb_window_t hostWindow;
  xcb_atom_t selection;
  xcb_atom_t opcode;
  xcb_atom_t manager;
  xcb_atom_t xembed;
  xcb_atom_t xembedInfo;
  xcb_atom_t clientLeader, windowType, popupMenu;
  int panelHeight;
  int iconHeight;
  int gap;
  int layoutX, layoutY;
  int layoutRight;
  bool available;
  bool ownsSelection;
  bool visible;
  unsigned retryTicks;
  TrayIcon icons[MAX_TRAY_ICONS];
  size_t iconCount;
};

static xcb_atom_t internAtom(xcb_connection_t *connection, const char *name) {
  xcb_intern_atom_cookie_t cookie =
      xcb_intern_atom(connection, 0, (uint16_t)strlen(name), name);
  xcb_intern_atom_reply_t *reply =
      xcb_intern_atom_reply(connection, cookie, NULL);
  xcb_atom_t result = reply ? reply->atom : XCB_ATOM_NONE;
  free(reply);
  return result;
}

static uint32_t backgroundPixel(xcb_connection_t *connection,
                                xcb_screen_t *screen,
                                const char *background) {
  unsigned red, green, blue;
  if (!background || strlen(background) != 7 ||
      sscanf(background, "#%02x%02x%02x", &red, &green, &blue) != 3)
    return screen->black_pixel;
  xcb_alloc_color_reply_t *reply =
      xcb_alloc_color_reply(connection,
                            xcb_alloc_color(connection,
                                            screen->default_colormap,
                                            (uint16_t)(red * 257U),
                                            (uint16_t)(green * 257U),
                                            (uint16_t)(blue * 257U)),
                            NULL);
  uint32_t pixel = reply ? reply->pixel : screen->black_pixel;
  free(reply);
  return pixel;
}

static bool hasIcon(const NativeTray *tray, xcb_window_t window) {
  for (size_t i = 0; i < tray->iconCount; i++)
    if (tray->icons[i].window == window)
      return true;
  return false;
}

static bool iconMapped(NativeTray *tray, xcb_window_t window) {
  xcb_get_property_cookie_t cookie = xcb_get_property(
      tray->connection, 0, window, tray->xembedInfo, tray->xembedInfo, 0, 2);
  xcb_get_property_reply_t *reply =
      xcb_get_property_reply(tray->connection, cookie, NULL);
  bool mapped = true;
  if (reply &&
      xcb_get_property_value_length(reply) >= (int)(2 * sizeof(uint32_t))) {
    const uint32_t *values = xcb_get_property_value(reply);
    mapped = (values[1] & XEMBED_MAPPED) != 0;
  }
  free(reply);
  return mapped;
}

static void sendXembed(NativeTray *tray,
                       const TrayIcon *icon,
                       uint32_t opcode,
                       uint32_t data1) {
  xcb_client_message_event_t message = {0};
  message.response_type = XCB_CLIENT_MESSAGE;
  message.format = 32;
  message.window = icon->window;
  message.type = tray->xembed;
  message.data.data32[0] = XCB_CURRENT_TIME;
  message.data.data32[1] = opcode;
  message.data.data32[2] = 0;
  message.data.data32[3] = data1;
  message.data.data32[4] = 0;
  xcb_send_event(tray->connection,
                 0,
                 icon->window,
                 XCB_EVENT_MASK_NO_EVENT,
                 (const char *)&message);
}

static int scaledWidth(NativeTray *tray, xcb_window_t window) {
  xcb_get_geometry_reply_t *geometry = xcb_get_geometry_reply(
      tray->connection, xcb_get_geometry(tray->connection, window), NULL);
  int width = tray->iconHeight;
  if (geometry && geometry->height > 0) {
    int64_t scaled =
        (int64_t)geometry->width * tray->iconHeight / geometry->height;
    if (scaled < tray->iconHeight)
      scaled = tray->iconHeight;
    int64_t maximum = (int64_t)tray->iconHeight * 2;
    if (scaled > maximum)
      scaled = maximum;
    width = (int)scaled;
  }
  free(geometry);
  return width;
}

static void sendConfigure(NativeTray *tray,
                          const TrayIcon *icon,
                          int offsetX,
                          int offsetY) {
  xcb_configure_notify_event_t configured = {0};
  configured.response_type = XCB_CONFIGURE_NOTIFY;
  configured.event = icon->window;
  configured.window = icon->window;
  // The actual child stays at (0,0) in its container. GTK uses the synthetic
  // ConfigureNotify in root coordinates to position menus beside the icon.
  configured.x = (int16_t)(tray->layoutX + offsetX);
  configured.y = (int16_t)(tray->layoutY + offsetY);
  configured.width = (uint16_t)icon->width;
  configured.height = (uint16_t)tray->iconHeight;
  configured.border_width = 0;
  configured.above_sibling = XCB_WINDOW_NONE;
  configured.override_redirect = 0;
  xcb_send_event(tray->connection,
                 0,
                 icon->window,
                 XCB_EVENT_MASK_STRUCTURE_NOTIFY,
                 (const char *)&configured);
}

static bool checkedRequest(xcb_connection_t *connection,
                           xcb_void_cookie_t cookie) {
  xcb_generic_error_t *error = xcb_request_check(connection, cookie);
  bool succeeded = error == NULL;
  free(error);
  return succeeded;
}

static void discardIcon(NativeTray *tray,
                        const TrayIcon *icon,
                        bool eventSelected,
                        bool saved) {
  if (saved)
    xcb_change_save_set(tray->connection, XCB_SET_MODE_DELETE, icon->window);
  if (eventSelected) {
    uint32_t eventMask = XCB_EVENT_MASK_NO_EVENT;
    xcb_change_window_attributes(
        tray->connection, icon->window, XCB_CW_EVENT_MASK, &eventMask);
  }
  xcb_destroy_window(tray->connection, icon->container);
  xcb_flush(tray->connection);
}

static bool dockIcon(NativeTray *tray, xcb_window_t window) {
  if (getenv("SLIVERBAR_DEBUG"))
    logMessage("DEBUG", "tray request %u", window);
  if (!tray->ownsSelection || window == XCB_WINDOW_NONE ||
      hasIcon(tray, window) || tray->iconCount >= MAX_TRAY_ICONS)
    return false;
  TrayIcon icon = {.window = window,
                   .width = scaledWidth(tray, window),
                   .container = xcb_generate_id(tray->connection)};
  uint32_t containerValues[] = {XCB_BACK_PIXMAP_PARENT_RELATIVE,
                                XCB_EVENT_MASK_STRUCTURE_NOTIFY |
                                    XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY};
  if (!checkedRequest(
          tray->connection,
          xcb_create_window_checked(tray->connection,
                                    tray->screen->root_depth,
                                    icon.container,
                                    tray->hostWindow,
                                    0,
                                    0,
                                    (uint16_t)icon.width,
                                    (uint16_t)tray->iconHeight,
                                    0,
                                    XCB_WINDOW_CLASS_INPUT_OUTPUT,
                                    tray->screen->root_visual,
                                    XCB_CW_BACK_PIXMAP | XCB_CW_EVENT_MASK,
                                    containerValues)))
    return false;
  uint32_t eventMask =
      XCB_EVENT_MASK_PROPERTY_CHANGE | XCB_EVENT_MASK_STRUCTURE_NOTIFY;
  if (!checkedRequest(
          tray->connection,
          xcb_change_window_attributes_checked(
              tray->connection, window, XCB_CW_EVENT_MASK, &eventMask))) {
    discardIcon(tray, &icon, false, false);
    return false;
  }
  /* Subscribe before reading so visibility changes cannot be missed. */
  icon.mapped = iconMapped(tray, window);
  xcb_change_save_set(tray->connection, XCB_SET_MODE_INSERT, window);
  if (!checkedRequest(tray->connection,
                      xcb_reparent_window_checked(
                          tray->connection, window, icon.container, 0, 0))) {
    discardIcon(tray, &icon, true, true);
    return false;
  }
  tray->icons[tray->iconCount++] = icon;
  TrayIcon *embeddedIcon = &tray->icons[tray->iconCount - 1];
  int width = nativeTrayWidth(tray);
  nativeTrayLayout(tray, tray->layoutRight - width);
  sendXembed(
      tray, embeddedIcon, XEMBED_EMBEDDED_NOTIFY, embeddedIcon->container);
  embeddedIcon->embedded = true;
  nativeTrayLayout(tray, tray->layoutX);
  sendXembed(tray, embeddedIcon, XEMBED_WINDOW_ACTIVATE, 0);
  xcb_flush(tray->connection);
  return true;
}

static bool removeIcon(NativeTray *tray, xcb_window_t window, bool reparent) {
  for (size_t i = 0; i < tray->iconCount; i++) {
    if (tray->icons[i].window != window)
      continue;
    if (reparent) {
      xcb_unmap_window(tray->connection, window);
      xcb_reparent_window(tray->connection, window, tray->screen->root, 0, 0);
      xcb_change_save_set(tray->connection, XCB_SET_MODE_DELETE, window);
    }
    xcb_destroy_window(tray->connection, tray->icons[i].container);
    memmove(&tray->icons[i],
            &tray->icons[i + 1],
            (tray->iconCount - i - 1) * sizeof(tray->icons[0]));
    tray->iconCount--;
    if (!nativeTrayWidth(tray))
      nativeTrayLayout(tray, tray->layoutX);
    xcb_flush(tray->connection);
    return true;
  }
  return false;
}

NativeTray *nativeTrayCreate(xcb_connection_t *connection,
                             xcb_screen_t *screen,
                             xcb_window_t panelWindow,
                             int panelHeight,
                             const char *background) {
  NativeTray *tray = calloc(1, sizeof(*tray));
  if (!tray)
    return NULL;
  tray->connection = connection;
  tray->screen = screen;
  tray->panelWindow = panelWindow;
  tray->panelHeight = panelHeight;
  tray->iconHeight = panelHeight > 2 ? panelHeight - 2 : panelHeight;
  tray->gap = 1;
  tray->visible = true;
  unsigned screenNumber = 0;
  xcb_screen_iterator_t screens =
      xcb_setup_roots_iterator(xcb_get_setup(connection));
  while (screens.rem && screens.data->root != screen->root) {
    xcb_screen_next(&screens);
    screenNumber++;
  }
  char selectionName[64];
  snprintf(selectionName,
           sizeof(selectionName),
           "_NET_SYSTEM_TRAY_S%u",
           screenNumber);
  tray->selection = internAtom(connection, selectionName);
  tray->opcode = internAtom(connection, "_NET_SYSTEM_TRAY_OPCODE");
  tray->manager = internAtom(connection, "MANAGER");
  tray->clientLeader = internAtom(connection, "WM_CLIENT_LEADER");
  tray->windowType = internAtom(connection, "_NET_WM_WINDOW_TYPE");
  tray->popupMenu = internAtom(connection, "_NET_WM_WINDOW_TYPE_POPUP_MENU");
  tray->xembed = internAtom(connection, "_XEMBED");
  tray->xembedInfo = internAtom(connection, "_XEMBED_INFO");
  tray->hostWindow = xcb_generate_id(connection);
  uint32_t hostValues[] = {backgroundPixel(connection, screen, background),
                           1,
                           XCB_EVENT_MASK_STRUCTURE_NOTIFY |
                               XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY};
  xcb_create_window(connection,
                    screen->root_depth,
                    tray->hostWindow,
                    screen->root,
                    0,
                    0,
                    1,
                    (uint16_t)panelHeight,
                    0,
                    XCB_WINDOW_CLASS_INPUT_OUTPUT,
                    screen->root_visual,
                    XCB_CW_BACK_PIXEL | XCB_CW_OVERRIDE_REDIRECT |
                        XCB_CW_EVENT_MASK,
                    hostValues);
  static const char WINDOW_CLASS[] = "sliverbar\0Sliverbar";
  xcb_change_property(connection,
                      XCB_PROP_MODE_REPLACE,
                      tray->hostWindow,
                      XCB_ATOM_WM_CLASS,
                      XCB_ATOM_STRING,
                      8,
                      sizeof(WINDOW_CLASS),
                      WINDOW_CLASS);
  xcb_atom_t windowType = internAtom(connection, "_NET_WM_WINDOW_TYPE");
  xcb_atom_t dockType = internAtom(connection, "_NET_WM_WINDOW_TYPE_DOCK");
  if (windowType != XCB_ATOM_NONE && dockType != XCB_ATOM_NONE)
    xcb_change_property(connection,
                        XCB_PROP_MODE_REPLACE,
                        tray->hostWindow,
                        windowType,
                        XCB_ATOM_ATOM,
                        32,
                        1,
                        &dockType);
  xcb_get_selection_owner_reply_t *owner = xcb_get_selection_owner_reply(
      connection, xcb_get_selection_owner(connection, tray->selection), NULL);
  bool available = owner && owner->owner == XCB_WINDOW_NONE;
  free(owner);
  if (!available) {
    logMessage("WARNING",
               "another system tray manager already owns %s",
               selectionName);
    return tray;
  }
  tray->available = true;
  return tray;
}

static void announceTray(NativeTray *tray) {
  xcb_client_message_event_t manager = {0};
  manager.response_type = XCB_CLIENT_MESSAGE;
  manager.format = 32;
  manager.window = tray->screen->root;
  manager.type = tray->manager;
  manager.data.data32[0] = XCB_CURRENT_TIME;
  manager.data.data32[1] = tray->selection;
  manager.data.data32[2] = tray->hostWindow;
  xcb_send_event(tray->connection,
                 0,
                 tray->screen->root,
                 XCB_EVENT_MASK_STRUCTURE_NOTIFY,
                 (const char *)&manager);
  xcb_flush(tray->connection);
}

// Some XEmbed clients miss MANAGER while releasing the previous host.
// Repeat twice without reclaiming the selection or duplicating docked icons.
void nativeTrayRetryAnnouncement(NativeTray *tray) {
  if (!tray || !tray->ownsSelection || !tray->retryTicks)
    return;
  tray->retryTicks--;
  if (tray->retryTicks == 1)
    return;
  xcb_get_selection_owner_reply_t *owner = xcb_get_selection_owner_reply(
      tray->connection,
      xcb_get_selection_owner(tray->connection, tray->selection),
      NULL);
  if (owner && owner->owner == tray->hostWindow)
    announceTray(tray);
  free(owner);
}

bool nativeTrayAcquire(NativeTray *tray) {
  if (!tray || !tray->available)
    return false;
  if (tray->ownsSelection)
    return true;
  // Another manager may have appeared during the startup grace period.
  xcb_get_selection_owner_reply_t *current = xcb_get_selection_owner_reply(
      tray->connection,
      xcb_get_selection_owner(tray->connection, tray->selection),
      NULL);
  bool vacant = current && current->owner == XCB_NONE;
  free(current);
  if (!vacant) {
    tray->available = false;
    return false;
  }
  uint32_t orientation = 0;
  xcb_change_property(
      tray->connection,
      XCB_PROP_MODE_REPLACE,
      tray->hostWindow,
      internAtom(tray->connection, "_NET_SYSTEM_TRAY_ORIENTATION"),
      XCB_ATOM_CARDINAL,
      32,
      1,
      &orientation);
  xcb_atom_t visualId = internAtom(tray->connection, "VISUALID");
  uint32_t visual = tray->screen->root_visual;
  xcb_change_property(tray->connection,
                      XCB_PROP_MODE_REPLACE,
                      tray->hostWindow,
                      internAtom(tray->connection, "_NET_SYSTEM_TRAY_VISUAL"),
                      visualId,
                      32,
                      1,
                      &visual);
  xcb_set_selection_owner(
      tray->connection, tray->hostWindow, tray->selection, XCB_CURRENT_TIME);
  xcb_flush(tray->connection);
  xcb_get_selection_owner_reply_t *owner = xcb_get_selection_owner_reply(
      tray->connection,
      xcb_get_selection_owner(tray->connection, tray->selection),
      NULL);
  tray->ownsSelection = owner && owner->owner == tray->hostWindow;
  free(owner);
  if (!tray->ownsSelection)
    return false;
  tray->retryTicks = 3;
  announceTray(tray);
  return true;
}

void nativeTrayDestroy(NativeTray *tray) {
  if (!tray)
    return;
  while (tray->iconCount)
    removeIcon(tray, tray->icons[tray->iconCount - 1].window, true);
  if (tray->ownsSelection)
    xcb_set_selection_owner(
        tray->connection, XCB_WINDOW_NONE, tray->selection, XCB_CURRENT_TIME);
  if (tray->hostWindow)
    xcb_destroy_window(tray->connection, tray->hostWindow);
  xcb_flush(tray->connection);
  free(tray);
}

static uint32_t
property32(NativeTray *tray, xcb_window_t w, xcb_atom_t key, xcb_atom_t type) {
  xcb_get_property_reply_t *r = xcb_get_property_reply(
      tray->connection,
      xcb_get_property(tray->connection, 0, w, key, type, 0, 1),
      NULL);
  uint32_t value = 0;
  if (r && r->type == type && r->format == 32 &&
      xcb_get_property_value_length(r) == 4)
    memcpy(&value, xcb_get_property_value(r), sizeof(value));
  free(r);
  return value;
}

// Some GTK tray clients place menus at the root origin despite receiving
// absolute ConfigureNotify coordinates. Only move the pointed client's own
// override-redirect popup, and only if it opened at the wrong edge.
static void anchorTrayMenu(NativeTray *tray,
                           const xcb_map_notify_event_t *map) {
  if (!tray->visible || !tray->iconCount || !map->override_redirect ||
      map->event != tray->screen->root || map->window == tray->hostWindow)
    return;
  if (property32(tray, map->window, tray->windowType, XCB_ATOM_ATOM) !=
      tray->popupMenu)
    return;
  xcb_connection_t *c = tray->connection;
  xcb_get_geometry_reply_t *g =
      xcb_get_geometry_reply(c, xcb_get_geometry(c, map->window), NULL);
  if (!g)
    return;
  int width = g->width;
  bool misplaced = g->x == 0 && g->y >= 0 && g->y <= tray->panelHeight * 2 &&
                   width < tray->layoutX;
  free(g);
  if (!misplaced)
    return;
  xcb_query_pointer_reply_t *pointer =
      xcb_query_pointer_reply(c, xcb_query_pointer(c, tray->hostWindow), NULL);
  if (!pointer)
    return;
  xcb_window_t container = pointer->child;
  free(pointer);
  for (size_t i = 0; i < tray->iconCount; i++) {
    TrayIcon *icon = &tray->icons[i];
    if (!icon->mapped || icon->container != container)
      continue;
    uint32_t leader =
        property32(tray, icon->window, tray->clientLeader, XCB_ATOM_WINDOW);
    if (!leader ||
        leader !=
            property32(tray, map->window, tray->clientLeader, XCB_ATOM_WINDOW))
      return;
    xcb_get_geometry_reply_t *panel =
        xcb_get_geometry_reply(c, xcb_get_geometry(c, tray->panelWindow), NULL);
    if (!panel)
      return;
    int x = tray->layoutRight - width;
    if (x < panel->x)
      x = panel->x;
    uint32_t pos[] = {(uint32_t)x, (uint32_t)(panel->y + panel->height)};
    free(panel);
    // IBus can map multiple copies of the same top-level menu on one click.
    // Keep only the most recent misplaced popup associated with this icon.
    if (icon->anchoredMenu && icon->anchoredMenu != map->window &&
        property32(
            tray, icon->anchoredMenu, tray->clientLeader, XCB_ATOM_WINDOW) ==
            leader)
      xcb_unmap_window(c, icon->anchoredMenu);
    icon->anchoredMenu = map->window;
    xcb_configure_window(
        c, map->window, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y, pos);
    xcb_flush(c);
    return;
  }
}

bool nativeTrayHandleEvent(NativeTray *tray, const xcb_generic_event_t *event) {
  if (!tray || !tray->ownsSelection)
    return false;
  uint8_t type = event->response_type & 0x7fU;
  if (type == XCB_UNMAP_NOTIFY || type == XCB_DESTROY_NOTIFY) {
    xcb_window_t w = type == XCB_UNMAP_NOTIFY
                         ? ((const xcb_unmap_notify_event_t *)event)->window
                         : ((const xcb_destroy_notify_event_t *)event)->window;
    for (size_t i = 0; i < tray->iconCount; i++)
      if (tray->icons[i].anchoredMenu == w)
        tray->icons[i].anchoredMenu = XCB_NONE;
  }
  if (type == XCB_MAP_NOTIFY && !(event->response_type & 0x80U)) {
    anchorTrayMenu(tray, (const xcb_map_notify_event_t *)event);
    return false;
  }
  if (type == XCB_CLIENT_MESSAGE) {
    const xcb_client_message_event_t *message =
        (const xcb_client_message_event_t *)event;
    if (message->type == tray->opcode && message->format == 32 &&
        message->data.data32[1] == SYSTEM_TRAY_REQUEST_DOCK)
      return dockIcon(tray, message->data.data32[2]);
  } else if (type == XCB_DESTROY_NOTIFY) {
    return removeIcon(
        tray, ((const xcb_destroy_notify_event_t *)event)->window, false);
  } else if (type == XCB_REPARENT_NOTIFY) {
    const xcb_reparent_notify_event_t *reparent =
        (const xcb_reparent_notify_event_t *)event;
    for (size_t i = 0; i < tray->iconCount; i++)
      if (tray->icons[i].window == reparent->window &&
          reparent->parent != tray->icons[i].container)
        return removeIcon(tray, reparent->window, false);
  } else if (type == XCB_PROPERTY_NOTIFY) {
    const xcb_property_notify_event_t *property =
        (const xcb_property_notify_event_t *)event;
    if (property->atom == tray->xembedInfo && hasIcon(tray, property->window)) {
      bool mapped = iconMapped(tray, property->window);
      for (size_t i = 0; i < tray->iconCount; i++) {
        if (tray->icons[i].window != property->window)
          continue;
        tray->icons[i].mapped = mapped;
        if (mapped)
          xcb_map_window(tray->connection, property->window);
        else
          xcb_unmap_window(tray->connection, property->window);
        xcb_flush(tray->connection);
        return true;
      }
    }
  } else if (type == XCB_UNMAP_NOTIFY) {
    /* A client can unmap itself without changing its XEmbed visibility. */
    xcb_window_t window = ((const xcb_unmap_notify_event_t *)event)->window;
    if (hasIcon(tray, window) && iconMapped(tray, window))
      return true;
  } else if (type == XCB_CONFIGURE_REQUEST) {
    const xcb_configure_request_event_t *request =
        (const xcb_configure_request_event_t *)event;
    if (hasIcon(tray, request->window)) {
      nativeTrayLayout(tray, tray->layoutX);
      return true;
    }
  } else if (type == XCB_SELECTION_CLEAR) {
    const xcb_selection_clear_event_t *clear =
        (const xcb_selection_clear_event_t *)event;
    if (clear->selection == tray->selection) {
      while (tray->iconCount)
        removeIcon(tray, tray->icons[tray->iconCount - 1].window, true);
      tray->ownsSelection = false;
      tray->available = false;
      logMessage("ERROR", "native system tray selection was lost");
      return true;
    }
  }
  return false;
}

bool nativeTrayRefresh(NativeTray *tray) {
  if (!tray || !tray->ownsSelection)
    return false;
  bool changed = false;
  for (size_t i = 0; i < tray->iconCount; i++) {
    bool mapped = iconMapped(tray, tray->icons[i].window);
    if (mapped != tray->icons[i].mapped) {
      tray->icons[i].mapped = mapped;
      changed = true;
    }
  }
  return changed;
}

void nativeTraySetY(NativeTray *tray, int y) {
  tray->layoutY = y;
}
void nativeTrayLayout(NativeTray *tray, int x) {
  if (!tray || !tray->available)
    return;
  tray->layoutX = x;
  int width = nativeTrayWidth(tray);
  tray->layoutRight = x + width;
  uint32_t hostValues[] = {(uint32_t)x,
                           (uint32_t)tray->layoutY,
                           (uint32_t)(width > 0 ? width : 1),
                           (uint32_t)tray->panelHeight,
                           0};
  xcb_configure_window(tray->connection,
                       tray->hostWindow,
                       XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y |
                           XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT |
                           XCB_CONFIG_WINDOW_BORDER_WIDTH,
                       hostValues);
  if (tray->visible && width > 0)
    xcb_map_window(tray->connection, tray->hostWindow);
  else
    xcb_unmap_window(tray->connection, tray->hostWindow);
  int cursor = 0;
  for (size_t remaining = tray->iconCount; remaining > 0; remaining--) {
    TrayIcon *icon = &tray->icons[remaining - 1];
    if (!icon->mapped) {
      xcb_unmap_window(tray->connection, icon->window);
      xcb_unmap_window(tray->connection, icon->container);
      continue;
    }
    int offsetY = (tray->panelHeight - tray->iconHeight) / 2;
    uint32_t values[] = {(uint32_t)cursor,
                         (uint32_t)offsetY,
                         (uint32_t)icon->width,
                         (uint32_t)tray->iconHeight,
                         0};
    xcb_configure_window(
        tray->connection,
        icon->container,
        XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH |
            XCB_CONFIG_WINDOW_HEIGHT | XCB_CONFIG_WINDOW_BORDER_WIDTH,
        values);
    xcb_map_window(tray->connection, icon->container);
    if (!icon->embedded) {
      cursor += icon->width + tray->gap;
      continue;
    }
    uint32_t clientValues[] = {
        0, 0, (uint32_t)icon->width, (uint32_t)tray->iconHeight, 0};
    xcb_configure_window(
        tray->connection,
        icon->window,
        XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH |
            XCB_CONFIG_WINDOW_HEIGHT | XCB_CONFIG_WINDOW_BORDER_WIDTH,
        clientValues);
    sendConfigure(tray, icon, cursor, offsetY);
    if (icon->mapped)
      xcb_map_window(tray->connection, icon->window);
    cursor += icon->width + tray->gap;
  }
  xcb_flush(tray->connection);
}

void nativeTraySetVisible(NativeTray *tray, bool visible) {
  if (!tray || tray->visible == visible)
    return;
  tray->visible = visible;
  if (visible && nativeTrayWidth(tray) > 0)
    xcb_map_window(tray->connection, tray->hostWindow);
  else
    xcb_unmap_window(tray->connection, tray->hostWindow);
  xcb_flush(tray->connection);
}

bool nativeTrayOwnsSelection(const NativeTray *tray) {
  return tray && tray->ownsSelection;
}

bool nativeTrayAvailable(const NativeTray *tray) {
  return tray && tray->available;
}

size_t nativeTrayIconCount(const NativeTray *tray) {
  return tray ? tray->iconCount : 0;
}

int nativeTrayWidth(const NativeTray *tray) {
  if (!tray || !tray->ownsSelection || !tray->iconCount)
    return 0;
  int width = 0;
  size_t visibleCount = 0;
  for (size_t i = 0; i < tray->iconCount; i++) {
    if (!tray->icons[i].mapped)
      continue;
    if (visibleCount++)
      width += tray->gap;
    width += tray->icons[i].width;
  }
  return width;
}

xcb_atom_t nativeTrayOpcode(const NativeTray *tray) {
  return tray ? tray->opcode : XCB_ATOM_NONE;
}
