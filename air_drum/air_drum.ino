// ===== 超聲波空氣鼓：WiFi 版（AMB82-MINI）=====
// 板子插電後自動連 WiFi，網頁不需要 USB 就能使用：
//   http://<板子IP>/events  距離資料（Server-Sent Events，每行一筆，和 USB Serial 的格式相同）
//   http://<板子IP>/stream  鏡頭 MJPEG 串流（/ 也可以）
//   MQTT airdrum/<代號>/status（保留訊息）會附上板子 IP，網頁透過雲端自動找到板子
//   MQTT airdrum/<代號>/sensor  每 0.5 秒的感測摘要（給雲端儀表板）
// USB Serial 仍會輸出同樣的資料，沒有 WiFi 時可以改用 USB 連接
// 燒錄時 Camera Options 選 JXF37

#include <WiFi.h>
#include <PubSubClient.h>
#include "VideoStream.h"
#include "arduino_secrets.h"   // WiFi 帳密（不會上傳 GitHub），範本見 arduino_secrets.example.h

char ssid[] = SECRET_SSID;
char pass[] = SECRET_PASS;

// ---------- 超聲波（HC-SR04，VCC 接 3.3V）----------
const int TRIG_PIN = 2;   // HC-SR04 Trig → GPIO 2
const int ECHO_PIN = 1;   // HC-SR04 Echo → GPIO 1（3.3V 供電時 Echo 也是 3.3V，可直接接）
const unsigned long PING_INTERVAL_MS = 70;   // 兩次量測至少間隔 70ms，避免收到上一次的殘響

// ---------- 鏡頭 ----------
#define CHANNEL 0
VideoSetting config(1024, 576, CAM_FPS, VIDEO_JPEG, 1);   // 與官方 HTTPDisplayJPEGContinuous 範例相同
uint32_t img_addr = 0;
uint32_t img_len  = 0;
bool camOk = false;

// ---------- 網頁伺服器：同時服務「鏡頭串流」和「距離資料」兩條連線 ----------
WiFiServer server(80);
WiFiClient camCli, evCli;
bool camOn = false, evOn = false;

// ---------- MQTT ----------
const char MQTT_BROKER[] = "broker.emqx.io";
const int  MQTT_PORT = 1883;
WiFiClient mqttNet;
PubSubClient mqtt(mqttNet);
char topicBase[24];          // airdrum/XXXXXX（用 MAC 後 3 碼，避免和別組撞主題）
char ipStr[16] = "0.0.0.0";
unsigned long lastMqttTry = 0, lastMqttPub = 0;

// ---------- 狀態 ----------
float lastCm = -1;
unsigned long lastPing = 0, lastDiag = 0, lastInfo = 0;
int diagOk = 0, diagNoEcho = 0;   // 每 2 秒回報給網頁的診斷
int winOk = 0, winMiss = 0;       // 每 0.5 秒回報給 MQTT 的有效率
unsigned long lastWifiTry = 0;
int wifiReconnects = 0;           // WiFi 斷線後成功重連的次數（穩定度指標）
bool wifiOk = true;

// 一行訊息同時送到 USB Serial 和網頁（SSE）
void emit(const char *line) {
  Serial.println(line);
  if (!evOn) return;
  char buf[96];
  int n = snprintf(buf, sizeof(buf), "data: %s\n\n", line);
  if (evCli.write((const uint8_t *)buf, n) == 0) {   // 網頁已關閉
    evCli.stop();
    evOn = false;
  }
}

void updateIp() {
  IPAddress ip = WiFi.localIP();
  snprintf(ipStr, sizeof(ipStr), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
}

void emitInfo() {
  char line[64];
  snprintf(line, sizeof(line), "IP:%s", ipStr);            emit(line);
  snprintf(line, sizeof(line), "MQTT:%s", topicBase);      emit(line);
  snprintf(line, sizeof(line), "MQTT_OK:%d", mqtt.connected() ? 1 : 0); emit(line);
  emit(camOk ? "CAM:ok" : "CAM:fail");
}

float readCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);          // 觸發：10 µs 高電位脈衝
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  unsigned long d = pulseIn(ECHO_PIN, HIGH, 30000);   // Echo 高電位寬度（µs），最多等 30 ms
  if (d == 0) { diagNoEcho++; winMiss++; return -1; }
  diagOk++; winOk++;
  return d * 0.0343 / 2.0;               // 音速 343 m/s = 0.0343 cm/µs，來回所以除以 2
}

