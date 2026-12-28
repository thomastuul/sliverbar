#include "panel.h"

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/types.h>

static void copy(char *dst, size_t size, const char *src) {
  if (size > 0)
    snprintf(dst, size, "%s", src ? src : "");
}

void configDefaults(PanelConfig *c) {
  memset(c, 0, sizeof(*c));
  copy(c->font, sizeof(c->font), "Monospace:style=Regular:size=11");
  copy(c->wmName, sizeof(c->wmName), "sliverbar");
  copy(c->monitor, sizeof(c->monitor), "primary");
  copy(c->workspaceBackend, sizeof(c->workspaceBackend), "auto");
  copy(c->applicationLauncher, sizeof(c->applicationLauncher), "auto");
  copy(c->powerMenuMode, sizeof(c->powerMenuMode), "auto");
  copy(c->powerActions, sizeof(c->powerActions), "auto");
  copy(c->powerConfirm,
       sizeof(c->powerConfirm),
       "logout,suspend,hibernate,suspend_then_hibernate,hybrid_sleep,reboot,"
       "poweroff");
  copy(c->terminal, sizeof(c->terminal), "auto");
  copy(c->systemMonitor, sizeof(c->systemMonitor), "auto");
  copy(c->networkSettings, sizeof(c->networkSettings), "auto");
  copy(c->volumeSettings, sizeof(c->volumeSettings), "auto");
  copy(c->calendar, sizeof(c->calendar), "auto");
  copy(c->tasks, sizeof(c->tasks), "auto");
  copy(c->agendaProvider, sizeof(c->agendaProvider), "none");
  copy(c->timerSound,
       sizeof(c->timerSound),
       "/usr/share/sounds/freedesktop/stereo/alarm-clock-elapsed.oga");
  copy(c->language, sizeof(c->language), "auto");
  copy(c->colorPanelBg, 16, "#191A21");
  copy(c->colorBg, 16, "#282A36");
  copy(c->colorFg, 16, "#ff5555");
  copy(c->colorFree, 16, "#bfbfbf");
  copy(c->colorFocus, 16, "#69FF94");
  copy(c->colorFreeBg, 16, "#191A21");
  copy(c->colorFocusedFree, 16, "#50fa7b");
  copy(c->colorFocusedFreeBg, 16, "#21222C");
  copy(c->colorOccupied, 16, "#ff5555");
  copy(c->colorOccupiedBg, 16, "#191A21");
  copy(c->colorFocusedOccupied, 16, "#69FF94");
  copy(c->colorFocusedOccupiedBg, 16, "#191A21");
  copy(c->colorUrgent, 16, "#FF6E6E");
  copy(c->colorUrgentBg, 16, "#343746");
  copy(c->colorFocusedUrgent, 16, "#343746");
  copy(c->colorFocusedUrgentBg, 16, "#FF6E6E");
  copy(c->colorClock, 16, "#50fa7b");
  copy(c->colorVolume, 16, "#ff79c6");
  copy(c->colorMuted, 16, "#ff5555");
  copy(c->colorSystem, 16, "#f1fa8c");
  copy(c->colorNetwork, 16, "#8be9fd");
  copy(c->colorWeather, 16, "#bd93f9");
  copy(c->colorBattery, 16, "#ffb86c");
  copy(c->colorWarning, 16, "#f1fa8c");
  copy(c->colorCritical, 16, "#ff5555");
  copy(c->colorBrightness, 16, "#bd93f9");
  copy(c->agendaEventColor, 16, "#8BE9FD");
  copy(c->agendaTaskColor, 16, "#FFB86C");
  copy(c->agendaOverdueColor, 16, "#FF5555");
  copy(c->agendaSourceColor, 16, "#6272A4");
  c->height = 25;
  c->clickableAreas = 30;
  c->workspaceUnderline = -1; // Inherit underline unless explicitly set.
  c->blockPadding = 6;
  c->volumeStep = 2;
  c->brightnessStep = 5;
  c->weatherInterval = 1800;
  c->networkInterval = 60;
  c->titleMax = 45;
  c->agendaDays = 7;
  c->agendaMaxItems = 10;
  c->agendaMaxUndatedTasks = 2;
  c->agendaRefreshInterval = 300;
  c->agendaPopupWidth = 720;
  c->agendaShowSource = true;
  c->agendaCalendarSourceMode = AGENDA_SOURCES_ALL;
  c->agendaTaskSourceMode = AGENDA_SOURCES_ALL;
}

