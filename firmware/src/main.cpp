// What phones give away, on the M5Stack CoreS3 / CoreS3 SE: what nearby iPhones, Android
// phones and their earbuds say about themselves in their Bluetooth adverts. It scans
// passively, so it never sends anything.
//
// Apple devices send Continuity messages (maker data 0x004C): type, length, then the bytes.
// The layouts come from the furiousMAC continuity research
// (https://github.com/furiousMAC/continuity), not from Apple, which doesn't publish them:
//   - Nearby Info (0x10): the low 4 bits of the first byte say what the user is doing,
//     such as screen on, idle, driving or on a call.
//   - Proximity Pairing (0x07), from AirPods and Beats: model, left and right battery (the
//     4 high bits are right, the 4 low bits left, in tens of percent), the case battery,
//     and a lid open counter.
//   - Instant Hotspot (0x0E), from iPhones with mobile data: battery, network type, bars.
//   - Nearby Action (0x0F): what the device is asking for, such as a Wi-Fi password.
// Android phones and earbuds use Google's documented Fast Pair adverts (service 0xFE2C):
// three bytes of model ID in pairing mode, account data once paired. Google, Samsung and
// Microsoft Phone Link services say whose device it is.
//
// Some messages carry short hashes of the owner's phone number, email and Apple ID. The app
// never shows or prints them. It keeps devices in memory for 30 seconds and saves nothing.
//
// The screen shows counts: how many of each kind of device are near, and how many are doing
// each thing (screen on, on a call, asking for Wi-Fi...). Tap it for the list of devices,
// drag to scroll, and tap the top bar to go back.
//
// Serial: "list" prints the counts and the list; "raw" turns on printing each message's bytes,
// leaving out the hashes, to check the decoding; "shot" sends the screen as RGB565 rows.

#include <M5Unified.h>
#include <NimBLEDevice.h>
#include "esp_random.h"

static const int W = 240, H = 320;
static const uint16_t GREY = 0x8410;
static const uint32_t WINDOW_MS = 30000;          // devices heard in the last 30 seconds

static M5Canvas frame(&M5.Display);

// ---- adverts, from the scan task to the loop --------------------------------------------
struct Advert { uint32_t key; int8_t rssi; uint8_t len; uint8_t bytes[62]; };
static QueueHandle_t adverts;
static uint32_t salt;

static uint32_t fnv(uint32_t h, const uint8_t *p, int n) {
  for (int i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}

class Scanned : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice *dev) override {
    const std::vector<uint8_t> &p = dev->getPayload();
    Advert x;
    x.key = fnv(2166136261u ^ salt, dev->getAddress().getVal(), 6);   // no addresses kept
    x.rssi = dev->getRSSI();
    x.len = min(p.size(), sizeof x.bytes);
    memcpy(x.bytes, p.data(), x.len);
    xQueueSend(adverts, &x, 0);
  }
  void onScanEnd(const NimBLEScanResults &, int) override { NimBLEDevice::getScan()->start(0, false, true); }
} scanned;

// ---- reading an advert -------------------------------------------------------------------
struct Parsed {
  int company = -1;
  const uint8_t *mdata = nullptr; int mlen = 0;
  uint16_t uuids[8]; int nUuid = 0;
  uint16_t sdataId[4]; const uint8_t *sdata[4]; int sdataLen[4]; int nSdata = 0;
};

static void parse(const uint8_t *p, int len, Parsed &a) {
  for (int i = 0; i + 1 < len;) {
    int n = p[i];
    if (n == 0 || i + 1 + n > len) break;
    uint8_t type = p[i + 1];
    const uint8_t *d = p + i + 2;
    int dn = n - 1;
    if (type == 0xFF && dn >= 2 && a.company < 0) {
      a.company = d[0] | d[1] << 8;
      a.mdata = d + 2;
      a.mlen = dn - 2;
    } else if ((type == 0x02 || type == 0x03) && dn >= 2) {
      for (int k = 0; k + 1 < dn && a.nUuid < 8; k += 2) a.uuids[a.nUuid++] = d[k] | d[k + 1] << 8;
    } else if (type == 0x16 && dn >= 2) {
      uint16_t u = d[0] | d[1] << 8;
      if (a.nUuid < 8) a.uuids[a.nUuid++] = u;
      if (a.nSdata < 4) { a.sdataId[a.nSdata] = u; a.sdata[a.nSdata] = d + 2; a.sdataLen[a.nSdata++] = dn - 2; }
    }
    i += 1 + n;
  }
}

