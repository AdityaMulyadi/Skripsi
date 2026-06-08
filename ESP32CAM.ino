#include "esp_camera.h"
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiClientSecure.h>

const char* ssid = "Samsung";
const char* password = "12345678";

String BOT_TOKEN = "8259776918:AAEtexmLW4lA5sCLhQ7GBt9KTW7eP6Mxm7I";
String CHAT_ID  = "5565541803";

WebServer server(80);
WiFiClientSecure client;

// DATA SENSOR
// ======================
float mq2_1, mq2_2, mq2_3;
int flame1, flame2, flame3;
String status;
String pesanBahaya;

// ======================
// COOLDOWN
// ======================
unsigned long lastCapture = 0;
const unsigned long COOLDOWN = 4000;

unsigned long lastLineLostSend = 0;
const unsigned long LINELOST_COOLDOWN = 4000; 

unsigned long lastWiFiCheck = 0;
const unsigned long WIFI_CHECK_INTERVAL = 4000;

// ======================
// CAMERA PIN (AI THINKER)
// ======================
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

void handleWiFiReconnect() {
  if (millis() - lastWiFiCheck < WIFI_CHECK_INTERVAL) return;
  lastWiFiCheck = millis();

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("⚠️ WiFi terputus, reconnect...");
    WiFi.disconnect();
    WiFi.begin(ssid, password);
  }
}

// =======================================================
// KIRIM PESAN ke TELEGRAM
// =======================================================
void sendMessageTelegram(String message) {
  client.setInsecure();

  if (!client.connect("api.telegram.org", 443)) {
    Serial.println("❌ Gagal konek Telegram (message)");
    return;
  }

  String body = "chat_id=" + CHAT_ID + "&text=" + message;

  client.println("POST /bot" + BOT_TOKEN + "/sendMessage HTTP/1.1");
  client.println("Host: api.telegram.org");
  client.println("Connection: close");
  client.println("Content-Type: application/x-www-form-urlencoded");
  client.println("Content-Length: " + String(body.length()));
  client.println();
  client.print(body);

  while (client.connected()) {
    while (client.available()) {
      Serial.write(client.read());
    }
  }

  client.stop();
  Serial.println("\n✅ Pesan Telegram terkirim");
}

// =======================================================
// KIRIM FOTO TELEGRAM 
// =======================================================
void sendPhotoTelegram() {
  Serial.println("📸 Mengambil foto...");

  camera_fb_t * fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("❌ Kamera gagal");
    return;
  }

  client.setInsecure();
  if (!client.connect("api.telegram.org", 443)) {
    Serial.println("❌ Gagal konek Telegram (photo)");
    esp_camera_fb_return(fb);
    return;
  }

  String boundary = "----ESP32CAMBoundary";

  String head =
    "--" + boundary + "\r\n"
    "Content-Disposition: form-data; name=\"chat_id\"\r\n\r\n" +
    CHAT_ID + "\r\n"
    "--" + boundary + "\r\n"
    "Content-Disposition: form-data; name=\"photo\"; filename=\"fire.jpg\"\r\n"
    "Content-Type: image/jpeg\r\n\r\n";

  String tail = "\r\n--" + boundary + "--\r\n";

  client.println("POST /bot" + BOT_TOKEN + "/sendPhoto HTTP/1.1");
  client.println("Host: api.telegram.org");
  client.println("Connection: close");
  client.println("Content-Type: multipart/form-data; boundary=" + boundary);
  client.println("Content-Length: " + String(head.length() + fb->len + tail.length()));
  client.println();
  client.print(head);
  client.write(fb->buf, fb->len);
  client.print(tail);

  esp_camera_fb_return(fb);

  // ===== TUNGGU RESPONSE TELEGRAM =====
  unsigned long timeout = millis();
  while (client.connected() && millis() - timeout < 10000) {
    while (client.available()) {
      Serial.write(client.read());
    }
  }

  client.stop();
  Serial.println("\n✅ Foto Telegram terkirim");
}

// =======================================================
// TERIMA DATA DARI ESP32 UTAMA
// =======================================================
void handleReceive() {
  mq2_1   = server.arg("mq2_1").toFloat();
  mq2_2   = server.arg("mq2_2").toFloat();
  mq2_3   = server.arg("mq2_3").toFloat();
  flame1 = server.arg("flame1").toInt();
  flame2 = server.arg("flame2").toInt();
  flame3 = server.arg("flame3").toInt();
  status = server.arg("status");
  pesanBahaya = server.arg("pesan");

  Serial.println("===== DATA MASUK =====");
  Serial.println("Status : " + status);
  Serial.println("Pesan  : " + pesanBahaya);

  if (status == "Bahaya") {
    if (millis() - lastCapture > COOLDOWN) {

      String message =
        "🚨 ROBOT MENDETEKSI POTENSI KEBAKARAN ! 🚨\n\n"+
        pesanBahaya + "\n\n" +

        "MQ-2:\n"
        "- Sensor 1 (Kiri)   : " + String(mq2_1, 2) + " PPM\n"
        "- Sensor 2 (Tengah) : " + String(mq2_2, 2) + " PPM\n"
        "- Sensor 3 (Kanan)  : " + String(mq2_3, 2) + " PPM\n\n"

        "Flame Sensor:\n"
        "- Sensor 1 (Kiri)   : " + String(flame1) + "\n"
        "- Sensor 2 (Tengah) : " + String(flame2) + "\n"
        "- Sensor 3 (Kanan)  : " + String(flame3);

      sendMessageTelegram(message);
      sendPhotoTelegram();

      lastCapture = millis();
    } else {
      Serial.println("⏳ Cooldown aktif");
    }
  }
  // ================== LINE LOST ==================
  else if (status == "LineLost") {

    if (millis() - lastLineLostSend > LINELOST_COOLDOWN) {

      String message =
        "⚠️ ROBOT KELUAR JALUR ⚠️\n\n"
        "Robot berhenti karena kehilangan garis.";

      sendMessageTelegram(message);

      lastLineLostSend = millis();
    } else {
      Serial.println("⏳ Cooldown LineLost aktif");
    }
  }
  server.send(200, "text/plain", "OK");
}

// =======================================================
// SETUP
// =======================================================
void setup() {
  Serial.begin(115200);

  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sscb_sda = SIOD_GPIO_NUM;
  config.pin_sscb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;

  // ===== SETTING AMAN RAM =====
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size   = FRAMESIZE_QQVGA;
  config.jpeg_quality = 15;
  config.fb_count     = 1;

  if (esp_camera_init(&config) != ESP_OK) {
    Serial.println("❌ Kamera gagal init");
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(true);

  Serial.print("Connecting WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  Serial.println("\nESP32-CAM READY");
  Serial.print("IP: ");
  Serial.println(WiFi.localIP());

  server.on("/receive", handleReceive);
  server.begin();
}

// =======================================================
void loop() {
  handleWiFiReconnect();
  server.handleClient();
}