bool moduleModeActive(ModuleMode mode, bool available) {
  return mode == MODULE_ENABLED || (mode == MODULE_AUTO && available);
}

static int localeLanguage(const char *locale) {
  if (!locale || !*locale || !strcmp(locale, "C") ||
      !strncasecmp(locale, "C.", 2) || !strcmp(locale, "POSIX"))
    return -1;
  return !strncasecmp(locale, "de", 2) &&
                 (!locale[2] || strchr("_.@:-", locale[2]))
             ? 1
             : 0;
}

const char *panelLanguage(const PanelConfig *c) {
  if (c && !strcmp(c->language, "de"))
    return "de";
  if (c && !strcmp(c->language, "en"))
    return "en";
  const char *const VARIABLES[] = {"LANGUAGE", "LC_MESSAGES", "LC_ALL", "LANG"};
  for (size_t i = 0; i < sizeof(VARIABLES) / sizeof(VARIABLES[0]); i++) {
    int language = localeLanguage(getenv(VARIABLES[i]));
    if (language >= 0)
      return language ? "de" : "en";
  }
  return "en";
}

bool panelLanguageIsGerman(const PanelConfig *c) {
  return !strcmp(panelLanguage(c), "de");
}

static char *trim(char *s) {
  while (isspace((unsigned char)*s))
    s++;
  char *end = s + strlen(s);
  while (end > s && isspace((unsigned char)end[-1]))
    *--end = '\0';
  return s;
}

static int number(const char *s, long min, long max, long *out) {
  char *end = NULL;
  errno = 0;
  long v = strtol(s, &end, 10);
  if (errno || end == s || *trim(end) || v < min || v > max)
    return -1;
  *out = v;
  return 0;
}

static bool validLocationId(const char *id) {
  if (!id || !*id)
    return false;
  for (const char *cursor = id; *cursor; cursor++)
    if (!isalnum((unsigned char)*cursor) && *cursor != '_' && *cursor != '-')
      return false;
  return true;
}

static uint32_t weatherLocationHash(const char *name) {
  uint32_t hash = 2166136261U;
  for (const unsigned char *cursor = (const unsigned char *)name; *cursor;
       cursor++) {
    hash ^= *cursor;
    hash *= 16777619U;
  }
  return hash;
}

static bool utf8Codepoint(const unsigned char **cursor, uint32_t *codepoint) {
  const unsigned char *start = *cursor;
  if (*start < 0x80U) {
    *codepoint = *start;
    *cursor = start + 1;
    return true;
  }
  size_t length = 0;
  uint32_t value = 0, minimum = 0;
  if ((*start & 0xe0U) == 0xc0U) {
    length = 2;
    value = *start & 0x1fU;
    minimum = 0x80U;
  } else if ((*start & 0xf0U) == 0xe0U) {
    length = 3;
    value = *start & 0x0fU;
    minimum = 0x800U;
  } else if ((*start & 0xf8U) == 0xf0U) {
    length = 4;
    value = *start & 0x07U;
    minimum = 0x10000U;
  } else {
    *cursor = start + 1;
    return false;
  }
  for (size_t i = 1; i < length; i++) {
    if (!start[i] || (start[i] & 0xc0U) != 0x80U) {
      *cursor = start + 1;
      return false;
    }
    value = (value << 6U) | (start[i] & 0x3fU);
  }
  *cursor = start + length;
  if (value < minimum || value > 0x10ffffU ||
      (value >= 0xd800U && value <= 0xdfffU))
    return false;
  *codepoint = value;
  return true;
}