static bool hasUuid(const Parsed &a, uint16_t u) {
  for (int i = 0; i < a.nUuid; i++) if (a.uuids[i] == u) return true;
  return false;
}

static const uint8_t *sdataOf(const Parsed &a, uint16_t u, int &len) {
  for (int i = 0; i < a.nSdata; i++) if (a.sdataId[i] == u) { len = a.sdataLen[i]; return a.sdata[i]; }
  return nullptr;
}

// ---- what the messages mean (furiousMAC's tables) ---------------------------------------
static const char *activity(int code) {
  switch (code) {
    case 0x00: return "activity unknown";
    case 0x01: return "activity reporting off";
    case 0x03: return "idle";
    case 0x05: return "audio playing, screen locked";
    case 0x07: return "screen on";
    case 0x09: return "screen on, video playing";
    case 0x0A: return "watch on wrist, unlocked";
    case 0x0B: return "used recently";
    case 0x0D: return "driving";
    case 0x0E: return "on a call";
  }
  return nullptr;
}

static const char *nearbyAction(int t) {
  switch (t) {
    case 0x01: return "Apple TV setup";       case 0x04: return "phone backup";
    case 0x05: return "Watch setup";          case 0x06: return "Apple TV pairing";
    case 0x07: return "internet relay";       case 0x08: return "asking for a Wi-Fi password";
    case 0x09: return "iPhone setup";         case 0x0A: return "repair";
    case 0x0B: return "speaker setup";        case 0x0C: return "Apple Pay";
    case 0x0D: return "home audio setup";     case 0x0E: return "developer pairing";
    case 0x0F: return "answered a call";      case 0x10: return "ended a call";
    case 0x13: return "AutoFill";             case 0x15: return "remote management";
    case 0x17: return "remote display";
  }
  return nullptr;
}

static const char *appleMessage(int t) {
  switch (t) {
    case 0x02: return "iBeacon";          case 0x05: return "AirDrop";        case 0x06: return "HomeKit";
    case 0x07: return "Proximity Pairing"; case 0x09: return "AirPlay";       case 0x0B: return "Watch unlock";
    case 0x0C: return "Handoff";          case 0x0D: return "Hotspot search"; case 0x0E: return "Instant Hotspot";
    case 0x0F: return "Nearby Action";    case 0x10: return "Nearby Info";    case 0x12: return "Find My";
  }
  return nullptr;
}

static const char *cellType(int t) {
  static const char *names[] = {"4G (GSM)", "1xRTT", "GPRS", "EDGE", "3G (EV-DO)", "3G", "4G", "LTE"};
  return t >= 0 && t < 8 ? names[t] : nullptr;
}

// ---- devices -----------------------------------------------------------------------------
enum Group : uint8_t { G_APPLE, G_WATCH, G_PODS, G_AIRPLAY, G_ANDROID, G_BUDS, G_FINDMY, G_N };
static const char *GROUPS[G_N] = {"iPhones, iPads, Macs", "Apple Watches", "AirPods and Beats", "AirPlay speakers, TVs",
                                  "Android and Samsung", "Android earbuds", "Find My tags"};

struct Heard {                                     // what one advert says
  int group = -1, activity = -1, lid = -1;
  uint32_t apple = 0;                              // a bit per Apple message type
  bool hotspot = false, wifi = false, pairing = false;
  char kind[24] = "", what[64] = "";
};

struct Device {
  uint32_t key, first, last, lidAt, wifiAt;
  int8_t rssi;
  int8_t activity;                                 // last Nearby Info activity, -1 until heard
  int lid;                                         // AirPods lid open counter, -1 until heard
  uint8_t group;
  bool hotspot, pairing;
  uint32_t apple;
  char kind[24], what[64];
};
enum { MAXDEV = 96 };
static Device dev[MAXDEV];
static int nDev;
static bool raw;

static void add(const char *s, char *out, int n) {
  if (!*s) return;
  int k = strlen(out);
  snprintf(out + k, n - k, "%s%s", k ? ", " : "", s);
}

