/*
╔════════════════════════════════════════════════════════════════════════════╗
║     🔐 ESP32-S3 OMGIVNINGSRADAR + CLIENT COUNTER                          ║
║                                                                            ║
║  NEW: Counts clients per WiFi network & detects open networks             ║
╚════════════════════════════════════════════════════════════════════════════╝
*/

#include <esp_wifi.h>
#include <esp_event.h>
#include <WiFi.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <NimBLEDevice.h>
#include "Journal.h"
#include <SD.h>
#include <SPI.h>
#include <map>
#include <vector>

using namespace std;

// ============ CONFIGURATIONS ============
#define AP_SSID "Omgivningsradar"
#include "secrets.h"
#define MAX_NETWORKS 100
#define MAX_CLIENTS_PER_NETWORK 50
#define MAX_BLE_DEVICES 80

// ============ DATA STRUCTURES ============

struct ClientInfo {
  uint8_t mac[6];
  int rssi;
  unsigned long first_seen;
  unsigned long last_seen;
  int signal_changes;
};

struct NetworkInfo {
  uint8_t bssid[6];
  char ssid[33];
  int channel;
  int rssi;
  uint8_t auth_type;      // 0=open, 1=WEP, 2=WPA, 3=WPA2, 4=WPA3
  bool is_open;           // auth_type == 0
  unsigned long first_seen;
  unsigned long last_seen;
  int beacon_count;

  // Clients associated with this network
  ClientInfo clients[MAX_CLIENTS_PER_NETWORK];
  int client_count;
};

struct SeenBLE {
  uint8_t mac[6];
  char name[50];
  int rssi;
  unsigned long last_seen;
  bool is_apple;
  bool is_tesla;
};

NetworkInfo networks[MAX_NETWORKS];
SeenBLE ble_devices[MAX_BLE_DEVICES];
int network_count = 0;
int ble_device_count = 0;

WebServer server(80);
unsigned long last_channel_switch = 0;
unsigned long last_ble_scan = 0;
int current_channel = 1;

// ============ HELPER FUNCTIONS ============

bool mac_equals(uint8_t *mac1, uint8_t *mac2) {
  for (int i = 0; i < 6; i++) {
    if (mac1[i] != mac2[i]) return false;
  }
  return true;
}

int find_network_by_bssid(uint8_t *bssid) {
  for (int i = 0; i < network_count; i++) {
    if (mac_equals(networks[i].bssid, bssid)) {
      return i;
    }
  }
  return -1;
}

void add_or_update_client(int network_idx, uint8_t *client_mac, int rssi) {
  if (network_idx < 0 || network_idx >= network_count) return;

  NetworkInfo *net = &networks[network_idx];

  // Check if client already exists
  for (int i = 0; i < net->client_count; i++) {
    if (mac_equals(net->clients[i].mac, client_mac)) {
      net->clients[i].rssi = rssi;
      net->clients[i].last_seen = millis();
      net->clients[i].signal_changes++;
      return;
    }
  }

  // Add new client
  if (net->client_count < MAX_CLIENTS_PER_NETWORK) {
    memcpy(net->clients[net->client_count].mac, client_mac, 6);
    net->clients[net->client_count].rssi = rssi;
    net->clients[net->client_count].first_seen = millis();
    net->clients[net->client_count].last_seen = millis();
    net->clients[net->client_count].signal_changes = 0;
    net->client_count++;

    Serial.printf("📱 New client on %s: %02X:%02X:%02X:%02X:%02X:%02X (RSSI: %d)\n",
                  net->ssid, client_mac[0], client_mac[1], client_mac[2],
                  client_mac[3], client_mac[4], client_mac[5], rssi);
  }
}