// 量距離並送出；傳送鏡頭畫面時也會在每 4KB 之間呼叫，讓距離資料不被影像卡住
void reportDistance() {
  if (millis() - lastPing < PING_INTERVAL_MS) return;
  lastPing = millis();
  lastCm = readCm();
  char line[48];
  snprintf(line, sizeof(line), "%.1f", lastCm);
  emit(line);

  if (millis() - lastDiag > 2000) {
    lastDiag = millis();
    snprintf(line, sizeof(line), "DIAG:%d,%d,0", diagOk, diagNoEcho);
    emit(line);
    diagOk = diagNoEcho = 0;
  }
  if (millis() - lastInfo > 3000) {
    lastInfo = millis();
    emitInfo();
  }
}

// 不會長時間卡住的 MQTT 處理：斷線時每 10 秒才重試一次
void mqttTick() {
  char topic[40];
  if (!mqtt.connected()) {
    if (millis() - lastMqttTry < 10000) return;
    lastMqttTry = millis();
    char cid[40];
    snprintf(cid, sizeof(cid), "%s-%lu", topicBase, millis());
    snprintf(topic, sizeof(topic), "%s/status", topicBase);
    // 遺囑訊息：板子斷線時 Broker 會自動發布 offline
    if (mqtt.connect(cid, topic, 0, true, "{\"online\":false}")) {
      char msg[64];
      snprintf(msg, sizeof(msg), "{\"online\":true,\"ip\":\"%s\"}", ipStr);   // 網頁靠這個 IP 自動連線
      mqtt.publish(topic, msg, true);
    }
    return;
  }
  mqtt.loop();
  if (millis() - lastMqttPub < 500) return;
  lastMqttPub = millis();

  char msg[160];
  snprintf(topic, sizeof(topic), "%s/sensor", topicBase);
  snprintf(msg, sizeof(msg),
           "{\"cm\":%.1f,\"valid\":%d,\"total\":%d,\"rssi\":%ld,\"up\":%lu,\"cam\":%d,\"wifiRe\":%d,\"web\":%d}",
           lastCm, winOk, winOk + winMiss, (long)WiFi.RSSI(), millis() / 1000, camOk ? 1 : 0, wifiReconnects, evOn ? 1 : 0);
  winOk = winMiss = 0;
  mqtt.publish(topic, msg);
}

void dropClients() {
  if (camOn) { camCli.stop(); camOn = false; }
  if (evOn)  { evCli.stop();  evOn = false; }
}

// WiFi 斷線自動重連：每 10 秒試一次；連回來後重開網頁伺服器（IP 可能會變），MQTT 由 mqttTick 自己重連
void wifiTick() {
  if (WiFi.status() == WL_CONNECTED) {
    if (!wifiOk) {
      wifiOk = true;
      wifiReconnects++;
      updateIp();
      dropClients();
      server.stop();
      server.setNonBlockingMode();
      server.begin();
      mqtt.disconnect();   // 重新連線時會發布新的 IP
      char line[40];
      snprintf(line, sizeof(line), "WIFI:reconnected,%d", wifiReconnects);
      emit(line);
      emitInfo();
    }
    return;
  }
  if (wifiOk) { wifiOk = false; dropClients(); Serial.println("WIFI:lost"); }
  if (millis() - lastWifiTry < 10000) return;
  lastWifiTry = millis();
  Serial.println("WIFI:connecting");
  WiFi.begin(ssid, pass);   // 會卡住幾秒，所以限制 10 秒才試一次
}

// 讀 HTTP 請求的第一行，取出路徑（例如 /events），並讀完其餘標頭
void readRequestPath(WiFiClient &c, char *path, int size) {
  char first[64];
  int n = 0, lineNo = 0;
  bool lineEmpty = true;
  path[0] = 0;
  unsigned long t0 = millis();
  while (c.connected() && millis() - t0 < 1500) {
    if (!c.available()) { delay(1); continue; }
    char ch = c.read();
    if (ch == '\r') continue;
    if (ch == '\n') {
      if (lineNo == 0) { first[n] = 0; }
      else if (lineEmpty) break;        // 空行：標頭結束
      lineNo++;
      lineEmpty = true;
      continue;
    }
    lineEmpty = false;
    if (lineNo == 0 && n < (int)sizeof(first) - 1) first[n++] = ch;
  }
  if (lineNo == 0) first[n] = 0;
  // "GET /events HTTP/1.1" → "/events"
  char *sp = strchr(first, ' ');
  if (!sp) return;
  sp++;
  int i = 0;
  while (sp[i] && sp[i] != ' ' && sp[i] != '?' && i < size - 1) { path[i] = sp[i]; i++; }
  path[i] = 0;
}