static void battery(char *s, int n, const char *label, int v) {
  if (v <= 10) snprintf(s, n, "%s %d%%", label, v * 10);
  else snprintf(s, n, "%s -", label);              // 15: not in reach; the doc has seen >10 too
}

// Returns false for adverts this app doesn't cover.
static bool decode(const Parsed &a, Heard &h) {
  char s[48];
  if (a.company == 0x004C) {
    bool watch = false, airplay = false, findMy = false;
    const char *pods = nullptr;
    for (int i = 0; i + 1 < a.mlen;) {
      int t = a.mdata[i], len = a.mdata[i + 1];
      const uint8_t *m = a.mdata + i + 2;
      if (i + 2 + len > a.mlen) break;
      if (t < 32) h.apple |= 1u << t;
      if (raw) {                                   // the bytes, minus anything that holds hashes
        Serial.printf("raw apple %02X:", t);
        int show = (t == 0x0F) ? min(len, 2) : (t == 0x05 || t == 0x0C || t == 0x12) ? 0 : len;
        for (int k = 0; k < show; k++) Serial.printf(" %02X", m[k]);
        if (show < len) Serial.printf(" (+%d bytes not shown)", len - show);
        Serial.println();
      }
      switch (t) {
        case 0x10:
          if (len >= 1) {
            h.activity = m[0] & 0x0F;
            if (activity(h.activity)) add(activity(h.activity), h.what, 64);
          }
          break;
        case 0x07:
          if (len >= 8) {
            int model = m[1] << 8 | m[2];
            pods = model == 0x0E20 ? "AirPods Pro" : "AirPods or Beats";
            char l[12], r[12], c[16];
            battery(l, sizeof l, "L", m[4] & 0x0F);
            battery(r, sizeof r, "R", m[4] >> 4);
            battery(c, sizeof c, "case", m[5] & 0x0F);
            snprintf(s, sizeof s, "%s %s %s", l, r, c);
            add(s, h.what, 64);
            h.lid = m[6];
          }
          break;
        case 0x0E:
          h.hotspot = true;
          if (len >= 6) {
            const char *net = cellType(m[3] | m[4] << 8);
            snprintf(s, sizeof s, "hotspot, battery %d%%%s%s, %d bars", m[2], net ? ", " : "", net ? net : "", m[5]);
            add(s, h.what, 64);
          }
          break;
        case 0x0F:
          if (len >= 2) {
            if (m[1] == 0x08) h.wifi = true;
            if (nearbyAction(m[1])) add(nearbyAction(m[1]), h.what, 64);
          }
          break;
        case 0x0B: watch = true; break;
        case 0x09: airplay = true; break;
        case 0x12:
          findMy = true;
          add(len >= 0x19 ? "away from owner" : "owner close", h.what, 64);
          break;
        case 0x05: add("AirDrop", h.what, 64); break;
        case 0x0C: add("Handoff", h.what, 64); break;
      }
      i += 2 + len;
    }
    h.group = pods ? G_PODS : watch ? G_WATCH : findMy ? G_FINDMY : airplay ? G_AIRPLAY : G_APPLE;
    strcpy(h.kind, pods ? pods : watch ? "Apple Watch" : h.hotspot ? "iPhone" : findMy ? "Find My device" :
                   airplay ? "AirPlay device" : "Apple device");
    if (airplay && !h.what[0]) add("AirPlay", h.what, 64);
    return true;
  }
  int n;
  const uint8_t *d;
  if ((d = sdataOf(a, 0xFE2C, n))) {               // Google Fast Pair
    h.group = G_BUDS;
    strcpy(h.kind, "Fast Pair earbuds");
    if (n == 3) {
      h.pairing = true;
      snprintf(s, sizeof s, "pairing mode, model %02X%02X%02X", d[0], d[1], d[2]);
      add(s, h.what, 64);
    } else if (n >= 2 && d[0] == 0x00 && ((d[1] & 0x0F) == 0 || (d[1] & 0x0F) == 2)) add("paired to a Google account", h.what, 64);
    if (raw) { Serial.print("raw fastpair:"); for (int k = 0; k < min(n, 4); k++) Serial.printf(" %02X", d[k]); Serial.println(n > 4 ? " ..." : ""); }
    return true;
  }
  if ((d = sdataOf(a, 0xFEAA, n)) && n >= 1 && (d[0] == 0x40 || d[0] == 0x41)) {
    h.group = G_FINDMY;
    strcpy(h.kind, "Google Find My");
    return true;
  }
  h.group = G_ANDROID;
  if (hasUuid(a, 0xFD5A)) { strcpy(h.kind, "Samsung device"); add("SmartThings Find", h.what, 64); return true; }
  if (hasUuid(a, 0xFEF3) || hasUuid(a, 0xFCF1)) { strcpy(h.kind, "Android phone"); add("Google services", h.what, 64); return true; }
  if (a.company == 0x0075) { strcpy(h.kind, "Samsung device"); return true; }
  if (a.company == 0x0006 && a.mlen >= 2 && a.mdata[0] == 0x01) {   // Microsoft: Phone Link
    int t = a.mdata[1] & 0x1F;
    if (t == 8) { strcpy(h.kind, "Android phone"); add("Phone Link", h.what, 64); return true; }
    if (t == 6) { h.group = G_APPLE; strcpy(h.kind, "iPhone"); add("Phone Link", h.what, 64); return true; }
  }
  return false;
}