void update_or_add_network(uint8_t *bssid, char *ssid, int channel, int rssi, uint8_t auth) {
  int net_idx = find_network_by_bssid(bssid);

  if (net_idx >= 0) {
    // Update existing network
    networks[net_idx].rssi = rssi;
    networks[net_idx].last_seen = millis();
    networks[net_idx].beacon_count++;
  } else {
    // Add new network
    if (network_count < MAX_NETWORKS) {
      memcpy(networks[network_count].bssid, bssid, 6);
      strncpy(networks[network_count].ssid, ssid, 32);
      networks[network_count].channel = channel;
      networks[network_count].rssi = rssi;
      networks[network_count].auth_type = auth;
      networks[network_count].is_open = (auth == 0);
      networks[network_count].first_seen = millis();
      networks[network_count].last_seen = millis();
      networks[network_count].beacon_count = 1;
      networks[network_count].client_count = 0;

      if (networks[network_count].is_open) {
        Serial.printf("🔓 OPEN NETWORK DETECTED: %s (CH %d, RSSI %d)\n", ssid, channel, rssi);
      }

      network_count++;
    }
  }
}

// ============ PACKET SNIFFER ============

void wifi_sniffer_packet_handler(void *buff, wifi_promiscuous_pkt_type_t type) {
  wifi_promiscuous_pkt_t *pkt = (wifi_promiscuous_pkt_t *)buff;
  wifi_pkt_rx_ctrl_t ctrl = pkt->rx_ctrl;
  uint8_t *frame = pkt->payload;

  if (type != WIFI_PKT_MGMT && type != WIFI_PKT_DATA) return;
  if (ctrl.sig_len < 24) return;

  uint8_t frame_type = (frame[0] & 0x0C) >> 2;
  uint8_t frame_subtype = (frame[0] & 0xF0) >> 4;

  if (frame_type == 2) Journal::observe(frame+10, ctrl.rssi, "data");
  if (frame_type == 0) {
    switch (frame_subtype) {
      case 8: Journal::observe(frame+10, ctrl.rssi, "beacon"); break;
      case 4: Journal::observe(frame+10, ctrl.rssi, "probe"); break;
      case 0: case 2: Journal::observe(frame+10, ctrl.rssi, "assoc_req"); break;
      case 1: case 3:
        if (ctrl.sig_len >= 34 && frame[26]==0 && frame[27]==0)
          Journal::observe(frame+4, ctrl.rssi, "assoc_ok");
        break;
    }
  }

  // ============ BEACON FRAMES (Type 0, Subtype 8) ============
  if (frame_type == 0 && frame_subtype == 8) {
    uint8_t *bssid = &frame[16];  // BSSID i beacon
    char ssid[33] = {0};
    uint8_t auth_type = 0;

    // Parse Information Elements (IE)
    int ie_offset = 36;  // Start of IE in beacon frame
    while (ie_offset < ctrl.sig_len - 2) {
      uint8_t ie_type = frame[ie_offset];
      uint8_t ie_len = frame[ie_offset + 1];
      if (ie_offset + 2 + ie_len > ctrl.sig_len - 4) break;

      // IE Type 0 = SSID
      if (ie_type == 0) {
        if (ie_len > 0 && ie_len <= 32) {
          memcpy(ssid, &frame[ie_offset + 2], ie_len);
          ssid[ie_len] = '\0';
        }
      }

      // IE Type 48 = RSN Information (WPA2/WPA3)
      if (ie_type == 48) {
        auth_type = 3;  // WPA2/WPA3
      }

      // IE Type 221 = Vendor Specific (WPA)
      if (ie_type == 221) {
        if (ie_len >= 4) {
          if (frame[ie_offset + 2] == 0x00 && frame[ie_offset + 3] == 0x50 && frame[ie_offset + 4] == 0xF2) {
            auth_type = 2;  // WPA
          }
        }
      }

      ie_offset += 2 + ie_len;
    }

    // If no auth IE found, it's an open network
    if (auth_type == 0) {
      auth_type = 0;  // Open (no security)
    }

    update_or_add_network(bssid, ssid, ctrl.channel, ctrl.rssi, auth_type);
  }

  // ============ ASSOCIATION REQUEST/RESPONSE (Type 0, Subtype 0/1) ============
  // Association Request: Client → AP
  if (frame_type == 0 && frame_subtype == 0) {
    uint8_t *client_mac = &frame[10];
    uint8_t *ap_bssid = &frame[16];
    int net_idx = find_network_by_bssid(ap_bssid);
    add_or_update_client(net_idx, client_mac, ctrl.rssi);
  }

  // Association Response: AP → Client
  if (frame_type == 0 && frame_subtype == 1) {
    uint8_t *ap_bssid = &frame[16];
    uint8_t *client_mac = &frame[10];
    int net_idx = find_network_by_bssid(ap_bssid);
    add_or_update_client(net_idx, client_mac, ctrl.rssi);
  }

  // ============ REASSOCIATION (Type 0, Subtype 2/3) ============
  if (frame_type == 0 && frame_subtype == 2) {
    uint8_t *client_mac = &frame[10];
    uint8_t *ap_bssid = &frame[16];
    int net_idx = find_network_by_bssid(ap_bssid);
    add_or_update_client(net_idx, client_mac, ctrl.rssi);
  }

  // ============ PROBE RESPONSE (Type 0, Subtype 5) ============
  if (frame_type == 0 && frame_subtype == 5) {
    uint8_t *bssid = &frame[16];
    char ssid[33] = {0};

    int ie_offset = 36;
    while (ie_offset < ctrl.sig_len - 2) {
      uint8_t ie_type = frame[ie_offset];
      uint8_t ie_len = frame[ie_offset + 1];
      if (ie_offset + 2 + ie_len > ctrl.sig_len - 4) break;

      if (ie_type == 0) {
        if (ie_len > 0 && ie_len <= 32) {
          memcpy(ssid, &frame[ie_offset + 2], ie_len);
          ssid[ie_len] = '\0';
        }
      }

      ie_offset += 2 + ie_len;
    }

    update_or_add_network(bssid, ssid, ctrl.channel, ctrl.rssi, 0);
  }

  // ============ DATA FRAMES - Extract client MAC ============
  if (frame_type == 2) {
    uint8_t to_ds = frame[1] & 0x01;
    uint8_t from_ds = frame[1] & 0x02;
    uint8_t client_mac[6];
    uint8_t ap_bssid[6];

    if (!to_ds && !from_ds) {
      // Ad-hoc
      return;
    } else if (to_ds && !from_ds) {
      // Client → AP
      memcpy(client_mac, frame + 10, 6);
      memcpy(ap_bssid, frame + 16, 6);
      int net_idx = find_network_by_bssid(ap_bssid);
      add_or_update_client(net_idx, client_mac, ctrl.rssi);
    } else if (!to_ds && from_ds) {
      // AP → Client
      memcpy(ap_bssid, frame + 10, 6);
      memcpy(client_mac, frame + 16, 6);
      int net_idx = find_network_by_bssid(ap_bssid);
      add_or_update_client(net_idx, client_mac, ctrl.rssi);
    }
  }
}