static const char *weatherLocationLatinReplacement(uint32_t codepoint) {
  switch (codepoint) {
  case 0x00c0U:
  case 0x00c1U:
  case 0x00c2U:
  case 0x00c3U:
  case 0x00c4U:
  case 0x00c5U:
  case 0x00e0U:
  case 0x00e1U:
  case 0x00e2U:
  case 0x00e3U:
  case 0x00e4U:
  case 0x00e5U:
    return "a";
  case 0x00c6U:
  case 0x00e6U:
    return "ae";
  case 0x00c7U:
  case 0x00e7U:
    return "c";
  case 0x00c8U:
  case 0x00c9U:
  case 0x00caU:
  case 0x00cbU:
  case 0x00e8U:
  case 0x00e9U:
  case 0x00eaU:
  case 0x00ebU:
    return "e";
  case 0x00ccU:
  case 0x00cdU:
  case 0x00ceU:
  case 0x00cfU:
  case 0x00ecU:
  case 0x00edU:
  case 0x00eeU:
  case 0x00efU:
    return "i";
  case 0x00d0U:
  case 0x00f0U:
    return "d";
  case 0x00d1U:
  case 0x00f1U:
    return "n";
  case 0x00d2U:
  case 0x00d3U:
  case 0x00d4U:
  case 0x00d5U:
  case 0x00d6U:
  case 0x00d8U:
  case 0x00f2U:
  case 0x00f3U:
  case 0x00f4U:
  case 0x00f5U:
  case 0x00f6U:
  case 0x00f8U:
    return "o";
  case 0x0152U:
  case 0x0153U:
    return "oe";
  case 0x00d9U:
  case 0x00daU:
  case 0x00dbU:
  case 0x00dcU:
  case 0x00f9U:
  case 0x00faU:
  case 0x00fbU:
  case 0x00fcU:
    return "u";
  case 0x00ddU:
  case 0x00fdU:
  case 0x00ffU:
    return "y";
  case 0x00deU:
  case 0x00feU:
    return "th";
  case 0x00dfU:
    return "ss";
  case 0x0141U:
  case 0x0142U:
    return "l";
  default:
    return NULL;
  }
}

bool weatherLocationIdGenerate(const char *name, char *id, size_t idSize) {
  if (!name || !*name || !id || idSize < 10)
    return false;
  char slug[512];
  size_t used = 0;
  bool separator = false, unmapped = false;
  const unsigned char *cursor = (const unsigned char *)name;
  while (*cursor) {
    uint32_t codepoint = 0;
    if (!utf8Codepoint(&cursor, &codepoint)) {
      unmapped = true;
      separator = true;
      continue;
    }
    const char *replacement = NULL;
    char ascii[2] = {0};
    if (codepoint >= 'A' && codepoint <= 'Z') {
      ascii[0] = "abcdefghijklmnopqrstuvwxyz"[codepoint - 'A'];
      replacement = ascii;
    } else if (codepoint >= 'a' && codepoint <= 'z') {
      ascii[0] = "abcdefghijklmnopqrstuvwxyz"[codepoint - 'a'];
      replacement = ascii;
    } else if (codepoint >= '0' && codepoint <= '9') {
      ascii[0] = "0123456789"[codepoint - '0'];
      replacement = ascii;
    } else {
      replacement = weatherLocationLatinReplacement(codepoint);
    }
    if (!replacement) {
      if (codepoint >= 0x0300U && codepoint <= 0x036fU)
        continue;
      if (codepoint > 0x7fU)
        unmapped = true;
      separator = true;
      continue;
    }
    size_t replacementLength = strlen(replacement);
    if (separator && used > 0 && used + 1 < sizeof(slug))
      slug[used++] = '-';
    separator = false;
    if (used + replacementLength >= sizeof(slug))
      return false;
    memcpy(slug + used, replacement, replacementLength);
    used += replacementLength;
  }
  while (used > 0 && slug[used - 1] == '-')
    used--;
  slug[used] = '\0';
  uint32_t hash = weatherLocationHash(name);
  if (used == 0) {
    int length = snprintf(id, idSize, "location-%08x", hash);
    return length > 0 && (size_t)length < idSize;
  }
  if (!unmapped && used < idSize) {
    memcpy(id, slug, used + 1);
    return true;
  }
  size_t prefixLength = idSize - 10;
  if (prefixLength > used)
    prefixLength = used;
  while (prefixLength > 0 && slug[prefixLength - 1] == '-')
    prefixLength--;
  if (prefixLength == 0) {
    int length = snprintf(id, idSize, "location-%08x", hash);
    return length > 0 && (size_t)length < idSize;
  }
  int length = snprintf(id, idSize, "%.*s-%08x", (int)prefixLength, slug, hash);
  return length > 0 && (size_t)length < idSize;
}

