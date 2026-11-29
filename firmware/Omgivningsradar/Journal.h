#pragma once
#include <LittleFS.h>
#include <esp_timer.h>
#include <atomic>

namespace Journal {
struct Event {
  int64_t uptime;
  uint8_t mac[6];
  int rssi;
  const char *type;
};
static QueueHandle_t queue;
static std::atomic<uint32_t> lost{0};
static int64_t epochOffset;
static uint32_t session;
static bool mounted;
static bool writable;
static File logFile;
constexpr size_t limit = 512 * 1024;
constexpr char path[] = "/observations.jsonl";

void observe(const uint8_t *mac, int rssi, const char *type) {
  Event e{esp_timer_get_time()/1000, {}, rssi, type};
  memcpy(e.mac, mac, 6);
  if (!queue || xQueueSend(queue, &e, 0) != pdTRUE) ++lost;
}

void drain() {
  if (!epochOffset || !queue) return;
  Event e;
  static uint32_t lastFlush;
  static bool dirty;
  for (int i=0; i<64 && xQueueReceive(queue, &e, 0)==pdTRUE; ++i) {
    char row[170];
    int n = snprintf(row, sizeof(row),
      "{\"t\":%lld,\"session\":\"%08lx\",\"mac\":\"%02X:%02X:%02X:%02X:%02X:%02X\",\"rssi\":%d,\"type\":\"%s\"}\n",
      (long long)(epochOffset + e.uptime), (unsigned long)session,
      e.mac[0],e.mac[1],e.mac[2],e.mac[3],e.mac[4],e.mac[5],e.rssi,e.type);
    if (!writable || n<=0 || size_t(n)>=sizeof(row) || logFile.size()+n>limit ||
        logFile.write((const uint8_t*)row,n)!=size_t(n)) {
      writable = false;
      ++lost;
    } else dirty = true;
  }
  if (dirty && millis()-lastFlush >= 1000) {
    logFile.flush();
    lastFlush = millis();
    dirty = false;
  }
}

void begin(WebServer &server) {
  session = esp_random();
  queue = xQueueCreate(96, sizeof(Event));
  mounted = LittleFS.begin(false);
  if (mounted) {
    logFile = LittleFS.open(path, FILE_APPEND);
    writable = bool(logFile);
    // Separate an interrupted last record from the next boot's first record.
    if (writable && logFile.size() && logFile.size()<limit) logFile.println();
  }
  server.on("/api/clock", HTTP_POST, [&server]() {
    String value = server.arg("plain");
    if (!server.hasHeader("X-Radar-Clock") || value.length()!=13 ||
        strspn(value.c_str(),"0123456789")!=13 || value[0]<'1') {
      server.send(400); return;
    }
    if (!epochOffset) epochOffset = strtoll(value.c_str(), nullptr, 10) - esp_timer_get_time()/1000;
    server.send(200,"text/plain","OK");
  });
  static const char *headers[]={"X-Radar-Clock"};
  server.collectHeaders(headers,1);
  server.on("/api/traces", HTTP_GET, [&server]() {
    if (!mounted || !queue) {server.send(503); return;}
    drain();
    if (logFile) logFile.flush();
    File f = LittleFS.open(path, FILE_READ);
    if (!f) {server.send(503); return;}
    const size_t window = 48 * 1024;
    if (f.size() > window) {
      f.seek(f.size() - window);
      while (f.available() && f.read() != '\n') {}
    }
    server.sendHeader("X-Lost", String(lost.load()));
    server.sendHeader("X-Recording", writable ? "on" : "stopped");
    server.sendHeader("Cache-Control","no-store");
    server.setContentLength(f.size() - f.position());
    server.send(200,"application/x-ndjson","");
    uint8_t buf[512];
    auto client = server.client();
    while (f.available() && client.connected()) {
      const size_t count = f.read(buf,sizeof(buf));
      if (!count || client.write(buf,count) != count) break;
    }
  });
  server.on("/api/observations", HTTP_GET, [&server]() {
    if (!mounted || !queue) {server.send(503);return;}
    drain();
    if (logFile) logFile.flush();
    File f=LittleFS.open(path, FILE_READ);
    if (!f) {server.send(503);return;}
    server.sendHeader("X-Lost", String(lost.load()));
    server.sendHeader("X-Recording", writable ? "on" : "stopped");
    server.sendHeader("Cache-Control","no-store");
    server.streamFile(f,"application/x-ndjson");
  });
}
}
