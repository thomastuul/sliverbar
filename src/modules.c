#include "panel.h"

#include "app_launcher.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef HAVE_GIO
#include <gio/gio.h>
#endif

static void blockPadded(char *out,
                        size_t n,
                        const PanelConfig *c,
                        const char *bg,
                        const char *fg,
                        const char *text,
                        int leftPadding,
                        int rightPadding) {
  snprintf(out,
           n,
           "%%{B%s}%%{F%s}%%{+u}%%{O%d}%s%%{O%d}%%{-u}%%{F-}%%{B-}",
           bg[0] ? bg : c->colorBg,
           fg,
           leftPadding,
           text,
           rightPadding);
}

static void block(char *out,
                  size_t n,
                  const PanelConfig *c,
                  const char *bg,
                  const char *fg,
                  const char *text) {
  blockPadded(out, n, c, bg, fg, text, c->blockPadding, c->blockPadding);
}
static void
action(char *out, size_t n, int button, const char *command, const char *body) {
  snprintf(out, n, "%%{A%d:%s:}%s%%{A}", button, command, body);
}

const char *moduleClockGlyph(const PanelConfig *c, unsigned hour) {
  static const char *const CLOCK_GLYPHS[] = {"󱑋",
                                             "󱑌",
                                             "󱑍",
                                             "󱑎",
                                             "󱑏",
                                             "󱑐",
                                             "󱑑",
                                             "󱑒",
                                             "󱑓",
                                             "󱑔",
                                             "󱑕",
                                             "󱑖"};
  unsigned clockHour = hour % 12U;
  return c && c->iconFont[0] ? CLOCK_GLYPHS[clockHour ? clockHour - 1U : 11U]
                             : "◷";
}