static bool validColor(const char *value) {
  if (!value || value[0] != '#' || strlen(value) != 7)
    return false;
  for (size_t i = 1; i < 7; i++)
    if (!isxdigit((unsigned char)value[i]))
      return false;
  return true;
}

static bool validAgendaSourceId(const char *id) {
  if (!id || !*id || strlen(id) >= PANEL_AGENDA_SOURCE_ID_MAX ||
      !strcmp(id, "*") || !strcmp(id, "none"))
    return false;
  for (const char *cursor = id; *cursor; cursor++)
    if (iscntrl((unsigned char)*cursor))
      return false;
  return true;
}

static int addAgendaSource(PanelConfig *c, bool calendar, const char *value) {
  AgendaSourceMode *mode =
      calendar ? &c->agendaCalendarSourceMode : &c->agendaTaskSourceMode;
  bool *configured = calendar ? &c->agendaCalendarSourceConfigured
                              : &c->agendaTaskSourceConfigured;
  size_t *count =
      calendar ? &c->agendaCalendarSourceCount : &c->agendaTaskSourceCount;
  char(*sources)[PANEL_AGENDA_SOURCE_ID_MAX] =
      calendar ? c->agendaCalendarSources : c->agendaTaskSources;
  if (!*configured) {
    *configured = true;
    *count = 0;
    if (!strcmp(value, "*")) {
      *mode = AGENDA_SOURCES_ALL;
      return 0;
    }
    if (!strcmp(value, "none")) {
      *mode = AGENDA_SOURCES_NONE;
      return 0;
    }
    *mode = AGENDA_SOURCES_EXPLICIT;
  } else if (*mode != AGENDA_SOURCES_EXPLICIT) {
    return -1;
  }
  if (!validAgendaSourceId(value) || *count >= PANEL_AGENDA_SOURCE_MAX)
    return -1;
  for (size_t i = 0; i < *count; i++)
    if (!strcmp(sources[i], value))
      return -1;
  copy(sources[(*count)++], PANEL_AGENDA_SOURCE_ID_MAX, value);
  return 0;
}

static int boundedAgendaNumber(const char *key,
                               const char *value,
                               unsigned minimum,
                               unsigned maximum,
                               unsigned *destination) {
  long numberValue;
  if (number(value, LONG_MIN, LONG_MAX, &numberValue))
    return -1;
  if (numberValue < (long)minimum) {
    logMessage("WARNING",
               "%s=%ld is below the minimum of %u; using %u",
               key,
               numberValue,
               minimum,
               minimum);
    *destination = minimum;
  } else if (numberValue > (long)maximum) {
    logMessage("WARNING",
               "%s=%ld exceeds the maximum of %u; using %u",
               key,
               numberValue,
               maximum,
               maximum);
    *destination = maximum;
  } else {
    *destination = (unsigned)numberValue;
  }
  return 0;
}

static int addWeatherLocation(PanelConfig *c, const char *value) {
  if (!value || !*value || strlen(value) >= 384 ||
      c->weatherLocationCount >= PANEL_WEATHER_LOCATION_MAX)
    return -1;
  char copybuf[384];
  copy(copybuf, sizeof(copybuf), value);
  char *first = strchr(copybuf, '|');
  char generatedId[sizeof(c->weatherLocations[0].id)];
  char *id = NULL, *label = NULL, *query = NULL;
  if (!first) {
    label = query = trim(copybuf);
    if (!weatherLocationIdGenerate(label, generatedId, sizeof(generatedId)))
      return -1;
    id = generatedId;
  } else {
    *first++ = '\0';
    char *second = strchr(first, '|');
    if (second)
      *second++ = '\0';
    id = trim(copybuf);
    label = trim(first);
    query = second ? trim(second) : label;
  }
  if (!validLocationId(id) || !*label || !*query ||
      strlen(id) >= sizeof(c->weatherLocations[0].id) ||
      strlen(label) >= sizeof(c->weatherLocations[0].label) ||
      strlen(query) >= sizeof(c->weatherLocations[0].query))
    return -1;
  for (size_t i = 0; i < c->weatherLocationCount; i++)
    if (!strcmp(c->weatherLocations[i].id, id))
      return -1;
  WeatherLocation *location = &c->weatherLocations[c->weatherLocationCount++];
  copy(location->id, sizeof(location->id), id);
  copy(location->label, sizeof(location->label), label);
  copy(location->query, sizeof(location->query), query);
  return 0;
}