static void hear(const Advert &x, uint32_t now) {
  Parsed a;
  parse(x.bytes, x.len, a);
  Heard h;
  if (!decode(a, h)) return;
  Device *d = nullptr;
  for (int i = 0; i < nDev; i++) if (dev[i].key == x.key) { d = &dev[i]; break; }
  if (!d) {
    int i = nDev < MAXDEV ? nDev++ : 0;
    if (nDev == MAXDEV) for (int j = 1; j < nDev; j++) if (dev[j].last < dev[i].last) i = j;
    d = &dev[i];
    *d = {};
    d->key = x.key;
    d->first = now;
    d->rssi = x.rssi;
    d->lid = -1;
    d->activity = -1;
    d->group = h.group;
  }
  // A device sends several adverts in turn: keep the telling kind, and the last detail.
  if (strcmp(h.kind, "Apple device") || !d->kind[0]) { strcpy(d->kind, h.kind); d->group = h.group; }
  if (h.what[0]) strcpy(d->what, h.what);
  if (h.activity >= 0) d->activity = h.activity;
  if (h.lid >= 0) {
    if (d->lid >= 0 && h.lid != d->lid) d->lidAt = now;
    d->lid = h.lid;
  }
  if (h.wifi) d->wifiAt = now;
  d->hotspot |= h.hotspot;
  d->apple |= h.apple;
  d->pairing = h.pairing || (d->pairing && strcmp(h.kind, "Fast Pair earbuds"));
  d->rssi = (3 * d->rssi + x.rssi) / 4;
  d->last = now;
}

static void forgetOld(uint32_t now) {
  int j = 0;
  for (int i = 0; i < nDev; i++) if (now - dev[i].last < WINDOW_MS) dev[j++] = dev[i];
  nDev = j;
}

// The detail list: by group, then by when first heard, so rows don't jump about.
static int order[MAXDEV];
static void sortList() {
  for (int i = 0; i < nDev; i++) order[i] = i;
  auto before = [](const Device &p, const Device &q) { return p.group != q.group ? p.group < q.group : p.first < q.first; };
  for (int i = 1; i < nDev; i++)
    for (int j = i; j > 0 && before(dev[order[j]], dev[order[j - 1]]); j--) { int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t; }
}

static void detail(const Device &d, uint32_t now, char *s, int n) {
  snprintf(s, n, "%s", d.what);
  if (d.lidAt && now - d.lidAt < 60000) {
    char t[24];
    snprintf(t, sizeof t, "lid %us ago", (unsigned)((now - d.lidAt) / 1000));
    add(t, s, n);
  }
}

// ---- the summary's counts ----------------------------------------------------------------
enum { S_SCREEN, S_AUDIO, S_DRIVING, S_CALL, S_HOTSPOT, S_WIFI, S_LID, S_PAIRING, S_N };
static const char *STATES[S_N] = {"Screens on", "Audio playing, locked", "Driving", "On a call", "Offering a hotspot",
                                  "Asking for Wi-Fi", "AirPods lids opened", "Earbuds pairing"};