void moduleClock(const PanelConfig *c, PanelState *s) {
  s->clock[0] = '\0';
  if (!moduleModeActive(c->moduleClock, true))
    return;
  time_t now = time(NULL);
  struct tm tm;
  localtime_r(&now, &tm);
  static const char *const DAYS_EN[] = {
      "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  static const char *const DAYS_DE[] = {
      "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
  static const char *const MONTHS_EN[] = {"Jan",
                                          "Feb",
                                          "Mar",
                                          "Apr",
                                          "May",
                                          "Jun",
                                          "Jul",
                                          "Aug",
                                          "Sep",
                                          "Oct",
                                          "Nov",
                                          "Dec"};
  static const char *const MONTHS_DE[] = {"Jan",
                                          "Feb",
                                          "Mär",
                                          "Apr",
                                          "Mai",
                                          "Jun",
                                          "Jul",
                                          "Aug",
                                          "Sep",
                                          "Okt",
                                          "Nov",
                                          "Dez"};
  bool german = panelLanguageIsGerman(c);
  char d[64], text[160];
  snprintf(d,
           sizeof(d),
           "%s %s %02d",
           german ? DAYS_DE[tm.tm_wday] : DAYS_EN[tm.tm_wday],
           german ? MONTHS_DE[tm.tm_mon] : MONTHS_EN[tm.tm_mon],
           tm.tm_mday);
  char t[32];
  strftime(t, sizeof(t), "%T", &tm);
  const char *clockGlyph = moduleClockGlyph(c, (unsigned)tm.tm_hour);
  snprintf(text, sizeof(text), "%%{O4}%s%%{O8}%s%%{O8}%s", d, clockGlyph, t);
  char body[256];
  block(body, sizeof(body), c, c->colorClockBg, c->colorClock, text);
  char leftAction[384];
  if (appRoleAvailable(c, APP_ROLE_CALENDAR))
    action(leftAction, sizeof(leftAction), 1, "role|calendar", body);
  else
    snprintf(leftAction, sizeof(leftAction), "%s", body);
  if (c->internalAgendaAvailable)
    action(s->clock, sizeof(s->clock), 3, "agenda|toggle", leftAction);
  else
    snprintf(s->clock, sizeof(s->clock), "%s", leftAction);
}

void moduleCpu(const PanelConfig *c, PanelState *s) {
  s->cpu[0] = '\0';
  if (!moduleModeActive(c->moduleCpu, true))
    return;
  FILE *f = fopen("/proc/stat", "r");
  unsigned long long u, n, sy, id, io, ir, si, st;
  if (!f || fscanf(f,
                   "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
                   &u,
                   &n,
                   &sy,
                   &id,
                   &io,
                   &ir,
                   &si,
                   &st) != 8) {
    if (f)
      fclose(f);
    return;
  }
  fclose(f);
  uint64_t total = u + n + sy + id + io + ir + si + st, idle = id + io;
  double use = 0;
  if (s->cpuInitialized && total > s->cpuTotal) {
    uint64_t dt = total - s->cpuTotal, di = idle - s->cpuIdle;
    if (di <= dt)
      use = 100.0 * (double)(dt - di) / (double)dt;
  }
  s->cpuTotal = total;
  s->cpuIdle = idle;
  s->cpuInitialized = true;
  char text[64], body[256], usage[16];
  snprintf(usage, sizeof(usage), "%.1f", use);
  snprintf(text, sizeof(text), "%%{O4}%s%%", usage);
  block(body, sizeof(body), c, c->colorSystemBg, c->colorSystem, text);
  if (appRoleAvailable(c, APP_ROLE_SYSTEM_MONITOR))
    action(s->cpu, sizeof(s->cpu), 1, "role|system_monitor", body);
  else
    snprintf(s->cpu, sizeof(s->cpu), "%s", body);
}

const char *moduleBatteryStatusGlyph(const char *status) {
  if (!status)
    return "";
  if (!strcasecmp(status, "Charging"))
    return "";
  if (!strcasecmp(status, "Full"))
    return "";
  if (!strcasecmp(status, "Discharging"))
    return "";
  if (!strcasecmp(status, "Not charging"))
    return "";
  return "";
}

static bool readBatteryInteger(const char *root,
                               const char *battery,
                               const char *attribute,
                               int64_t *value) {
  char path[PANEL_PATH_MAX], text[64], *end = NULL;
  snprintf(path, sizeof(path), "%s/%s/%s", root, battery, attribute);
  if (readTextFile(path, text, sizeof(text)))
    return false;
  errno = 0;
  long long parsed = strtoll(text, &end, 10);
  if (errno || end == text)
    return false;
  *value = parsed;
  return true;
}

bool batteryDetailsRead(const char *root, BatteryDetails *details) {
  if (!root || !details)
    return false;
  memset(details, 0, sizeof(*details));
  DIR *directory = opendir(root);
  if (!directory)
    return false;
  int capacitySum = 0, capacityCount = 0;
  uint64_t chargeNow = 0, chargeFull = 0, chargeFullDesign = 0;
  int64_t currentNow = 0;
  size_t batteries = 0, nowCount = 0, fullCount = 0, designCount = 0,
         currentCount = 0;
  bool charging = false, full = true, discharging = false, notCharging = false,
       statusSeen = false;
  struct dirent *entry;
  while ((entry = readdir(directory))) {
    if (strncmp(entry->d_name, "BAT", 3) != 0)
      continue;
    batteries++;
    int64_t value;
    if (readBatteryInteger(root, entry->d_name, "capacity", &value) &&
        value >= 0 && value <= 100) {
      capacitySum += (int)value;
      capacityCount++;
    }
    char path[PANEL_PATH_MAX], status[64];
    snprintf(path, sizeof(path), "%s/%s/status", root, entry->d_name);
    if (!readTextFile(path, status, sizeof(status))) {
      statusSeen = true;
      if (!strcasecmp(status, "Charging")) {
        charging = true;
        full = false;
      } else if (!strcasecmp(status, "Discharging")) {
        discharging = true;
        full = false;
      } else if (!strcasecmp(status, "Not charging")) {
        notCharging = true;
        full = false;
      } else if (strcasecmp(status, "Full") != 0) {
        full = false;
      }
    }
    if (readBatteryInteger(root, entry->d_name, "charge_now", &value) &&
        value >= 0) {
      chargeNow += (uint64_t)value;
      nowCount++;
    }
    if (readBatteryInteger(root, entry->d_name, "charge_full", &value) &&
        value >= 0) {
      chargeFull += (uint64_t)value;
      fullCount++;
    }
    if (readBatteryInteger(root, entry->d_name, "charge_full_design", &value) &&
        value >= 0) {
      chargeFullDesign += (uint64_t)value;
      designCount++;
    }
    if (readBatteryInteger(root, entry->d_name, "current_now", &value)) {
      currentNow += value;
      currentCount++;
    }
  }
  closedir(directory);
  details->available = batteries > 0;
  details->capacityValid = capacityCount > 0;
  if (details->capacityValid)
    details->capacityPercent = capacitySum / capacityCount;
  details->statusValid = statusSeen;
  if (statusSeen)
    snprintf(details->status,
             sizeof(details->status),
             "%s",
             charging      ? "Charging"
             : full        ? "Full"
             : discharging ? "Discharging"
             : notCharging ? "Not charging"
                           : "Unknown");
  details->chargeNowValid = nowCount == batteries;
  details->chargeNow = chargeNow;
  details->chargeFullValid = fullCount == batteries;
  details->chargeFull = chargeFull;
  details->chargeFullDesignValid = designCount == batteries;
  details->chargeFullDesign = chargeFullDesign;
  details->healthValid = details->chargeFullValid &&
                         details->chargeFullDesignValid && chargeFullDesign > 0;
  if (details->healthValid)
    details->healthPercent =
        100.0 * (double)chargeFull / (double)chargeFullDesign;
  details->currentNowValid = currentCount == batteries;
  details->currentNow = currentNow;
  return details->available;
}

void moduleBattery(const PanelConfig *c, PanelState *s) {
  s->battery[0] = '\0';
  memset(&s->batteryDetails, 0, sizeof(s->batteryDetails));
  if (c->moduleBattery == MODULE_DISABLED)
    return;
  bool powerSupplyAvailable = access("/sys/class/power_supply", R_OK) == 0;
  batteryDetailsRead("/sys/class/power_supply", &s->batteryDetails);
  if (!moduleModeActive(c->moduleBattery, powerSupplyAvailable))
    return;
  char text[96];
  if (!s->batteryDetails.capacityValid)
    snprintf(text, sizeof(text), "%%{O4}AC");
  else {
    int p = s->batteryDetails.capacityPercent;
    const char *icon = p >= 95   ? ""
                       : p >= 75 ? ""
                       : p >= 50 ? ""
                       : p >= 25 ? ""
                                 : "";
    const char *status = moduleBatteryStatusGlyph(
        s->batteryDetails.statusValid ? s->batteryDetails.status : NULL);
    if (status[0])
      snprintf(text, sizeof(text), "%s%%{O4}%d%%%%{O4}%s", icon, p, status);
    else
      snprintf(text, sizeof(text), "%s%%{O4}%d%%", icon, p);
  }
  bool charging = s->batteryDetails.statusValid &&
                  !strcasecmp(s->batteryDetails.status, "Charging");
  int percent = s->batteryDetails.capacityPercent;
  const char *fg =
      charging                                             ? c->colorFocus
      : (s->batteryDetails.capacityValid && percent <= 10) ? c->colorCritical
      : (s->batteryDetails.capacityValid && percent <= 20) ? c->colorWarning
                                                           : c->colorBattery;
  char body[256];
  block(body, sizeof(body), c, c->colorBatteryBg, fg, text);
  char leftAction[384];
  if (c->internalPowerProfilesAvailable)
    action(leftAction, sizeof(leftAction), 1, "power_profile|menu", body);
  else
    snprintf(leftAction, sizeof(leftAction), "%s", body);
  if (c->internalBatteryDetailsAvailable && s->batteryDetails.available &&
      (s->batteryDetails.capacityValid || s->batteryDetails.statusValid ||
       s->batteryDetails.chargeNowValid || s->batteryDetails.chargeFullValid ||
       s->batteryDetails.chargeFullDesignValid ||
       s->batteryDetails.healthValid || s->batteryDetails.currentNowValid))
    action(s->battery, sizeof(s->battery), 3, "battery|details", leftAction);
  else
    snprintf(s->battery, sizeof(s->battery), "%s", leftAction);
}

void moduleScreencast(const PanelConfig *c,
                      PanelState *s,
                      const char *runtime) {
  char p[PANEL_PATH_MAX];
  snprintf(p, sizeof(p), "%s/screencast.pid", runtime);
  bool active = access(p, F_OK) == 0;
  s->screencast[0] = '\0';
  if (!moduleModeActive(c->moduleScreencast, active))
    return;
  block(s->screencast,
        sizeof(s->screencast),
        c,
        c->colorScreencastBg,
        active ? c->colorCritical : c->colorFree,
        "");
  snprintf(p, sizeof(p), "%s/screencast.silent", runtime);
  if (active && access(p, F_OK) == 0)
    block(s->screencast,
          sizeof(s->screencast),
          c,
          c->colorScreencastBg,
          c->colorCritical,
          " 󰍭");
}

static bool pactlMaxRawVolume(const char *output, unsigned long *maximum) {
  bool found = false;
  unsigned long result = 0;

  if (!output || !maximum)
    return false;
  for (const char *slash = strchr(output, '/'); slash;
       slash = strchr(slash + 1, '/')) {
    const char *end = slash;
    while (end > output && isspace((unsigned char)end[-1]))
      end--;
    const char *begin = end;
    while (begin > output && isdigit((unsigned char)begin[-1]))
      begin--;
    if (begin == end)
      continue;

    errno = 0;
    char *parseEnd = NULL;
    unsigned long volume = strtoul(begin, &parseEnd, 10);
    if (errno || parseEnd != end)
      continue;
    if (!found || volume > result)
      result = volume;
    found = true;
  }
  if (found)
    *maximum = result;
  return found;
}

bool pactlVolumeArgument(const char *output,
                         int step,
                         const char *operation,
                         char *value,
                         size_t valueSize) {
  if (!operation || !value || !valueSize || step < 1 || step > 100)
    return false;

  int written = -1;
  if (!strcmp(operation, "down")) {
    written = snprintf(value, valueSize, "-%d%%", step);
  } else if (!strcmp(operation, "up")) {
    unsigned long maximum = 0;
    if (!pactlMaxRawVolume(output, &maximum))
      return false;

    const unsigned long NORMAL = 65536UL;
    const unsigned long INCREMENT = NORMAL * (unsigned long)step / 100UL;
    if (maximum >= NORMAL || INCREMENT >= NORMAL ||
        maximum >= NORMAL - INCREMENT)
      written = snprintf(value, valueSize, "100%%");
    else
      written = snprintf(value, valueSize, "+%d%%", step);
  } else {
    return false;
  }
  return written >= 0 && (size_t)written < valueSize;
}

void moduleVolume(const PanelConfig *c, PanelState *s) {
  s->volume[0] = '\0';
  bool pactl = commandExists("pactl");
  bool amixer = commandExists("amixer");
  if (!moduleModeActive(c->moduleVolume, pactl || amixer) ||
      (!pactl && !amixer))
    return;
  char out[2048];
  bool muted = false;
  if (pactl) {
    char *volumeArgv[] = {"pactl", "get-sink-volume", "@DEFAULT_SINK@", NULL};
    if (runCapture(volumeArgv, out, sizeof(out), 1000))
      return;
    char muteOutput[128];
    char *muteArgv[] = {"pactl", "get-sink-mute", "@DEFAULT_SINK@", NULL};
    if (!runCapture(muteArgv, muteOutput, sizeof(muteOutput), 1000))
      muted = strstr(muteOutput, "yes") != NULL;
  } else {
    char *volumeArgv[] = {"amixer", "get", "Master", NULL};
    if (runCapture(volumeArgv, out, sizeof(out), 1000))
      return;
    muted = strstr(out, "[off]") != NULL;
  }
  char *p = strchr(out, '%');
  int level = 0;
  if (p) {
    char *q = p;
    while (q > out && q[-1] >= '0' && q[-1] <= '9')
      q--;
    level = atoi(q);
  }
  char text[64], body[256], tmp[512];
  snprintf(text, sizeof(text), "%s%%{O4}%d%%", muted ? "" : "", level);
  block(body,
        sizeof(body),
        c,
        c->colorVolumeBg,
        muted ? c->colorMuted : c->colorVolume,
        text);
  if (appRoleAvailable(c, APP_ROLE_VOLUME_SETTINGS))
    action(tmp, sizeof(tmp), 1, "role|volume_settings", body);
  else
    snprintf(tmp, sizeof(tmp), "%s", body);
  char middle[768];
  action(middle, sizeof(middle), 3, "volume|toggle", tmp);
  char down[1024];
  action(down, sizeof(down), 5, "volume|down", middle);
  action(s->volume, sizeof(s->volume), 4, "volume|up", down);
}

int parseNmcliWifi(const char *output,
                   char *ssid,
                   size_t ssidSize,
                   int *strength) {
  const char *line = output;
  while (line && *line) {
    const char *end = strchr(line, '\n');
    size_t length = end ? (size_t)(end - line) : strlen(line);
    const char *payload = NULL;
    if (length >= 2 && line[0] == '*' && line[1] == ':')
      payload = line + 2;
    else if (length >= 4 && !strncmp(line, "yes:", 4))
      payload = line + 4;
    if (payload) {
      const char *last = line + length;
      while (last > payload && last[-1] != ':')
        last--;
      if (last > payload) {
        char number[16];
        size_t numberLength = (size_t)(line + length - last);
        if (numberLength < sizeof(number)) {
          memcpy(number, last, numberLength);
          number[numberLength] = '\0';
          char *numberEnd;
          long value = strtol(number, &numberEnd, 10);
          if (*number && !*numberEnd && value >= 0 && value <= 100) {
            size_t nameLength = (size_t)(last - payload - 1);
            if (nameLength >= ssidSize)
              nameLength = ssidSize - 1;
            memcpy(ssid, payload, nameLength);
            ssid[nameLength] = '\0';
            if (!ssid[0])
              snprintf(ssid, ssidSize, "-");
            *strength = (int)value;
            return 0;
          }
        }
      }
    }
    line = end ? end + 1 : NULL;
  }
  return -1;
}

int wifiQualityPercent(double quality) {
  if (quality != quality || quality < 0.0)
    return -1;
  if (quality >= 70.0)
    return 100;
  return (int)((quality * 100.0 + 35.0) / 70.0);
}

const char *wifiSignalGlyph(int strength) {
  if (strength < 0)
    return "󰤭";
  if (strength < 25)
    return "󰤟";
  if (strength < 50)
    return "󰤢";
  if (strength < 75)
    return "󰤥";
  return "󰤨";
}

static int compareWifiStrength(const void *left, const void *right) {
  const WifiNetwork *a = left;
  const WifiNetwork *b = right;
  return b->strength - a->strength;
}

static size_t
parseVisibleWifi(const char *output, WifiNetwork *networks, size_t capacity) {
  size_t count = 0;
  const char *line = output;
  while (line && *line) {
    const char *end = strchr(line, '\n');
    size_t length = end ? (size_t)(end - line) : strlen(line);
    const char *first = memchr(line, ':', length);
    const char *last = length ? line + length - 1 : line;
    while (last > line && *last != ':')
      last--;
    if (first && last > first) {
      char number[16];
      size_t numberLength = (size_t)(line + length - last - 1);
      if (numberLength < sizeof(number)) {
        memcpy(number, last + 1, numberLength);
        number[numberLength] = '\0';
        char *numberEnd = NULL;
        long strength = strtol(number, &numberEnd, 10);
        size_t ssidLength = (size_t)(last - first - 1);
        if (*number && !*numberEnd && strength >= 0 && strength <= 100 &&
            ssidLength > 0 && ssidLength < sizeof(networks[0].ssid)) {
          char ssid[sizeof(networks[0].ssid)];
          memcpy(ssid, first + 1, ssidLength);
          ssid[ssidLength] = '\0';
          size_t existing = count;
          for (size_t i = 0; i < count; i++)
            if (!strcmp(networks[i].ssid, ssid)) {
              existing = i;
              break;
            }
          if (existing < count) {
            if ((int)strength > networks[existing].strength)
              networks[existing].strength = (int)strength;
            if ((first - line == 1 && line[0] == '*') ||
                (first - line == 3 && !strncmp(line, "yes", 3)))
              networks[existing].active = true;
          } else if (count < capacity) {
            snprintf(
                networks[count].ssid, sizeof(networks[count].ssid), "%s", ssid);
            networks[count].strength = (int)strength;
            networks[count].active =
                (first - line == 1 && line[0] == '*') ||
                (first - line == 3 && !strncmp(line, "yes", 3));
            count++;
          }
        }
      }
    }
    line = end ? end + 1 : NULL;
  }
  qsort(networks, count, sizeof(*networks), compareWifiStrength);
  return count;
}

int wifiKnownNetworks(WifiNetworkList *list) {
  if (!list || !commandExists("nmcli"))
    return -1;
  memset(list, 0, sizeof(*list));
  char visibleOutput[16384];
  char *visibleArguments[] = {"nmcli",
                              "--terse",
                              "--escape",
                              "no",
                              "--fields",
                              "IN-USE,SSID,SIGNAL",
                              "device",
                              "wifi",
                              "list",
                              "--rescan",
                              "no",
                              NULL};
  if (runCapture(visibleArguments, visibleOutput, sizeof(visibleOutput), 5000))
    return -1;

  WifiNetwork visible[64] = {0};
  size_t visibleCount = parseVisibleWifi(
      visibleOutput, visible, sizeof(visible) / sizeof(*visible));
  char profiles[8192];
  char *profileArguments[] = {"nmcli",
                              "--terse",
                              "--escape",
                              "no",
                              "--fields",
                              "UUID,TYPE",
                              "connection",
                              "show",
                              NULL};
  if (runCapture(profileArguments, profiles, sizeof(profiles), 2000))
    return -1;

  const char *line = profiles;
  size_t inspected = 0;
  while (line && *line && inspected < 32) {
    const char *end = strchr(line, '\n');
    size_t length = end ? (size_t)(end - line) : strlen(line);
    const char *separator = memchr(line, ':', length);
    if (separator && (size_t)(separator - line) < sizeof(visible[0].uuid) &&
        (!strncmp(separator + 1,
                  "802-11-wireless",
                  length - (size_t)(separator - line) - 1) ||
         !strncmp(
             separator + 1, "wifi", length - (size_t)(separator - line) - 1))) {
      char uuid[sizeof(visible[0].uuid)] = "";
      memcpy(uuid, line, (size_t)(separator - line));
      uuid[separator - line] = '\0';
      char ssid[sizeof(visible[0].ssid)] = "";
      char *ssidArguments[] = {"nmcli",
                               "--escape",
                               "no",
                               "--get-values",
                               "802-11-wireless.ssid",
                               "connection",
                               "show",
                               "uuid",
                               uuid,
                               NULL};
      inspected++;
      if (!runCapture(ssidArguments, ssid, sizeof(ssid), 1500) && ssid[0]) {
        for (size_t i = 0; i < visibleCount; i++) {
          if (strcmp(visible[i].ssid, ssid) != 0 || visible[i].uuid[0])
            continue;
          snprintf(visible[i].uuid, sizeof(visible[i].uuid), "%s", uuid);
          break;
        }
      }
    }
    line = end ? end + 1 : NULL;
  }
  for (size_t i = 0; i < visibleCount && list->count < WIFI_NETWORK_MAX; i++)
    if (visible[i].uuid[0])
      list->networks[list->count++] = visible[i];
  return 0;
}

pid_t wifiRequestScan(void) {
  if (!commandExists("nmcli"))
    return -1;
  char *arguments[] = {"nmcli", "device", "wifi", "rescan", NULL};
  return spawnTracked(arguments);
}

pid_t wifiActivate(const char *uuid) {
  if (!uuid || !uuid[0] || !commandExists("nmcli"))
    return -1;
  char *arguments[] = {
      "nmcli", "--wait", "20", "connection", "up", "uuid", (char *)uuid, NULL};
  return spawnTracked(arguments);
}

int parseDefaultRouteInterface(const char *routes,
                               char *interface,
                               size_t interfaceSize) {
  if (!routes || !interface || interfaceSize == 0)
    return -1;
  const char *line = strchr(routes, '\n');
  line = line ? line + 1 : routes;
  while (*line) {
    const char *end = strchr(line, '\n');
    size_t length = end ? (size_t)(end - line) : strlen(line);
    char copy[512], name[128];
    if (length >= sizeof(copy))
      length = sizeof(copy) - 1;
    memcpy(copy, line, length);
    copy[length] = '\0';
    unsigned long destination, gateway, flags;
    int fields =
        sscanf(copy, "%127s %lx %lx %lx", name, &destination, &gateway, &flags);
    (void)gateway;
    if (fields == 4 && destination == 0 && (flags & 1UL)) {
      snprintf(interface, interfaceSize, "%s", name);
      return 0;
    }
    line = end ? end + 1 : line + length;
  }
  interface[0] = '\0';
  return -1;
}

static void defaultRouteInterface(char *interface, size_t interfaceSize) {
  char routes[16384];
  interface[0] = '\0';
  if (!readTextFile("/proc/net/route", routes, sizeof(routes)))
    parseDefaultRouteInterface(routes, interface, interfaceSize);
}

int parseWirelessQuality(const char *contents,
                         const char *interface,
                         double *quality,
                         int *percent) {
  if (!contents || !interface || !quality || !percent)
    return -1;
  const char *line = contents;
  while (*line) {
    const char *end = strchr(line, '\n');
    size_t length = end ? (size_t)(end - line) : strlen(line);
    char copy[512], name[128];
    if (length >= sizeof(copy))
      length = sizeof(copy) - 1;
    memcpy(copy, line, length);
    copy[length] = '\0';
    double value = 0.0;
    if (sscanf(copy, " %127[^:]: %*s %lf", name, &value) == 2 &&
        !strcmp(name, interface)) {
      int converted = wifiQualityPercent(value);
      if (converted < 0)
        return -1;
      *quality = value;
      *percent = converted;
      return 0;
    }
    line = end ? end + 1 : line + length;
  }
  return -1;
}

static int wirelessStrength(const char *interface, double *rawValue) {
  char contents[16384];
  int strength = -1;
  if (readTextFile("/proc/net/wireless", contents, sizeof(contents)) ||
      parseWirelessQuality(contents, interface, rawValue, &strength))
    return -1;
  return strength;
}

static void findNetworkInterfaces(bool *ethernet,
                                  bool *wifi,
                                  char *wifiInterface,
                                  size_t wifiInterfaceSize) {
  *ethernet = false;
  *wifi = false;
  wifiInterface[0] = '\0';
  char preferredInterface[256];
  defaultRouteInterface(preferredInterface, sizeof(preferredInterface));
  DIR *directory = opendir("/sys/class/net");
  if (!directory)
    return;
  struct dirent *entry;
  while ((entry = readdir(directory))) {
    if (entry->d_name[0] == '.' || !strcmp(entry->d_name, "lo"))
      continue;
    char path[PANEL_PATH_MAX], state[32];
    snprintf(path, sizeof(path), "/sys/class/net/%s/operstate", entry->d_name);
    if (readTextFile(path, state, sizeof(state)) || strcmp(state, "up") != 0)
      continue;
    snprintf(path, sizeof(path), "/sys/class/net/%s/wireless", entry->d_name);
    char phy[PANEL_PATH_MAX];
    snprintf(phy, sizeof(phy), "/sys/class/net/%s/phy80211", entry->d_name);
    if (!access(path, F_OK) || !access(phy, F_OK)) {
      *wifi = true;
      if (!wifiInterface[0] || !strcmp(entry->d_name, preferredInterface))
        snprintf(wifiInterface, wifiInterfaceSize, "%s", entry->d_name);
    } else {
      snprintf(path, sizeof(path), "/sys/class/net/%s/device", entry->d_name);
      if (!access(path, F_OK))
        *ethernet = true;
    }
  }
  closedir(directory);
}

int wifiDiagnostic(WifiDiagnostic *diagnostic) {
  if (!diagnostic)
    return -1;
  memset(diagnostic, 0, sizeof(*diagnostic));
  diagnostic->percent = -1;
  bool ethernet = false, wifi = false;
  findNetworkInterfaces(
      &ethernet, &wifi, diagnostic->interface, sizeof(diagnostic->interface));
  (void)ethernet;
  if (!wifi)
    return -1;
  double rawValue = 0.0;
  int kernelStrength = wirelessStrength(diagnostic->interface, &rawValue);
  if (kernelStrength >= 0) {
    snprintf(diagnostic->backend, sizeof(diagnostic->backend), "kernel-proc");
    diagnostic->rawValue = rawValue;
    diagnostic->percent = kernelStrength;
    return 0;
  }
  if (!commandExists("nmcli"))
    return -1;
  char output[2048], ssid[128];
  int nmcliStrength = -1;
  char *arguments[] = {"nmcli",
                       "--terse",
                       "--escape",
                       "no",
                       "--fields",
                       "IN-USE,SSID,SIGNAL",
                       "device",
                       "wifi",
                       "list",
                       "--rescan",
                       "no",
                       "ifname",
                       diagnostic->interface,
                       NULL};
  if (runCapture(arguments, output, sizeof(output), 1500) ||
      parseNmcliWifi(output, ssid, sizeof(ssid), &nmcliStrength))
    return -1;
  snprintf(diagnostic->backend, sizeof(diagnostic->backend), "nmcli");
  diagnostic->rawValue = nmcliStrength;
  diagnostic->percent = nmcliStrength;
  return 0;
}

void moduleNetwork(const PanelConfig *c, PanelState *s) {
  s->network[0] = '\0';
  if (c->moduleNetwork == MODULE_DISABLED)
    return;
  bool eth = false, wifi = false;
  char ssid[128] = "-", wifiInterface[256] = "";
  int strength = -1;
  findNetworkInterfaces(&eth, &wifi, wifiInterface, sizeof(wifiInterface));
  double rawKernelStrength = 0.0;
  int kernelStrength =
      wifi ? wirelessStrength(wifiInterface, &rawKernelStrength) : -1;
  int nmcliStrength = -1;
  if (wifi && commandExists("nmcli")) {
    char out[2048];
    char *av[] = {"nmcli",
                  "--terse",
                  "--escape",
                  "no",
                  "--fields",
                  "IN-USE,SSID,SIGNAL",
                  "device",
                  "wifi",
                  "list",
                  "--rescan",
                  "no",
                  "ifname",
                  wifiInterface,
                  NULL};
    if (!runCapture(av, out, sizeof(out), 1500))
      parseNmcliWifi(out, ssid, sizeof(ssid), &nmcliStrength);
  }
  strength = kernelStrength >= 0 ? kernelStrength : nmcliStrength;
  char text[256], body[512], wifiText[64] = "";
  if (wifi && strength >= 0)
    snprintf(wifiText,
             sizeof(wifiText),
             "%s%%{O10}%d%%",
             wifiSignalGlyph(strength),
             strength);
  else if (wifi)
    snprintf(wifiText, sizeof(wifiText), "%s", wifiSignalGlyph(-1));
  if (eth && wifiText[0])
    snprintf(text, sizeof(text), "󰈀%%{O4}%s", wifiText);
  else
    snprintf(text,
             sizeof(text),
             "%s",
             eth ? "󰈀" : (wifiText[0] ? wifiText : wifiSignalGlyph(-1)));
  block(body, sizeof(body), c, c->colorNetworkBg, c->colorNetwork, text);
  char tmp[768];
  if (c->internalNetworkMenuAvailable)
    action(tmp, sizeof(tmp), 3, "network|menu", body);
  else
    snprintf(tmp, sizeof(tmp), "%s", body);
  if (appRoleAvailable(c, APP_ROLE_NETWORK_SETTINGS))
    action(s->network, sizeof(s->network), 1, "role|network_settings", tmp);
  else
    snprintf(s->network, sizeof(s->network), "%s", tmp);
}

void moduleBrightnessValue(const PanelConfig *c, PanelState *s, int pct) {
  s->brightness[0] = '\0';
  if (!moduleModeActive(c->moduleBrightness, true))
    return;
  char text[64], body[256], tmp[512];
  snprintf(text, sizeof(text), "%%{O4}%d%%", pct);
  block(body, sizeof(body), c, c->colorBrightnessBg, c->colorBrightness, text);
  action(tmp, sizeof(tmp), 5, "brightness|down", body);
  action(s->brightness, sizeof(s->brightness), 4, "brightness|up", tmp);
}

bool brightnessFactorFormat(int percent, char *value, size_t size) {
  if (percent < 0 || !value || !size)
    return false;
  int written = snprintf(value, size, "%d.%02d", percent / 100, percent % 100);
  return written >= 0 && (size_t)written < size;
}

bool brightnessFactorParse(const char *value, int *percent) {
  if (!value || !percent)
    return false;
  while (isspace((unsigned char)*value))
    value++;
  if (!isdigit((unsigned char)*value))
    return false;

  int whole = 0;
  while (isdigit((unsigned char)*value)) {
    int digit = *value - '0';
    if (whole > (INT_MAX / 100 - digit) / 10)
      return false;
    whole = whole * 10 + digit;
    value++;
  }

  int fraction = 0;
  bool roundUp = false;
  if (*value == '.') {
    value++;
    if (!isdigit((unsigned char)*value))
      return false;
    unsigned digitIndex = 0;
    while (isdigit((unsigned char)*value)) {
      int digit = *value - '0';
      if (digitIndex == 0)
        fraction += digit * 10;
      else if (digitIndex == 1)
        fraction += digit;
      else if (digitIndex == 2)
        roundUp = digit >= 5;
      digitIndex++;
      value++;
    }
  }
  if (*value && !isspace((unsigned char)*value))
    return false;

  int result = whole * 100;
  if (fraction > INT_MAX - result)
    return false;
  result += fraction;
  if (roundUp) {
    if (result == INT_MAX)
      return false;
    result++;
  }
  *percent = result;
  return true;
}

int brightnessPercentFromRaw(unsigned value, unsigned maximum) {
  if (!maximum)
    return 0;
  if (value > maximum)
    value = maximum;
  return (int)(((uint64_t)value * 100U + maximum / 2U) / maximum);
}

unsigned brightnessRawFromPercent(int percent, unsigned maximum) {
  if (percent < 0 || !maximum)
    return 0;
  if (percent > 100)
    percent = 100;
  return (unsigned)(((uint64_t)(unsigned)percent * maximum + 50U) / 100U);
}

bool moduleBrightnessAdjust(const PanelConfig *c,
                            PanelState *s,
                            const char *operation) {
  if (!s->brightnessInitialized || s->brightnessUpdatePending ||
      !s->brightnessOutput[0] || !operation)
    return false;
  int direction = 0;
  if (!strcmp(operation, "up"))
    direction = 1;
  else if (!strcmp(operation, "down"))
    direction = -1;
  else
    return false;
  int target = s->brightnessPercent + direction * c->brightnessStep;
  if (target < 5)
    target = 5;
  if (target > 100)
    target = 100;
  if (target == s->brightnessPercent)
    return false;
  s->brightnessPercent = target;
  moduleBrightnessValue(c, s, target);
  return true;
}

static bool readBrightnessDevice(PanelState *s) {
#ifdef HAVE_GIO
  DIR *directory = opendir("/sys/class/backlight");
  if (!directory)
    return false;
  bool found = false;
  struct dirent *entry;
  while ((entry = readdir(directory))) {
    if (entry->d_name[0] == '.')
      continue;
    char path[PANEL_PATH_MAX];
    char value[64];
    snprintf(path,
             sizeof(path),
             "/sys/class/backlight/%s/max_brightness",
             entry->d_name);
    if (readTextFile(path, value, sizeof(value)))
      continue;
    char *end = NULL;
    errno = 0;
    unsigned long maximum = strtoul(value, &end, 10);
    if (errno || end == value || *end || !maximum || maximum > UINT_MAX)
      continue;
    snprintf(path,
             sizeof(path),
             "/sys/class/backlight/%s/actual_brightness",
             entry->d_name);
    if (readTextFile(path, value, sizeof(value))) {
      snprintf(path,
               sizeof(path),
               "/sys/class/backlight/%s/brightness",
               entry->d_name);
      if (readTextFile(path, value, sizeof(value)))
        continue;
    }
    errno = 0;
    unsigned long current = strtoul(value, &end, 10);
    if (errno || end == value || *end || current > maximum)
      continue;
    size_t nameLength = strlen(entry->d_name);
    if (nameLength >= sizeof(s->brightnessOutput))
      continue;
    memcpy(s->brightnessOutput, entry->d_name, nameLength + 1);
    s->brightnessMaximum = (unsigned)maximum;
    s->brightnessPercent =
        brightnessPercentFromRaw((unsigned)current, (unsigned)maximum);
    s->brightnessHardware = true;
    s->brightnessInitialized = true;
    found = true;
    break;
  }
  closedir(directory);
  return found;
#else
  (void)s;
  return false;
#endif
}

int moduleBrightnessApply(const PanelState *s) {
  if (!s || !s->brightnessInitialized || !s->brightnessOutput[0])
    return -1;
  if (s->brightnessHardware) {
#ifdef HAVE_GIO
    GError *error = NULL;
    GDBusConnection *connection =
        g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);
    if (!connection) {
      logMessage("ERROR",
                 "cannot connect to logind for brightness: %s",
                 error ? error->message : "unknown error");
      g_clear_error(&error);
      return -1;
    }
    unsigned raw =
        brightnessRawFromPercent(s->brightnessPercent, s->brightnessMaximum);
    GVariant *reply = g_dbus_connection_call_sync(
        connection,
        "org.freedesktop.login1",
        "/org/freedesktop/login1/session/auto",
        "org.freedesktop.login1.Session",
        "SetBrightness",
        g_variant_new("(ssu)", "backlight", s->brightnessOutput, raw),
        NULL,
        G_DBUS_CALL_FLAGS_NONE,
        1500,
        NULL,
        &error);
    g_object_unref(connection);
    if (!reply) {
      logMessage("ERROR",
                 "logind brightness update failed: %s",
                 error ? error->message : "unknown error");
      g_clear_error(&error);
      return -1;
    }
    g_variant_unref(reply);
    return 0;
#else
    return -1;
#endif
  }
  char value[32];
  if (!brightnessFactorFormat(s->brightnessPercent, value, sizeof(value)))
    return -1;
  char output[sizeof(s->brightnessOutput)];
  snprintf(output, sizeof(output), "%s", s->brightnessOutput);
  char *argv[] = {"xrandr", "--output", output, "--brightness", value, NULL};
  char ignored[128];
  return runCapture(argv, ignored, sizeof(ignored), 1500);
}

