#include <PID_v1.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ESP32Servo.h>

const char* ssid = "Samsung";
const char* password = "12345678";

String CAM_IP = "10.155.220.82";

#define SERVO_PIN 23
#define SERVO_LEFT    145
#define SERVO_CENTER  120
#define SERVO_RIGHT   95

Servo camServo;
int lastServoAngle = SERVO_CENTER;

bool servoLocked = false;

#define MQ2_1_PIN 35   
#define MQ2_2_PIN 34   
#define MQ2_3_PIN 39   

// ===== THRESHOLD PPM =====
float MQ2_1_THRESHOLD = 257.0;   
float MQ2_2_THRESHOLD = 293.0;   
float MQ2_3_THRESHOLD = 245.0;   

//===== KONFIG ADC & MQ2 =====
#define ADC_MAX 4095.0
#define VADC    3.3
#define VCC     5.0
#define RL      10.0
#define DIVIDER_RATIO 0.333

#define MQ2_M -0.47
#define MQ2_B  1.85

#define RO_KIRI    3.85
#define RO_TENGAH  1.76
#define RO_KANAN   1.08

//================== MUX ==================
#define S0 13
#define S1 14
#define S2 27
#define S3 32
#define MUX_SIG 33

//================= MOTOR L298N ==================
#define ENA 25
#define ENB 26
#define IN1 18
#define IN2 19
#define IN3 21
#define IN4 22

//================== FLAME SENSOR ==================
#define FLAME_PIN1 4
#define FLAME_PIN2 16
#define FLAME_PIN3 17

//================== BUZZER ==================
#define BUZZER_PIN 5

//================== LINE SENSOR ==================
int sensorChannel[5] = {0, 1, 2, 3, 4};
int sensorValue[5];
int sensorDigital[5];

// ================== LOST LINE ==================
bool lostLineSent = false;

unsigned long lostLineTime = 0;
bool isLost = false;

#define LOST_THRESHOLD 300

//================== PID ==================
double Input, Output;
double Setpoint = 0;
PID linePID(&Input, &Output, &Setpoint, 8, 0, 4, DIRECT);

//================== KONFIG ==================
int baseSpeed = 100;
int minMotorSpeed = 30;

double lastError = 0;
double smoothOutput = 0;
int lastDirection = 1;    
bool dangerSent = false;

enum DangerType {
  DANGER_NONE,
  DANGER_GAS,
  DANGER_FIRE
};

DangerType lastDangerType = DANGER_NONE;

//===== LOGIKA BAHAYA 3 DETIK =====
unsigned long dangerStartTime = 0;
bool dangerSedangTerdeteksi = false;
bool dangerTerkonfirmasi = false;

//================== MUX ==================
void selectMuxChannel(int ch) {
  digitalWrite(S0, ch & 1);
  digitalWrite(S1, (ch >> 1) & 1);
  digitalWrite(S2, (ch >> 2) & 1);
  digitalWrite(S3, (ch >> 3) & 1);
}

int readSensor(int ch) {
  selectMuxChannel(ch);
  delayMicroseconds(5);
  return analogRead(MUX_SIG);
}

//================== HITUNG ERROR ==================
double hitungErrorDiskrit(int &hitamCount) {
  hitamCount = 0;

  for (int i = 0; i < 5; i++) {
    sensorDigital[i] = (sensorValue[i] < 2300) ? 0 : 1;
    if (sensorDigital[i] == 0) hitamCount++;
  }

  if      (sensorDigital[0]==1 && sensorDigital[1]==1 && sensorDigital[2]==1 && sensorDigital[3]==1 && sensorDigital[4]==0) return 4;
  else if (sensorDigital[0]==1 && sensorDigital[1]==1 && sensorDigital[2]==1 && sensorDigital[3]==0 && sensorDigital[4]==0) return 3;
  else if (sensorDigital[0]==1 && sensorDigital[1]==1 && sensorDigital[2]==1 && sensorDigital[3]==0 && sensorDigital[4]==1) return 2;
  else if (sensorDigital[0]==1 && sensorDigital[1]==1 && sensorDigital[2]==0 && sensorDigital[3]==0 && sensorDigital[4]==1) return 1;
  else if (sensorDigital[0]==1 && sensorDigital[1]==1 && sensorDigital[2]==0 && sensorDigital[3]==1 && sensorDigital[4]==1) return 0;
  else if (sensorDigital[0]==1 && sensorDigital[1]==0 && sensorDigital[2]==0 && sensorDigital[3]==1 && sensorDigital[4]==1) return -1;
  else if (sensorDigital[0]==1 && sensorDigital[1]==0 && sensorDigital[2]==1 && sensorDigital[3]==1 && sensorDigital[4]==1) return -2;
  else if (sensorDigital[0]==0 && sensorDigital[1]==0 && sensorDigital[2]==1 && sensorDigital[3]==1 && sensorDigital[4]==1) return -3;
  else if (sensorDigital[0]==0 && sensorDigital[1]==1 && sensorDigital[2]==1 && sensorDigital[3]==1 && sensorDigital[4]==1) return -4;

  return lastError;
}