// ============ BLE SCANNER ============

class MyAdvertisedDeviceCallbacks : public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice *advertisedDevice) {
    NimBLEAddress addr = advertisedDevice->getAddress();
    uint8_t mac[6];
    for (int i=0;i<6;++i) mac[i]=addr.getNative()[5-i];

    int rssi = advertisedDevice->getRSSI();
    std::string name = advertisedDevice->getName();

    const char *kind = "ble";
    const std::string rid = advertisedDevice->getServiceData(NimBLEUUID((uint16_t)0xfffa));
    if (rid.size() >= 27 && (uint8_t)rid[0] == 0x0d) kind = "drone_hint";
    else if (name == "AXJANUSBWCDEVICE") kind = "camera_hint";
    Journal::observe(mac, rssi, kind);

    bool is_apple = false, is_tesla = false;

    if (advertisedDevice->haveManufacturerData()) {
      std::string mfg = advertisedDevice->getManufacturerData();
      if (mfg.length() >= 2) {
        uint16_t mfg_id = (mfg[1] << 8) | mfg[0];
        if (mfg_id == 0x004C) is_apple = true;
        if (mfg_id == 0x0228) is_tesla = true;
      }
    }

    for (int i = 0; i < ble_device_count; i++) {
      if (mac_equals(ble_devices[i].mac, mac)) {
        ble_devices[i].rssi = rssi;
        ble_devices[i].last_seen = millis();
        return;
      }
    }