static bool inState(const Device &d, int k, uint32_t now) {
  switch (k) {
    case S_SCREEN: return d.activity == 0x07 || d.activity == 0x09;
    case S_AUDIO: return d.activity == 0x05;
    case S_DRIVING: return d.activity == 0x0D;
    case S_CALL: return d.activity == 0x0E;
    case S_HOTSPOT: return d.hotspot;
    case S_WIFI: return d.wifiAt;
    case S_LID: return d.lidAt && now - d.lidAt < 60000;
    case S_PAIRING: return d.pairing;
  }
  return false;
}

static void count(uint32_t now, int *groups, int *states) {
  memset(groups, 0, G_N * sizeof(int));
  memset(states, 0, S_N * sizeof(int));
  for (int i = 0; i < nDev; i++) {
    groups[dev[i].group]++;
    for (int k = 0; k < S_N; k++) if (inState(dev[i], k, now)) states[k]++;
  }
}

// ---- screen ------------------------------------------------------------------------------
// Two summary screens, Nearby and Right now, chosen with the buttons along the bottom. Tap a
// row for the devices it counts, or below the rows for all of them: drag to scroll the
// list, tap a device for all it says, and tap the top bar to go back.
static const int TOP = 44, BTN_Y = 276, ROWH = 28;
enum Screen { NEARBY, NOW, LIST, DEVICE };
static Screen screen = NEARBY, summary = NEARBY;   // summary: the one the list goes back to
static int scrollY, listHeight;
static uint32_t devKey;                           // the device on the DEVICE screen
enum { MAXROWS = MAXDEV };
static int rowY[MAXROWS], rowH[MAXROWS], nRows;    // where each list row is, before scrolling
static uint32_t rowKey[MAXROWS];
static int filter = -1;                            // the row tapped: a group or state; -1 all

static bool shown(const Device &d, uint32_t now) {
  if (filter < 0) return true;
  return summary == NEARBY ? d.group == filter : inState(d, filter, now);
}

static void header(const char *title, const char *sub) {
  frame.fillRect(0, 0, W, TOP, TFT_BLACK);
  frame.setTextDatum(top_center);
  frame.setFont(&fonts::FreeSansBold9pt7b);
  if (frame.textWidth(title) > W - 8) frame.setFont(&fonts::Font2);   // too wide: smaller, so it fits
  frame.setTextColor(TFT_WHITE);
  frame.drawString(title, W / 2, 6);
  frame.setFont(&fonts::Font2);
  frame.setTextColor(GREY);
  frame.drawString(sub, W / 2, 26);
  frame.drawFastHLine(0, TOP - 2, W, 0x2104);
}

static void buttons() {
  frame.fillRect(0, BTN_Y, W, H - BTN_Y, TFT_BLACK);
  const char *label[2] = {"Nearby", "Right now"};
  for (int b = 0; b < 2; b++) {
    int x = b * W / 2 + 4, w = W / 2 - 8;
    bool on = summary == b;
    frame.fillRoundRect(x, BTN_Y + 4, w, H - BTN_Y - 8, 8, on ? 0x0339 : 0x2104);
    frame.setFont(&fonts::FreeSansBold9pt7b);
    frame.setTextColor(on ? TFT_WHITE : 0xC618);
    frame.setTextDatum(middle_center);
    frame.drawString(label[b], x + w / 2, (BTN_Y + H) / 2);
  }
}

static void countRow(int y, const char *label, int n) {
  char s[8];
  snprintf(s, sizeof s, "%d", n);
  frame.setFont(&fonts::FreeSans9pt7b);
  frame.setTextColor(n ? TFT_WHITE : GREY);
  frame.setTextDatum(middle_left);
  frame.drawString(label, 12, y + ROWH / 2);
  frame.setFont(&fonts::FreeSansBold9pt7b);
  frame.setTextDatum(middle_right);
  frame.drawString(s, W - 12, y + ROWH / 2);
}

static void drawSummary(uint32_t now) {
  int groups[G_N], states[S_N];
  count(now, groups, states);
  frame.fillScreen(TFT_BLACK);
  int y = TOP + 2;
  if (screen == NEARBY) {
    header("Nearby", "Devices heard. Tap for the list.");
    for (int g = 0; g < G_N; g++, y += ROWH) countRow(y, GROUPS[g], groups[g]);
  } else {
    header("Right now", "What they say. Tap for the list.");
    for (int k = 0; k < S_N; k++, y += ROWH) countRow(y, STATES[k], states[k]);
  }
}