//================== MOTOR STOP ==================
void stopMotor() {
  ledcWrite(0, 0);
  ledcWrite(1, 0);
  digitalWrite(IN1, LOW);
  digitalWrite(IN2, LOW);
  digitalWrite(IN3, LOW);
  digitalWrite(IN4, LOW);
}

//================== SERVO LOGIKA BAHAYA ==================
int getDangerDirection(int f1, int f2, int f3, int mq1, int mq2, int mq3) {
  
  if (f1 == HIGH || f2 == HIGH || f3 == HIGH) {

    if (f1 == HIGH) return SERVO_LEFT;
    if (f3 == HIGH) return SERVO_RIGHT;
    if (f2 == HIGH) return SERVO_CENTER;
  }

  // ================= PRIORITAS 2 =================
  if (mq1 > MQ2_1_THRESHOLD) return SERVO_LEFT;
  if (mq3 > MQ2_3_THRESHOLD) return SERVO_RIGHT;
  if (mq2 > MQ2_2_THRESHOLD) return SERVO_CENTER;

  return SERVO_CENTER;
}

void arahkanServoBahaya(int f1, int f2, int f3, int mq1, int mq2, int mq3) {
  int target = getDangerDirection(f1, f2, f3, mq1, mq2, mq3);
  if (target != lastServoAngle) {
    camServo.write(target);
    lastServoAngle = target;
  }
}

void arahkanServoNetral() {
  if (lastServoAngle != SERVO_CENTER) {
    camServo.write(SERVO_CENTER);
    lastServoAngle = SERVO_CENTER;
  }
}

//================== KIRIM KE ESP32-CAM ==================
void sendToCam(int f1, int f2, int f3, float mq1, float mq2, float mq3) {

  if (WiFi.status() != WL_CONNECTED) return;

  String pesan = getDangerMessage(f1, f2, f3, mq1, mq2, mq3);
  pesan.replace(" ", "%20");
  HTTPClient http;
  String url = "http://" + CAM_IP +
               "/receive?" +
               "mq2_1=" + String(mq1, 2) +
               "&mq2_2=" + String(mq2, 2) +
               "&mq2_3=" + String(mq3, 2) +
               "&flame1=" + String(f1) +
               "&flame2=" + String(f2) +
               "&flame3=" + String(f3) +
               "&status=Bahaya" +
               "&pesan=" + pesan;

  http.begin(url);
  http.GET();
  http.end();
}

float hitungRs(int adc) {
  float vadc = adc * (VADC / ADC_MAX);
  float vout = vadc / DIVIDER_RATIO;

  if (vout < 0.01) vout = 0.01;
  return ((VCC - vout) / vout) * RL;
}

float hitungPPM(int adc, float Ro) {
  float Rs = hitungRs(adc);
  float ratio = Rs / Ro;
  float ppm = pow(10, ((log10(ratio) - MQ2_B) / MQ2_M));
  return ppm;
}

DangerType getCurrentDangerType(
  int f1, int f2, int f3,
  float mq1, float mq2, float mq3
) {
  bool fire =
    f1 == HIGH || f2 == HIGH || f3 == HIGH;

  bool gas =
    mq1 > MQ2_1_THRESHOLD ||
    mq2 > MQ2_2_THRESHOLD ||
    mq3 > MQ2_3_THRESHOLD;

  if (fire) return DANGER_FIRE;
  if (gas)  return DANGER_GAS;

  return DANGER_NONE;
}

String getDangerMessage(int f1, int f2, int f3, float mq1, float mq2, float mq3) {

  if (f1 == HIGH) return "Bahaya terdeteksi oleh Flame Sensor 1 (Kiri)";
  if (f2 == HIGH) return "Bahaya terdeteksi oleh Flame Sensor 2 (Tengah)";
  if (f3 == HIGH) return "Bahaya terdeteksi oleh Flame Sensor 3 (Kanan)";

  if (mq1 > MQ2_1_THRESHOLD) return "Bahaya terdeteksi oleh Sensor MQ2 1 (Kiri)";
  if (mq2 > MQ2_2_THRESHOLD) return "Bahaya terdeteksi oleh Sensor MQ2 2 (Tengah)";
  if (mq3 > MQ2_3_THRESHOLD) return "Bahaya terdeteksi oleh Sensor MQ2 3 (Kanan)";

  return "Bahaya terdeteksi oleh sensor tidak diketahui";
}