void moduleBrightness(const PanelConfig *c, PanelState *s) {
  s->brightness[0] = '\0';
  s->brightnessInitialized = false;
  s->brightnessHardware = false;
  s->brightnessMaximum = 0;
  s->brightnessOutput[0] = '\0';
  bool hardware = readBrightnessDevice(s);
  bool xrandr = commandExists("xrandr");
  if (!moduleModeActive(c->moduleBrightness, hardware || xrandr))
    return;
  if (hardware) {
    moduleBrightnessValue(c, s, s->brightnessPercent);
    return;
  }
  if (!xrandr)
    return;
  char query[16384], output[64] = "";
  char *qv[] = {"xrandr", "--query", NULL};
  if (!runCapture(qv, query, sizeof(query), 1200)) {
    char *save = NULL;
    for (char *line = strtok_r(query, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
      char state[32], geometry[64];
      if (sscanf(line, "%63s %31s %63s", output, state, geometry) == 3 &&
          !strcmp(state, "connected") && strchr(geometry, '+'))
        break;
      output[0] = '\0';
    }
  }
  char out[32768];
  char *av[] = {"xrandr", "--verbose", "--current", NULL};
  int pct = 100;
  if (*output && !runCapture(av, out, sizeof(out), 1500)) {
    char *section = out;
    while ((section = strstr(section, output))) {
      if ((section == out || section[-1] == '\n') &&
          section[strlen(output)] == ' ')
        break;
      section += strlen(output);
    }
    char *p = section ? strstr(section, "Brightness:") : NULL;
    int parsedPercent;
    if (p && brightnessFactorParse(p + 11, &parsedPercent))
      pct = parsedPercent;
  }
  if (*output) {
    snprintf(s->brightnessOutput, sizeof(s->brightnessOutput), "%s", output);
    s->brightnessPercent = pct;
    s->brightnessInitialized = true;
  }
  moduleBrightnessValue(c, s, pct);
}

static bool jsonInteger(const char *p, int *value) {
  if (!p || !value)
    return false;
  p = strchr(p, ':');
  if (!p)
    return false;
  p++;
  while (*p && !(isdigit((unsigned char)*p) || *p == '-'))
    p++;
  if (!*p)
    return false;
  errno = 0;
  char *end = NULL;
  long parsed = strtol(p, &end, 10);
  if (errno || end == p || parsed < INT_MIN || parsed > INT_MAX)
    return false;
  *value = (int)parsed;
  return true;
}
void moduleWeather(const PanelConfig *c, PanelState *s) {
  char data[32768] = "";
  if (*c->weatherCache)
    readTextFile(c->weatherCache, data, sizeof(data));
  s->weather[0] = '\0';
  if (!moduleModeActive(c->moduleWeather, c->location[0] != '\0'))
    return;
  int rain = 0, temperature = 0;
  bool temperatureValid = false;
  if (data[0]) {
    char *p = strstr(data, "\"chanceofrain\"");
    for (int i = 0; p && i < 8; i++, p = strstr(p + 1, "\"chanceofrain\"")) {
      int v = 0;
      if (jsonInteger(p, &v) && v > rain)
        rain = v;
    }
    p = strstr(data, "\"temp_C\"");
    temperatureValid = jsonInteger(p, &temperature);
  }
  char text[96], body[256], right[512], middle[768];
  if (data[0] && temperatureValid) {
    snprintf(
        text, sizeof(text), "殺%%{O4}%d%%%%{O8}﨎%%{O4}%d°", rain, temperature);
  } else {
    snprintf(text, sizeof(text), "殺%%{O4}—%%{O8}﨎%%{O4}—");
  }
  block(body, sizeof(body), c, c->colorWeatherBg, c->colorWeather, text);
  if (c->internalWeatherForecastAvailable)
    action(right, sizeof(right), 3, "weather|forecast", body);
  else
    snprintf(right, sizeof(right), "%s", body);
  action(middle, sizeof(middle), 2, "weather|refresh", right);
  if (c->weatherLocationCount > 1)
    action(s->weather, sizeof(s->weather), 1, "weather|locations", middle);
  else
    snprintf(s->weather, sizeof(s->weather), "%s", middle);
}

static const char *const WORKSPACE_NUMBER_ICONS[] = {
    "󰬺", "󰬻", "󰬼", "󰬽", "󰬾", "󰬿", "󰭀", "󰭁", "󰭂"};

static void workspaceUnderlineMarkup(const PanelConfig *c,
                                     bool occupied,
                                     char *markup,
                                     size_t size) {
  const char *color = occupied ? c->colorWorkspaceOccupiedUnderline
                               : c->colorWorkspaceEmptyUnderline;
  if (!*color)
    color = *c->colorWorkspaceUnderline ? c->colorWorkspaceUnderline
                                        : c->colorNetwork;
  markup[0] = '\0';
  if (strcmp(color, "none") != 0)
    snprintf(markup, size, "%%{U%s}%%{+w}", color);
}

void moduleWorkspace(const PanelConfig *c, PanelState *s, const char *report) {
  static const char *icons[] = {
      "", "", "", "", "", "", "", "", ""};
  s->workspace[0] = '\0';
  s->focusedWorkspaceKnown = false;
  s->focusedWorkspaceOccupied = false;
  if (!report)
    return;
  char copybuf[PANEL_TEXT_MAX];
  snprintf(
      copybuf, sizeof(copybuf), "%s", report[0] == 'W' ? report + 1 : report);
  bool focused = false;
  unsigned idx = 0;
  char layout = '?';
  char *save = NULL;
  for (char *it = strtok_r(copybuf, ":", &save); it;
       it = strtok_r(NULL, ":", &save)) {
    char type = *it, name[128];
    snprintf(name, sizeof(name), "%s", it + 1);
    if (type == 'M' || type == 'm') {
      focused = type == 'M';
      idx = 0;
    } else if (strchr("OoFfUu", type) && focused) {
      bool occupied = type != 'F' && type != 'f';
      if (isupper((unsigned char)type)) {
        s->focusedWorkspaceKnown = true;
        s->focusedWorkspaceOccupied = occupied;
      }
      const char *fg = c->colorFree, *bg = c->colorFreeBg;
      if (type == 'O' || type == 'U') {
        fg = c->colorFocusedOccupied;
        bg = c->colorFocusedOccupiedBg;
      } else if (type == 'o') {
        fg = c->colorOccupied;
        bg = c->colorOccupiedBg;
      } else if (type == 'F') {
        fg = c->colorFocusedFree;
        bg = c->colorFocusedFreeBg;
      } else if (type == 'u') {
        fg = c->colorUrgent;
        bg = c->colorUrgentBg;
      }
      char underline[32], part[512];
      workspaceUnderlineMarkup(c, occupied, underline, sizeof(underline));
      const char *tag =
          idx < 9 ? (s->workspaceNumericIcons ? WORKSPACE_NUMBER_ICONS[idx]
                                              : icons[idx])
                  : name;
      snprintf(part,
               sizeof(part),
               "%%{F%s}%%{B%s}%s%%{A1:workspace|%s:} %s "
               "%%{A}%%{B-}%%{F-}%%{-u}",
               fg,
               bg,
               underline,
               name,
               tag);
      strncat(
          s->workspace, part, sizeof(s->workspace) - strlen(s->workspace) - 1);
      idx++;
    } else if (type == 'L' && focused)
      layout = *name;
  }
  char tail[128];
  snprintf(tail,
           sizeof(tail),
           "%%{F%s}%%{B%s} %s %%{B-}%%{F-}",
           c->colorFree,
           c->colorBg,
           layout == 'T'   ? "[TILED]"
           : layout == 'M' ? "[MONOCLE]"
                           : "[UNKNOWN]");
  strncat(s->workspace, tail, sizeof(s->workspace) - strlen(s->workspace) - 1);
}

void moduleWorkspaceEwmh(const PanelConfig *c,
                         PanelState *s,
                         const WorkspaceSnapshot *snapshot) {
  s->workspace[0] = '\0';
  s->focusedWorkspaceKnown = false;
  s->focusedWorkspaceOccupied = false;
  if (!snapshot || snapshot->count == 0 ||
      snapshot->count > PANEL_WORKSPACE_MAX ||
      snapshot->current >= snapshot->count)
    return;
  s->focusedWorkspaceKnown = true;
  s->focusedWorkspaceOccupied = snapshot->occupied[snapshot->current];
  for (size_t i = 0; i < snapshot->count; i++) {
    bool focused = i == snapshot->current;
    const char *fg = c->colorFree;
    const char *bg = c->colorFreeBg;
    if (focused && snapshot->urgent[i]) {
      fg = c->colorFocusedUrgent;
      bg = c->colorFocusedUrgentBg;
    } else if (focused && snapshot->occupied[i]) {
      fg = c->colorFocusedOccupied;
      bg = c->colorFocusedOccupiedBg;
    } else if (focused) {
      fg = c->colorFocusedFree;
      bg = c->colorFocusedFreeBg;
    } else if (snapshot->urgent[i]) {
      fg = c->colorUrgent;
      bg = c->colorUrgentBg;
    } else if (snapshot->occupied[i]) {
      fg = c->colorOccupied;
      bg = c->colorOccupiedBg;
    }
    char fallback[16], label[128], underline[32], part[512];
    workspaceUnderlineMarkup(
        c, snapshot->occupied[i], underline, sizeof(underline));
    snprintf(fallback, sizeof(fallback), "%u", (unsigned)i + 1U);
    shellQuoteAction(snapshot->names[i][0] ? snapshot->names[i] : fallback,
                     label,
                     sizeof(label));
    snprintf(part,
             sizeof(part),
             "%%{F%s}%%{B%s}%s%%{A1:workspace|%zu:} %s "
             "%%{A}%%{B-}%%{F-}%%{-u}",
             fg,
             bg,
             underline,
             i,
             s->workspaceNumericIcons && i < 9 ? WORKSPACE_NUMBER_ICONS[i]
                                               : label);
    strncat(
        s->workspace, part, sizeof(s->workspace) - strlen(s->workspace) - 1);
  }
}

void moduleStatic(const PanelConfig *c, PanelState *s) {
  char body[256];
  s->launcher[0] = '\0';
  s->power[0] = '\0';
  bool internalLauncher = strcmp(c->applicationLauncher, "external") != 0 &&
                          strcmp(c->applicationLauncher, "disabled") != 0 &&
                          c->internalLauncherAvailable;
  bool externalLauncher = strcmp(c->applicationLauncher, "internal") != 0 &&
                          strcmp(c->applicationLauncher, "disabled") != 0 &&
                          appSpecAvailable(c, c->launcher);
  if (moduleModeActive(c->moduleLauncher,
                       internalLauncher || externalLauncher)) {
    block(body, sizeof(body), c, c->colorLauncherBg, c->colorFg, "");
    action(s->launcher, sizeof(s->launcher), 1, "launcher", body);
  }
  bool internalPower = strcmp(c->powerMenuMode, "external") != 0 &&
                       strcmp(c->powerMenuMode, "disabled") != 0 &&
                       c->internalPowerAvailable;
  bool externalPower = strcmp(c->powerMenuMode, "internal") != 0 &&
                       strcmp(c->powerMenuMode, "disabled") != 0 &&
                       appSpecAvailable(c, c->powerMenu);
  if (moduleModeActive(c->modulePower, internalPower || externalPower)) {
    block(body,
          sizeof(body),
          c,
          c->colorPowerBg,
          c->colorPower[0] ? c->colorPower : c->colorFg,
          "");
    action(s->power, sizeof(s->power), 1, "power", body);
  }
}

void moduleInhibitor(const PanelConfig *c,
                     PanelState *s,
                     bool available,
                     bool active) {
  s->inhibitor[0] = '\0';
  if (!moduleModeActive(c->moduleInhibitor, available) || !available)
    return;
  char body[128];
  block(body,
        sizeof(body),
        c,
        c->colorInhibitorBg,
        active ? c->colorWarning : c->colorFree,
        c->iconFont[0] ? "" : "☕");
  action(s->inhibitor, sizeof(s->inhibitor), 1, "inhibitor|toggle", body);
}

void moduleTimer(const PanelConfig *c,
                 PanelState *s,
                 unsigned minutes,
                 TimerDisplay display,
                 unsigned animationFrame) {
  s->timer[0] = '\0';
  if (!moduleModeActive(c->moduleTimer, true))
    return;
  char text[64], body[256];
  static const char *const ANIMATION_GLYPHS[TIMER_ANIMATION_FRAMES] = {
      "󰪞", "󰪟", "󰪠", "󰪡", "󰪢", "󰪣", "󰪤", "󰪥"};
  const char *glyph = "⏲";
  if (c->iconFont[0]) {
    switch (display) {
    case TIMER_DISPLAY_SET:
      glyph = "󰀡";
      break;
    case TIMER_DISPLAY_RUNNING:
      glyph = ANIMATION_GLYPHS[animationFrame % TIMER_ANIMATION_FRAMES];
      break;
    case TIMER_DISPLAY_PAUSED:
      glyph = "󰚎";
      break;
    case TIMER_DISPLAY_EXPIRED:
      glyph = "󰀢";
      break;
    case TIMER_DISPLAY_RESET:
      glyph = "󰀣";
      break;
    case TIMER_DISPLAY_EMPTY:
    default:
      glyph = "󰀠";
      break;
    }
  }
  bool active = display == TIMER_DISPLAY_SET ||
                display == TIMER_DISPLAY_RUNNING ||
                display == TIMER_DISPLAY_PAUSED;
  if (active)
    snprintf(text, sizeof(text), "%u%%{O4}%s", minutes, glyph);
  else
    snprintf(text, sizeof(text), "%s", glyph);
  block(body,
        sizeof(body),
        c,
        c->colorTimerBg,
        active ? c->colorWarning : c->colorClock,
        text);
  snprintf(s->timer,
           sizeof(s->timer),
           "%%{A1:timer|toggle:}%%{A3:timer|reset:}"
           "%%{A4:timer|up:}%%{A5:timer|down:}%s"
           "%%{A}%%{A}%%{A}%%{A}",
           body);
}

void renderPanel(const PanelState *s, char *out, size_t n) {
  snprintf(out,
           n,
           "%%{l}%s%s%%{c}%s%%{r}%s%s%s%s%s%s%s%s%s%s%s%s\n",
           s->launcher,
           s->workspace,
           s->title,
           s->screencast,
           s->timer,
           s->inhibitor,
           s->weather,
           s->battery,
           s->network,
           s->brightness,
           s->volume,
           s->cpu,
           s->clock,
           s->tray,
           s->power);
}