    if (ble_device_count < MAX_BLE_DEVICES) {
      memcpy(ble_devices[ble_device_count].mac, mac, 6);
      ble_devices[ble_device_count].rssi = rssi;
      ble_devices[ble_device_count].last_seen = millis();
      ble_devices[ble_device_count].is_apple = is_apple;
      ble_devices[ble_device_count].is_tesla = is_tesla;
      strncpy(ble_devices[ble_device_count].name, name.c_str(), 49);
      ble_device_count++;
    }
  }
};

// ============ WEB SERVER - Dashboard ============

void handleRoot() {
  esp_wifi_set_promiscuous(false);

  String html = "<!DOCTYPE html><html><head>";
  html += "<meta name='viewport' content='width=device-width, initial-scale=1'>";
  html += "<meta charset='UTF-8'>";
  html += "<title>Omgivningsradar - Networks & Clients</title>";
  html += "<style>";
  html += "body { font-family: -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif; background: #0f172a; color: #f8fafc; margin: 0; padding: 15px; }";
  html += "h1 { color: #38bdf8; margin: 0 0 10px; }";
  html += ".stats { background: #1e293b; padding: 10px 15px; border-radius: 8px; margin-bottom: 15px; display: grid; grid-template-columns: repeat(auto-fit, minmax(120px, 1fr)); gap: 10px; }";
  html += ".stat-box { text-align: center; }";
  html += ".stat-box strong { color: #38bdf8; font-size: 1.3rem; display: block; }";
  html += ".stat-box small { color: #64748b; }";
  html += ".network-card { background: #1e293b; padding: 15px; border-radius: 8px; margin-bottom: 15px; border-left: 4px solid #0284c7; }";
  html += ".network-card.open { border-left-color: #f59e0b; background: #7c2d12; }";
  html += ".network-ssid { color: #38bdf8; font-weight: bold; font-size: 1.1rem; margin-bottom: 8px; }";
  html += ".network-ssid.open { color: #fbbf24; }";
  html += ".network-info { display: grid; grid-template-columns: repeat(auto-fit, minmax(120px, 1fr)); gap: 10px; margin-bottom: 10px; font-size: 0.9rem; }";
  html += ".info-item { color: #cbd5e1; }";
  html += ".info-label { color: #64748b; font-size: 0.8rem; }";
  html += ".clients-header { color: #a1a5b1; font-size: 0.9rem; margin-top: 10px; margin-bottom: 5px; font-weight: bold; }";
  html += ".client-item { background: #0f172a; padding: 8px; border-radius: 4px; margin-bottom: 5px; font-family: monospace; font-size: 0.85rem; color: #e2e8f0; }";
  html += ".client-item span { display: inline-block; margin-right: 15px; }";
  html += ".open-badge { background: #f59e0b; color: #000; padding: 2px 6px; border-radius: 3px; font-size: 0.7rem; font-weight: bold; margin-left: 5px; }";
  html += "</style></head><body>";

  html += "<h1>📡 Omgivningsradar - Networks & Clients</h1>";

  // Stats
  int open_networks = 0;
  int total_clients = 0;
  for (int i = 0; i < network_count; i++) {
    if (networks[i].is_open) open_networks++;
    total_clients += networks[i].client_count;
  }

  html += "<div class='stats'>";
  html += "<div class='stat-box'><strong>" + String(network_count) + "</strong><small>Networks</small></div>";
  html += "<div class='stat-box'><strong style='color:#f59e0b'>" + String(open_networks) + "</strong><small>Open</small></div>";
  html += "<div class='stat-box'><strong>" + String(total_clients) + "</strong><small>Clients</small></div>";
  html += "<div class='stat-box'><strong>" + String(ble_device_count) + "</strong><small>BLE</small></div>";
  html += "</div>";

  // Networks (sorted by signal strength)
  for (int i = network_count - 1; i >= 0; i--) {
    NetworkInfo *net = &networks[i];

    String card_class = net->is_open ? "network-card open" : "network-card";
    String ssid_class = net->is_open ? "network-ssid open" : "network-ssid";

    html += "<div class='" + card_class + "'>";

    html += "<div class='" + ssid_class + "'>";
    if (strlen(net->ssid) > 0) {
      html += String(net->ssid);
    } else {
      html += "(Hidden Network)";
    }

    if (net->is_open) {
      html += "<span class='open-badge'>🔓 OPEN</span>";
    }
    html += "</div>";

    html += "<div class='network-info'>";
    html += "<div class='info-item'><div class='info-label'>BSSID</div>";
    char bssid_str[18];
    sprintf(bssid_str, "%02X:%02X:%02X:%02X:%02X:%02X",
            net->bssid[0], net->bssid[1], net->bssid[2],
            net->bssid[3], net->bssid[4], net->bssid[5]);
    html += String(bssid_str) + "</div>";

    html += "<div class='info-item'><div class='info-label'>Signal</div>" + String(net->rssi) + " dBm</div>";
    html += "<div class='info-item'><div class='info-label'>Channel</div>" + String(net->channel) + "</div>";

    const char *auth_names[] = {"🔓 Open", "WEP", "WPA", "WPA2", "WPA3"};
    html += "<div class='info-item'><div class='info-label'>Security</div>" + String(auth_names[min(4, net->auth_type)]) + "</div>";
    html += "</div>";

    // Clients
    if (net->client_count > 0) {
      html += "<div class='clients-header'>📱 " + String(net->client_count) + " Connected Clients</div>";

      for (int j = 0; j < net->client_count; j++) {
        ClientInfo *client = &net->clients[j];
        char client_mac[18];
        sprintf(client_mac, "%02X:%02X:%02X:%02X:%02X:%02X",
                client->mac[0], client->mac[1], client->mac[2],
                client->mac[3], client->mac[4], client->mac[5]);

        unsigned long uptime = (millis() - client->first_seen) / 1000;

        html += "<div class='client-item'>";
        html += "<span>" + String(client_mac) + "</span>";
        html += "<span>📶 " + String(client->rssi) + " dBm</span>";
        html += "<span>⏱️ " + String(uptime) + "s</span>";
        html += "</div>";
      }
    } else {
      html += "<div class='clients-header' style='color: #64748b;'>No visible clients</div>";
    }

    html += "</div>";
  }

  html += "<script>setInterval(() => location.reload(), 5000);</script>";
  html += "</body></html>";

  server.send(200, "text/html", html);
  esp_wifi_set_promiscuous(true);
}