static int assign(PanelConfig *c, const char *k, const char *v) {
#define STR(key, field)                                                        \
  do {                                                                         \
    if (!strcmp(k, key)) {                                                     \
      copy(c->field, sizeof(c->field), v);                                     \
      return 0;                                                                \
    }                                                                          \
  } while (0)
#define COLOR_OPTION(key, field, allowNone)                                    \
  do {                                                                         \
    if (!strcmp(k, key)) {                                                     \
      if (!validColor(v) && !((allowNone) && !strcmp(v, "none")))              \
        return -1;                                                             \
      copy(c->field, sizeof(c->field), v);                                     \
      return 0;                                                                \
    }                                                                          \
  } while (0)
#define COLOR(key, field) COLOR_OPTION(key, field, false)
  STR("font", font);
  STR("icon_font", iconFont);
  STR("wm_name", wmName);
  STR("monitor", monitor);
  if (!strcmp(k, "workspace_backend")) {
    if (strcmp(v, "auto") != 0 && strcmp(v, "bspwm") != 0 &&
        strcmp(v, "ewmh") != 0 && strcmp(v, "none") != 0)
      return -1;
    copy(c->workspaceBackend, sizeof(c->workspaceBackend), v);
    return 0;
  }
  if (!strcmp(k, "application_launcher") || !strcmp(k, "power_menu_mode")) {
    if (strcmp(v, "auto") != 0 && strcmp(v, "internal") != 0 &&
        strcmp(v, "external") != 0 && strcmp(v, "disabled") != 0)
      return -1;
    bool launcher = !strcmp(k, "application_launcher");
    char *destination = launcher ? c->applicationLauncher : c->powerMenuMode;
    size_t destinationSize =
        launcher ? sizeof(c->applicationLauncher) : sizeof(c->powerMenuMode);
    copy(destination, destinationSize, v);
    return 0;
  }
  STR("terminal", terminal);
  STR("system_monitor", systemMonitor);
  STR("network_settings", networkSettings);
  STR("volume_settings", volumeSettings);
  STR("calendar", calendar);
  STR("tasks", tasks);
  if (!strcmp(k, "agenda_provider")) {
    if (strcmp(v, "none") != 0 && strcmp(v, "eds") != 0)
      return -1;
    copy(c->agendaProvider, sizeof(c->agendaProvider), v);
    return 0;
  }
  if (!strcmp(k, "agenda_calendar_source"))
    return addAgendaSource(c, true, v);
  if (!strcmp(k, "agenda_task_source"))
    return addAgendaSource(c, false, v);
  if (!strcmp(k, "agenda_show_source")) {
    if (!strcmp(v, "true"))
      c->agendaShowSource = true;
    else if (!strcmp(v, "false"))
      c->agendaShowSource = false;
    else
      return -1;
    return 0;
  }
  if (!strcmp(k, "panel_transparent")) {
    if (!strcmp(v, "true"))
      c->panelTransparent = true;
    else if (!strcmp(v, "false"))
      c->panelTransparent = false;
    else
      return -1;
    return 0;
  }
  STR("timer_sound", timerSound);
  STR("power_actions", powerActions);
  STR("power_confirm", powerConfirm);
  STR("location", location);
  if (!strcmp(k, "weather_location"))
    return addWeatherLocation(c, v);
  STR("weather_default", defaultWeatherLocation);
  if (!strcmp(k, "language")) {
    if (strcmp(v, "auto") != 0 && strcmp(v, "de") != 0 && strcmp(v, "en") != 0)
      return -1;
    copy(c->language, sizeof(c->language), v);
    return 0;
  }
  STR("launcher", launcher);
  if (!strcmp(k, "logout_command") && strlen(v) >= sizeof(c->logoutCommand))
    return -1;
  STR("logout_command", logoutCommand);
  STR("power_menu", powerMenu);
  STR("weather_cache", weatherCache);
  if (!strcmp(k, "weather_image")) {
    copy(c->weatherImage, sizeof(c->weatherImage), v);
    logMessage("WARNING",
               "weather_image is deprecated and ignored; Sliverbar now "
               "renders the forecast natively");
    return 0;
  }
#define MODULE(key, field)                                                     \
  do {                                                                         \
    if (!strcmp(k, "module_" key)) {                                           \
      if (!strcmp(v, "auto"))                                                  \
        c->field = MODULE_AUTO;                                                \
      else if (!strcmp(v, "enabled"))                                          \
        c->field = MODULE_ENABLED;                                             \
      else if (!strcmp(v, "disabled"))                                         \
        c->field = MODULE_DISABLED;                                            \
      else                                                                     \
        return -1;                                                             \
      return 0;                                                                \
    }                                                                          \
  } while (0)
  MODULE("clock", moduleClock);
  MODULE("title", moduleTitle);
  MODULE("cpu", moduleCpu);
  MODULE("battery", moduleBattery);
  MODULE("screencast", moduleScreencast);
  MODULE("volume", moduleVolume);
  MODULE("network", moduleNetwork);
  MODULE("brightness", moduleBrightness);
  MODULE("weather", moduleWeather);
  MODULE("launcher", moduleLauncher);
  MODULE("tray", moduleTray);
  MODULE("power", modulePower);
  MODULE("inhibitor", moduleInhibitor);
  MODULE("timer", moduleTimer);
#undef MODULE
  COLOR("color_clock_bg", colorClockBg);
  COLOR("color_system_bg", colorSystemBg);
  COLOR("color_battery_bg", colorBatteryBg);
  COLOR("color_screencast_bg", colorScreencastBg);
  COLOR("color_volume_bg", colorVolumeBg);
  COLOR("color_network_bg", colorNetworkBg);
  COLOR("color_brightness_bg", colorBrightnessBg);
  COLOR("color_weather_bg", colorWeatherBg);
  COLOR("color_launcher_bg", colorLauncherBg);
  COLOR("color_power", colorPower);
  COLOR("color_power_bg", colorPowerBg);
  COLOR("color_inhibitor_bg", colorInhibitorBg);
  COLOR("color_timer_bg", colorTimerBg);
  COLOR("color_title_bg", colorTitleBg);
  COLOR("color_tray_bg", colorTrayBg);
  COLOR_OPTION("color_workspace_underline", colorWorkspaceUnderline, true);
  COLOR_OPTION("color_workspace_occupied_underline",
               colorWorkspaceOccupiedUnderline,
               true);
  COLOR_OPTION(
      "color_workspace_empty_underline", colorWorkspaceEmptyUnderline, true);
  COLOR("color_panel_bg", colorPanelBg);
  COLOR("color_bg", colorBg);
  COLOR("color_fg", colorFg);
  COLOR("color_free", colorFree);
  COLOR("color_focus", colorFocus);
  COLOR("color_free_bg", colorFreeBg);
  COLOR("color_focused_free", colorFocusedFree);
  COLOR("color_focused_free_bg", colorFocusedFreeBg);
  COLOR("color_occupied", colorOccupied);
  COLOR("color_occupied_bg", colorOccupiedBg);
  COLOR("color_focused_occupied", colorFocusedOccupied);
  COLOR("color_focused_occupied_bg", colorFocusedOccupiedBg);
  COLOR("color_urgent", colorUrgent);
  COLOR("color_urgent_bg", colorUrgentBg);
  COLOR("color_focused_urgent", colorFocusedUrgent);
  COLOR("color_focused_urgent_bg", colorFocusedUrgentBg);
  COLOR("color_clock", colorClock);
  COLOR("color_volume", colorVolume);
  COLOR("color_muted", colorMuted);
  COLOR("color_system", colorSystem);
  COLOR("color_network", colorNetwork);
  COLOR("color_weather", colorWeather);
  COLOR("color_battery", colorBattery);
  COLOR("color_warning", colorWarning);
  COLOR("color_critical", colorCritical);
  COLOR("color_brightness", colorBrightness);
  if (!strcmp(k, "agenda_event_color") || !strcmp(k, "agenda_task_color") ||
      !strcmp(k, "agenda_overdue_color") || !strcmp(k, "agenda_source_color")) {
    if (!validColor(v))
      return -1;
    char *destination = !strcmp(k, "agenda_event_color")  ? c->agendaEventColor
                        : !strcmp(k, "agenda_task_color") ? c->agendaTaskColor
                        : !strcmp(k, "agenda_overdue_color")
                            ? c->agendaOverdueColor
                            : c->agendaSourceColor;
    copy(destination, 16, v);
    return 0;
  }
#undef STR
#undef COLOR
#undef COLOR_OPTION
  long n;
#define NUM(key, field, min, max)                                              \
  do {                                                                         \
    if (!strcmp(k, key)) {                                                     \
      if (number(v, min, max, &n))                                             \
        return -1;                                                             \
      c->field = (int)n;                                                       \
      return 0;                                                                \
    }                                                                          \
  } while (0)
  NUM("height", height, 1, 512);
  NUM("clickable_areas", clickableAreas, 1, 255);
  NUM("workspace_underline", workspaceUnderline, 0, 32);
  NUM("underline", underline, 0, 32);
  NUM("module_radius", moduleRadius, 0, 128);
  NUM("module_gap", moduleGap, 0, 64);
  NUM("module_margin_y", moduleMarginY, 0, 128);
  NUM("panel_margin_x", panelMarginX, 0, 128);
  NUM("module_padding_x", blockPadding, 0, 64);
  NUM("block_padding", blockPadding, 0, 64);
  NUM("volume_step", volumeStep, 1, 100);
  NUM("brightness_step", brightnessStep, 1, 100);
#undef NUM
  if (!strcmp(k, "agenda_days"))
    return boundedAgendaNumber(
        k, v, PANEL_AGENDA_DAYS_MIN, PANEL_AGENDA_DAYS_MAX, &c->agendaDays);
  if (!strcmp(k, "agenda_max_items"))
    return boundedAgendaNumber(k,
                               v,
                               PANEL_AGENDA_ITEMS_MIN,
                               PANEL_AGENDA_ITEMS_MAX,
                               &c->agendaMaxItems);
  if (!strcmp(k, "agenda_max_undated_tasks"))
    return boundedAgendaNumber(
        k, v, 0, PANEL_AGENDA_UNDATED_MAX, &c->agendaMaxUndatedTasks);
  if (!strcmp(k, "agenda_refresh_interval"))
    return boundedAgendaNumber(k,
                               v,
                               PANEL_AGENDA_REFRESH_MIN,
                               PANEL_AGENDA_REFRESH_MAX,
                               &c->agendaRefreshInterval);
  if (!strcmp(k, "agenda_popup_width"))
    return boundedAgendaNumber(k,
                               v,
                               PANEL_AGENDA_WIDTH_MIN,
                               PANEL_AGENDA_WIDTH_MAX,
                               &c->agendaPopupWidth);
  if (!strcmp(k, "weather_interval")) {
    if (number(v, LONG_MIN, LONG_MAX, &n))
      return -1;
    if (n < (long)PANEL_WEATHER_INTERVAL_MIN) {
      logMessage("WARNING",
                 "weather_interval=%ld is below the minimum of %u seconds; "
                 "using %u seconds",
                 n,
                 PANEL_WEATHER_INTERVAL_MIN,
                 PANEL_WEATHER_INTERVAL_MIN);
      c->weatherInterval = PANEL_WEATHER_INTERVAL_MIN;
    } else if (n > (long)PANEL_WEATHER_INTERVAL_MAX) {
      logMessage("WARNING",
                 "weather_interval=%ld exceeds the maximum of %u seconds; "
                 "using %u seconds",
                 n,
                 PANEL_WEATHER_INTERVAL_MAX,
                 PANEL_WEATHER_INTERVAL_MAX);
      c->weatherInterval = PANEL_WEATHER_INTERVAL_MAX;
    } else {
      c->weatherInterval = (unsigned)n;
    }
    return 0;
  }
  if (!strcmp(k, "network_interval") || !strcmp(k, "title_max")) {
    if (number(v, 1, 86400, &n))
      return -1;
    if (!strcmp(k, "network_interval"))
      c->networkInterval = (unsigned)n;
    else
      c->titleMax = (unsigned)n;
    return 0;
  }
  return 1;
}