// 接受新的瀏覽器連線。注意：AMB82 的 WiFiClient 在阻塞模式下解構時會關閉連線，
// 所以要保留的連線先切成非阻塞模式再複製到全域變數
void acceptClients() {
  // SDK 在沒有新連線時會印一行 "Accept connection failed"，每圈都問會洗版 Serial，所以 250ms 才問一次
  static unsigned long lastAccept = 0;
  if (millis() - lastAccept < 250) return;
  lastAccept = millis();
  WiFiClient c = server.available();
  if (!c.connected()) { c.setNonBlockingMode(); return; }

  char path[32];
  readRequestPath(c, path, sizeof(path));

  if (strcmp(path, "/events") == 0) {
    c.print("HTTP/1.1 200 OK\r\n"
            "Content-Type: text/event-stream\r\n"
            "Cache-Control: no-cache\r\n"
            "Access-Control-Allow-Origin: *\r\n\r\n"
            "retry: 1000\n\n");
    if (evOn) evCli.stop();            // 只保留最新的網頁
    c.setNonBlockingMode();
    evCli = c;
    evOn = true;
    emitInfo();
  } else if (strcmp(path, "/") == 0 || strcmp(path, "/stream") == 0) {
    c.print("HTTP/1.1 200 OK\r\n"
            "Content-Type: multipart/x-mixed-replace; boundary=frame\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "Cache-Control: no-cache\r\n\r\n");
    if (camOn) camCli.stop();
    c.setNonBlockingMode();
    camCli = c;
    camOn = true;
  } else {
    c.print("HTTP/1.1 404 Not Found\r\nAccess-Control-Allow-Origin: *\r\nContent-Length: 0\r\n\r\n");
    c.stop();
  }
}

bool sendAll(WiFiClient &c, uint8_t *p, uint32_t n) {
  while (n > 0) {
    uint32_t chunk = n > 4096 ? 4096 : n;
    int w = c.write(p, chunk);
    if (w <= 0) return false;
    p += w;
    n -= w;
    reportDistance();   // 影像很大，分段之間照常量距離
  }
  return true;
}

// 送一張鏡頭畫面給正在看串流的網頁
void sendFrame() {
  if (!camOn) return;
  Camera.getImage(CHANNEL, &img_addr, &img_len);
  char head[96];
  snprintf(head, sizeof(head), "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %lu\r\n\r\n", (unsigned long)img_len);
  bool ok = camCli.write((const uint8_t *)head, strlen(head)) > 0
            && sendAll(camCli, (uint8_t *)img_addr, img_len)
            && camCli.write((const uint8_t *)"\r\n", 2) > 0;
  if (!ok) { camCli.stop(); camOn = false; }
}

void setup() {
  Serial.begin(115200);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_PIN, LOW);

  // 最多試 3 次；連不上也照常開始量距離（USB 備援仍可用），之後由 wifiTick 每 10 秒重試
  for (int i = 0; i < 3 && WiFi.status() != WL_CONNECTED; i++) {
    Serial.println("WIFI:connecting");
    WiFi.begin(ssid, pass);
  }
  wifiOk = WiFi.status() == WL_CONNECTED;
  if (wifiOk) updateIp();
  else {
    Serial.println("WIFI:fail (check SSID / 2.4GHz / hotspot on) - retry every 10s");
    lastWifiTry = millis();
    wifiReconnects = -1;   // 第一次連上不算「重連」
  }

  // 用 MAC 後 3 碼當主題代號
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(topicBase, sizeof(topicBase), "airdrum/%02X%02X%02X", mac[3], mac[4], mac[5]);

  Camera.configVideoChannel(CHANNEL, config);
  Camera.videoInit();
  Camera.channelBegin(CHANNEL);
  delay(500);

  // 試拍一張，確認鏡頭正常
  Camera.getImage(CHANNEL, &img_addr, &img_len);
  camOk = img_len > 0;

  // 預設是阻塞模式：沒人連線時 server.available() 會一直卡住，超聲波就不會量
  // 一定要在 begin() 之前設定
  server.setNonBlockingMode();
  server.begin();

  mqttNet.setNonBlockingMode();   // 與官方 MQTT_Basic 範例相同
  mqtt.setServer(MQTT_BROKER, MQTT_PORT);

  emitInfo();
}

void loop() {
  wifiTick();
  if (wifiOk) {
    acceptClients();
    mqttTick();
    sendFrame();
  }
  reportDistance();
  if (!camOn) delay(5);
}