//================== SETUP ==================
void setup() {
  Serial.begin(115200);

  pinMode(S0, OUTPUT); pinMode(S1, OUTPUT);
  pinMode(S2, OUTPUT); pinMode(S3, OUTPUT);
  pinMode(MUX_SIG, INPUT);

  pinMode(IN1, OUTPUT); pinMode(IN2, OUTPUT);
  pinMode(IN3, OUTPUT); pinMode(IN4, OUTPUT);

  pinMode(FLAME_PIN1, INPUT);
  pinMode(FLAME_PIN2, INPUT);
  pinMode(FLAME_PIN3, INPUT);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  ledcSetup(0, 1000, 8);
  ledcSetup(1, 1000, 8);
  ledcAttachPin(ENA, 0);
  ledcAttachPin(ENB, 1);

  ESP32PWM::allocateTimer(3);
  camServo.setPeriodHertz(50);
  camServo.attach(SERVO_PIN, 500, 2400);
  camServo.write(SERVO_CENTER);

  linePID.SetMode(AUTOMATIC);
  linePID.SetOutputLimits(-40, 40);

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);

}

unsigned long lastWifiCheck = 0;

void handleWiFiReconnect() {
  if (millis() - lastWifiCheck < 4000) return; 
  lastWifiCheck = millis();

  if (WiFi.status() != WL_CONNECTED) {
    WiFi.disconnect();
    WiFi.begin(ssid, password);
    Serial.println("Mencoba reconnect WiFi...");
  }
}