int configLoad(PanelConfig *c,
               const char *path,
               char *error,
               size_t errorSize) {
  FILE *f = fopen(path, "r");
  if (!f) {
    snprintf(error, errorSize, "%s: %s", path, strerror(errno));
    return -1;
  }
  char *line = NULL;
  size_t lineCapacity = 0;
  unsigned lineno = 0;
  int rc = 0;
  ssize_t lineLength;
  while ((lineLength = getline(&line, &lineCapacity, f)) >= 0) {
    lineno++;
    if ((size_t)lineLength >= 1024) {
      snprintf(error, errorSize, "%s:%u: line too long", path, lineno);
      rc = -1;
      break;
    }
    char *p = trim(line);
    if (!*p || *p == '#')
      continue;
    char *eq = strchr(p, '=');
    if (!eq) {
      snprintf(error, errorSize, "%s:%u: expected key=value", path, lineno);
      rc = -1;
      break;
    }
    *eq = '\0';
    int a = assign(c, trim(p), trim(eq + 1));
    if (a) {
      snprintf(error,
               errorSize,
               "%s:%u: %s key",
               path,
               lineno,
               a < 0 ? "invalid" : "unknown");
      rc = -1;
      break;
    }
  }
  if (ferror(f) && !rc) {
    snprintf(error, errorSize, "%s: read failed", path);
    rc = -1;
  }
  free(line);
  fclose(f);
  const char *const POWER_LISTS[] = {c->powerActions, c->powerConfirm};
  static const char *const POWER_IDS[] = {"lock",
                                          "logout",
                                          "suspend",
                                          "hibernate",
                                          "suspend_then_hibernate",
                                          "hybrid_sleep",
                                          "reboot",
                                          "poweroff"};
  for (size_t listIndex = 0; !rc && listIndex < 2; listIndex++) {
    if (listIndex == 0 && !strcmp(POWER_LISTS[listIndex], "auto"))
      continue;
    char list[256];
    copy(list, sizeof(list), POWER_LISTS[listIndex]);
    char *save = NULL;
    bool seen[sizeof(POWER_IDS) / sizeof(POWER_IDS[0])] = {0};
    for (char *id = strtok_r(list, ",", &save); id;
         id = strtok_r(NULL, ",", &save)) {
      id = trim(id);
      bool found = false;
      for (size_t i = 0; i < sizeof(POWER_IDS) / sizeof(POWER_IDS[0]); i++)
        if (!strcmp(id, POWER_IDS[i])) {
          if (seen[i])
            break;
          seen[i] = true;
          found = true;
          break;
        }
      if (!found) {
        snprintf(error,
                 errorSize,
                 "%s: invalid %s",
                 path,
                 listIndex == 0 ? "power_actions" : "power_confirm");
        rc = -1;
        break;
      }
    }
  }
  if (!rc && c->weatherLocationCount) {
    size_t selected = 0;
    if (c->defaultWeatherLocation[0]) {
      bool found = false;
      for (size_t i = 0; i < c->weatherLocationCount; i++)
        if (!strcmp(c->weatherLocations[i].id, c->defaultWeatherLocation) ||
            !strcmp(c->weatherLocations[i].label, c->defaultWeatherLocation)) {
          selected = i;
          found = true;
          break;
        }
      if (!found) {
        snprintf(error, errorSize, "%s: unknown weather_default", path);
        return -1;
      }
    }
    c->activeWeatherLocation = selected;
    copy(c->location, sizeof(c->location), c->weatherLocations[selected].query);
  } else if (!rc && c->location[0]) {
    c->weatherLocationCount = 1;
    copy(c->weatherLocations[0].id,
         sizeof(c->weatherLocations[0].id),
         "default");
    copy(c->weatherLocations[0].label,
         sizeof(c->weatherLocations[0].label),
         c->location);
    copy(c->weatherLocations[0].query,
         sizeof(c->weatherLocations[0].query),
         c->location);
  }
  return rc;
}