// JSON API
void handleAPINetworks() {
  DynamicJsonDocument doc(16384);
  JsonArray networks_array = doc.createNestedArray("networks");

  for (int i = 0; i < network_count; i++) {
    JsonObject net = networks_array.createNestedObject();
    char bssid_str[18];
    sprintf(bssid_str, "%02X:%02X:%02X:%02X:%02X:%02X",
            networks[i].bssid[0], networks[i].bssid[1], networks[i].bssid[2],
            networks[i].bssid[3], networks[i].bssid[4], networks[i].bssid[5]);

    net["bssid"] = bssid_str;
    net["ssid"] = networks[i].ssid;
    net["channel"] = networks[i].channel;
    net["rssi"] = networks[i].rssi;
    net["auth"] = networks[i].auth_type;
    net["is_open"] = networks[i].is_open;
    net["clients"] = networks[i].client_count;

    JsonArray clients = net.createNestedArray("client_list");
    for (int j = 0; j < networks[i].client_count; j++) {
      JsonObject client = clients.createNestedObject();
      char client_mac[18];
      sprintf(client_mac, "%02X:%02X:%02X:%02X:%02X:%02X",
              networks[i].clients[j].mac[0], networks[i].clients[j].mac[1],
              networks[i].clients[j].mac[2], networks[i].clients[j].mac[3],
              networks[i].clients[j].mac[4], networks[i].clients[j].mac[5]);

      client["mac"] = client_mac;
      client["rssi"] = networks[i].clients[j].rssi;
      client["uptime_seconds"] = (millis() - networks[i].clients[j].first_seen) / 1000;
    }
  }

  String json;
  serializeJson(doc, json);
  server.send(200, "application/json", json);
}