// Splits a detail line at its commas so each piece fits the screen, in the small font.
static int wrap(const char *s, char lines[][96], int most, int width = W - 12) {
  frame.setFont(&fonts::Font2);
  int n = 0;
  lines[0][0] = 0;
  while (*s && n < most) {
    const char *end = strstr(s, ", ");
    int k = end ? end - s : strlen(s);
    char piece[96];
    snprintf(piece, sizeof piece, "%.*s", k, s);
    char joined[192];
    snprintf(joined, sizeof joined, "%s%s%s", lines[n], lines[n][0] ? ", " : "", piece);
    if (lines[n][0] && frame.textWidth(joined) > width) {
      if (++n == most) break;
      snprintf(lines[n], 96, "%s", piece);
    } else snprintf(lines[n], 96, "%s", joined);
    s += k;
    if (*s) s += 2;
  }
  return lines[0][0] ? min(n + 1, most) : 0;
}

static void drawList(uint32_t now) {
  sortList();
  scrollY = constrain(scrollY, 0, max(0, listHeight - (BTN_Y - TOP)));
  frame.fillScreen(TFT_BLACK);
  int y = TOP + 2 - scrollY;
  int n = 0;
  nRows = 0;
  for (int r = 0; r < nDev; r++) {
    const Device &d = dev[order[r]];
    if (!shown(d, now)) continue;
    n++;
    char s[96], lines[3][96];
    detail(d, now, s, sizeof s);
    int nl = wrap(s, lines, 3);
    int h = 20 + nl * 16 + 4;
    if (nRows < MAXROWS) { rowY[nRows] = y + scrollY; rowH[nRows] = h; rowKey[nRows++] = d.key; }
    if (y + h >= TOP && y <= BTN_Y) {
      frame.setTextDatum(top_left);
      frame.setFont(&fonts::FreeSansBold9pt7b);
      frame.setTextColor(TFT_WHITE);
      frame.drawString(d.kind, 6, y);
      snprintf(s, sizeof s, "%d dBm", d.rssi);
      frame.setTextDatum(top_right);
      frame.setFont(&fonts::Font2);
      frame.setTextColor(GREY);
      frame.drawString(s, W - 6, y + 2);
      frame.setTextDatum(top_left);
      frame.setTextColor(TFT_CYAN);
      for (int k = 0; k < nl; k++) frame.drawString(lines[k], 6, y + 20 + k * 16);
    }
    y += h;
  }
  listHeight = y + scrollY - TOP;
  char sub[48];
  const char *what = filter < 0 ? "All devices" : summary == NEARBY ? GROUPS[filter] : STATES[filter];
  snprintf(sub, sizeof sub, "%s: %d", what, n);
  header("< Back", sub);                           // drawn last, over any row under it
}

static void span(char *s, int n, uint32_t ms) {
  uint32_t sec = ms / 1000;
  if (sec < 60) snprintf(s, n, "%u s", (unsigned)sec);
  else snprintf(s, n, "%u min %u s", (unsigned)(sec / 60), (unsigned)(sec % 60));
}

// One labelled item: the label in grey, the value wrapped beside it.
static int item(int y, const char *label, const char *value) {
  char lines[4][96];
  int nl = wrap(value, lines, 4, W - 98);
  frame.setFont(&fonts::Font2);
  frame.setTextDatum(top_left);
  frame.setTextColor(GREY);
  frame.drawString(label, 8, y);
  frame.setTextColor(TFT_WHITE);
  for (int k = 0; k < nl; k++) frame.drawString(lines[k], 90, y + k * 16);
  return y + max(nl, 1) * 16 + 6;
}

static void drawDevice(uint32_t now) {
  frame.fillScreen(TFT_BLACK);
  const Device *d = nullptr;
  for (int i = 0; i < nDev; i++) if (dev[i].key == devKey) d = &dev[i];
  if (!d) {
    header("< Back", "Gone");
    frame.setFont(&fonts::FreeSans9pt7b);
    frame.setTextColor(GREY);
    frame.setTextDatum(top_center);
    frame.drawString("Not heard for 30 s.", W / 2, 140);
    return;
  }
  header("< Back", d->kind);
  char s[96];
  int y = TOP + 6;
  snprintf(s, sizeof s, "%d dBm", d->rssi);
  y = item(y, "Signal", s);
  span(s, sizeof s, now - d->first);
  y = item(y, "Heard for", s);
  span(s, sizeof s, now - d->last);
  y = item(y, "Last heard", s);
  detail(*d, now, s, sizeof s);
  if (s[0]) y = item(y, "Says", s);
  s[0] = 0;
  for (int t = 0; t < 32; t++) if ((d->apple >> t) & 1) {
    char hex[8];
    const char *m = appleMessage(t);
    if (!m) { snprintf(hex, sizeof hex, "0x%02X", t); m = hex; }
    add(m, s, sizeof s);
  }
  if (s[0]) y = item(y, "Messages", s);
}