//================== LOOP ==================
void loop() {

  handleWiFiReconnect();
  
  int flame1 = digitalRead(FLAME_PIN1);
  int flame2 = digitalRead(FLAME_PIN2);
  int flame3 = digitalRead(FLAME_PIN3);

  int adc_mq2_1 = analogRead(MQ2_1_PIN);
  int adc_mq2_2 = analogRead(MQ2_2_PIN);
  int adc_mq2_3 = analogRead(MQ2_3_PIN);

  float mq2_1 = hitungPPM(adc_mq2_1, RO_KIRI);
  float mq2_2 = hitungPPM(adc_mq2_2, RO_TENGAH);
  float mq2_3 = hitungPPM(adc_mq2_3, RO_KANAN);


  // ================== SERIAL MONITOR SENSOR ==================
  Serial.println("--------------- SENSOR STATUS ---------------");

  // Flame Sensor
  Serial.print("FLAME | Kiri: ");
  Serial.print(flame1);
  Serial.print(" | Tengah: ");
  Serial.print(flame2);
  Serial.print(" | Kanan: ");
  Serial.println(flame3);

  // MQ2 Sensor
  Serial.print("MQ2 (PPM) | Kiri: ");
  Serial.print(mq2_1, 2);
  Serial.print(" | Tengah: ");
  Serial.print(mq2_2, 2);
  Serial.print(" | Kanan: ");
  Serial.println(mq2_3, 2);

  // Status Bahaya
  Serial.print("STATUS: ");
  Serial.println(
    flame1 == HIGH || flame2 == HIGH || flame3 == HIGH ||
    mq2_1 > MQ2_1_THRESHOLD || mq2_2 > MQ2_2_THRESHOLD || mq2_3 > MQ2_3_THRESHOLD
    ? "BAHAYA TERDETEKSI" : "AMAN"
  );


  bool dangerSekarang =
    flame1 == HIGH || flame2 == HIGH || flame3 == HIGH ||
    mq2_1 > MQ2_1_THRESHOLD || mq2_2 > MQ2_2_THRESHOLD || mq2_3 > MQ2_3_THRESHOLD;

  if (dangerSekarang) {
    if (!dangerSedangTerdeteksi) {
      dangerSedangTerdeteksi = true;
      dangerStartTime = millis();
    }
    if (millis() - dangerStartTime >= 3000) {
      dangerTerkonfirmasi = true;
    }
  } else {
    dangerSedangTerdeteksi = false;
    dangerTerkonfirmasi = false;
    lastDangerType = DANGER_NONE;
  }

  // ================== BAHAYA TERKONFIRMASI >= 3 DETIK ==================
  if (dangerTerkonfirmasi) {
    servoLocked = true;
    stopMotor();

    // Aktifkan buzzer
    digitalWrite(BUZZER_PIN, HIGH);

    // Servo baru bergerak setelah 3 detik bahaya
    arahkanServoBahaya(flame1, flame2, flame3, mq2_1, mq2_2, mq2_3);

    DangerType currentDanger =
      getCurrentDangerType(
        flame1, flame2, flame3,
        mq2_1, mq2_2, mq2_3
      );

    bool harusKirim = false;

    // === ATURAN KIRIM SESUAI KONDISI FIX ===
    if (lastDangerType == DANGER_NONE &&
        currentDanger != DANGER_NONE) {
      harusKirim = true;
    }
    else if (lastDangerType == DANGER_GAS &&
            currentDanger == DANGER_FIRE) {
      harusKirim = true;
    }
    else if (lastDangerType != currentDanger &&
            currentDanger != DANGER_NONE &&
            lastDangerType != DANGER_NONE) {
      // kondisi bergantian / hilang lalu muncul
      harusKirim = true;
    }

    if (harusKirim) {
      sendToCam(flame1, flame2, flame3,
                mq2_1, mq2_2, mq2_3);
      lastDangerType = currentDanger;
    }

    return;
  }
  // ================== BAHAYA BELUM 3 DETIK ==================
  if (dangerSedangTerdeteksi) {
    servoLocked = false;
    stopMotor();
    digitalWrite(BUZZER_PIN, LOW);

    camServo.write(SERVO_CENTER);   
    lastServoAngle = SERVO_CENTER; 

    dangerSent = false;
    return;
  }

  // ================== LINE FOLLOWER ==================
  dangerSent = false;
  digitalWrite(BUZZER_PIN, LOW);
  camServo.write(SERVO_CENTER);
  lastServoAngle = SERVO_CENTER;

  for (int i = 0; i < 5; i++)
    sensorValue[i] = readSensor(sensorChannel[i]);

  // ================== LINE SENSOR ==================
  Serial.print("LINE ANALOG: ");
  for (int i = 0; i < 5; i++) {
    Serial.print(sensorValue[i]);
    Serial.print(" ");
  }
  Serial.println();


  int hitamCount = 0;
  Input = hitungErrorDiskrit(hitamCount);
  
  // ================== LOST LINE TIMER ==================
  if (hitamCount == 0) {
    if (!isLost) {
      lostLineTime = millis();
      isLost = true;
    }
  } else {
    isLost = false;
    lostLineSent = false;
  }

  if (Input > 0) lastDirection = 1;
  else if (Input < 0) lastDirection = -1;

  lastError = Input;

  // ================== STOP JIKA GARIS HILANG ==================
  if (isLost && (millis() - lostLineTime > LOST_THRESHOLD)) {

    stopMotor();
    Serial.println("GARIS HILANG - STOP");

    // kirim hanya 1x ke ESP32-CAM
    if (!lostLineSent) {

      if (WiFi.status() == WL_CONNECTED) {
        HTTPClient http;

        String url = "http://" + CAM_IP +
                    "/receive?status=LineLost&pesan=Robot%20keluar%20jalur";

        http.begin(url);
        http.GET();
        http.end();
      }

      lostLineSent = true;
    }

    return;
  }

  int leftSpeed = baseSpeed;
  int rightSpeed = baseSpeed;

  // ===== MODE EXTREME =====
  if (hitamCount == 0 || abs(Input) >= 4) {
    if (lastDirection > 0) {
      leftSpeed  = 170;
      rightSpeed = 15;
    } else {
      leftSpeed  = 15;
      rightSpeed = 170;
    }
  }
  else {
    bool modeLurus = (hitamCount == 1 && sensorDigital[2] == 0);

    if (!modeLurus) {
      linePID.Compute();
      smoothOutput = 0.6 * smoothOutput + 0.4 * Output;
      leftSpeed  = baseSpeed - smoothOutput;
      rightSpeed = baseSpeed + smoothOutput;
    }
  }

  leftSpeed  = constrain(leftSpeed, minMotorSpeed, 180);
  rightSpeed = constrain(rightSpeed, minMotorSpeed, 180);

  digitalWrite(IN1, HIGH);
  digitalWrite(IN2, LOW);
  digitalWrite(IN4, HIGH);
  digitalWrite(IN3, LOW);

  ledcWrite(0, rightSpeed);
  ledcWrite(1, leftSpeed);
}