// ============ SETUP ============
void setup() {
  Serial.begin(115200);
  delay(1000);

  Serial.println("\n\n╔════════════════════════════════════════════════════════════╗");
  Serial.println("║  🔐 ESP32-S3 OMGIVNINGSRADAR - Network & Client Scanner  ║");
  Serial.println("╚════════════════════════════════════════════════════════════╝\n");

  // WiFi AP
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_SSID, AP_PASS);
  Serial.println("✅ WiFi AP: " + String(AP_SSID));

  // Web Server
  Journal::begin(server);
  server.on("/legacy", handleRoot);
  server.on("/", []() {
    File page = LittleFS.open("/index.html", FILE_READ);
    if (!page) { server.send(503,"text/plain","Ladda upp data/index.html till LittleFS."); return; }
    server.streamFile(page,"text/html; charset=utf-8");
  });
  server.on("/api/networks", handleAPINetworks);
  server.begin();
  Serial.println("✅ Web Server: http://192.168.4.1");

  // WiFi Sniffer
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_promiscuous_rx_cb(&wifi_sniffer_packet_handler);
  Serial.println("✅ WiFi Sniffer (Networks + Clients)");

  // BLE Scanner
  NimBLEDevice::init("");
  NimBLEScan *pScan = NimBLEDevice::getScan();
  pScan->setAdvertisedDeviceCallbacks(new MyAdvertisedDeviceCallbacks(), true);
  pScan->setMaxResults(0);
  pScan->setActiveScan(false);
  pScan->setInterval(100);
  pScan->setWindow(99);
  Serial.println("✅ BLE Scanner");

  Serial.println("\n📡 SCANNING - Open http://192.168.4.1 on your phone\n");
  Serial.println("Features:");
  Serial.println("  ✅ Detects ALL WiFi networks");
  Serial.println("  ✅ Counts connected clients per network");
  Serial.println("  ✅ Shows client MAC addresses & signal");
  Serial.println("  ✅ Marks open networks 🔓");
  Serial.println("  ✅ Displays auth type (WPA2, WPA3, Open)");
  Serial.println("  ✅ JSON API /api/networks\n");
}

// ============ LOOP ============
void loop() {
  Journal::drain();
  server.handleClient();

  // WiFi channel hopping
  if (WiFi.softAPgetStationNum() == 0 && millis() - last_channel_switch > 300) {
    current_channel++;
    if (current_channel > 13) current_channel = 1;

    esp_wifi_set_promiscuous(false);
    esp_wifi_set_channel(current_channel, WIFI_SECOND_CHAN_NONE);
    esp_wifi_set_promiscuous(true);

    last_channel_switch = millis();
  }

  // BLE Scanning
  if (millis() - last_ble_scan > 10000) {
    NimBLEScan *pScan = NimBLEDevice::getScan();
    pScan->start(3, nullptr, false);
    last_ble_scan = millis();
  }

  delay(10);
}