static void draw(uint32_t now) {
  if (screen == LIST) drawList(now); else if (screen == DEVICE) drawDevice(now); else drawSummary(now);
  buttons();                                       // drawn last, over any row under them
  frame.pushSprite(0, 0);                          // the whole frame at once, so nothing flickers
}

static bool touch() {
  auto t = M5.Touch.getDetail();
  if (screen == LIST && t.isPressed() && t.deltaY()) { scrollY -= t.deltaY(); return true; }
  if (!t.wasClicked()) return false;
  if (t.y >= BTN_Y) { screen = summary = t.x < W / 2 ? NEARBY : NOW; return true; }
  if (screen == DEVICE) { if (t.y < TOP) { screen = LIST; return true; } return false; }
  if (screen == LIST) {
    if (t.y < TOP) { screen = summary; return true; }
    for (int r = 0; r < nRows; r++)
      if (t.y + scrollY >= rowY[r] && t.y + scrollY < rowY[r] + rowH[r]) { devKey = rowKey[r]; screen = DEVICE; return true; }
    return false;
  }
  int row = (t.y - TOP - 2) / ROWH, rows = screen == NEARBY ? G_N : S_N;
  filter = t.y >= TOP + 2 && row < rows ? row : -1;
  screen = LIST;
  scrollY = 0;
  return true;
}

// ---- serial ------------------------------------------------------------------------------
static void serial(uint32_t now) {
  static char line[16];
  static int len;
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') { if (len < 15) line[len++] = c; continue; }
    line[len] = 0;
    len = 0;
    if (!strcmp(line, "list")) {
      int groups[G_N], states[S_N];
      count(now, groups, states);
      Serial.printf("--- %d devices\n", nDev);
      for (int g = 0; g < G_N; g++) Serial.printf("%s: %d\n", GROUPS[g], groups[g]);
      for (int k = 0; k < S_N; k++) Serial.printf("%s: %d\n", STATES[k], states[k]);
      sortList();
      for (int i = 0; i < nDev; i++) {
        char s[96];
        detail(dev[order[i]], now, s, sizeof s);
        Serial.printf("%4d dBm  %s: %s\n", dev[order[i]].rssi, dev[order[i]].kind, s);
      }
    }
    if (!strcmp(line, "raw")) { raw = !raw; Serial.printf("raw %s\n", raw ? "on" : "off"); }
    if (!strcmp(line, "shot")) {
      static uint16_t row[W];
      Serial.printf("SHOT %d %d\n", W, H);
      for (int y = 0; y < H; y++) {
        M5.Display.readRect(0, y, W, 1, row);
        Serial.write((const uint8_t *)row, W * 2);
      }
      Serial.flush();
    }
  }
}

void setup() {
  M5.begin();
  Serial.begin(115200);
  M5.Display.setRotation(1);                        // portrait, as the other CoreS3 apps
  frame.setPsram(true);
  frame.createSprite(W, H);
  salt = esp_random() | 1;
  adverts = xQueueCreate(128, sizeof(Advert));
  NimBLEDevice::init("");
  NimBLEScan *scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&scanned, true);           // every advert, not just the first
  scan->setActiveScan(false);                       // passive: never asks anything back
  scan->setInterval(100);
  scan->setWindow(100);
  scan->start(0, false, true);
  draw(millis());
}

void loop() {
  M5.update();
  uint32_t now = millis();
  static Advert x;
  while (xQueueReceive(adverts, &x, 0)) hear(x, now);
  serial(now);
  static uint32_t last;
  bool touched = touch();
  if (touched || now - last >= 1000) {
    if (now - last >= 1000) forgetOld(now);
    last = touched ? last : now;
    draw(now);
  }
  delay(5);
}
