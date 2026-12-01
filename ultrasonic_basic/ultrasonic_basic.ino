// ===== HC-SR04 基本讀值（AMB82-MINI）=====
// 作業基本要求：讀取感測器資料，透過 Serial Monitor（115200 baud）顯示數值與狀態
//
// 接線（HC-SR04 → AMB82-MINI）
//   VCC  → 3.3V
//   GND  → GND
//   Trig → GPIO 2
//   Echo → GPIO 1（3.3V 供電時 Echo 輸出也是 3.3V，可直接接；若改接 5V 供電必須分壓）

const int TRIG_PIN = 2;
const int ECHO_PIN = 1;
const float NEAR_CM = 15.0;    // 距離警示門檻

float readCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);          // 觸發：10 µs 高電位脈衝
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  unsigned long d = pulseIn(ECHO_PIN, HIGH, 30000);   // Echo 高電位寬度（µs），最多等 30 ms
  if (d == 0) return -1;                 // 逾時：沒有收到回音
  return d * 0.0343 / 2.0;               // 音速 343 m/s = 0.0343 cm/µs，來回所以除以 2
}

void setup() {
  Serial.begin(115200);
  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_PIN, LOW);
  Serial.println("HC-SR04 distance reader ready");
}

void loop() {
  float cm = readCm();
  if (cm < 0) {
    Serial.println("距離: --- （超出範圍或沒有回音）");
  } else {
    Serial.print("距離: ");
    Serial.print(cm, 1);
    Serial.print(" cm  狀態: ");
    Serial.println(cm < NEAR_CM ? "⚠ 太近" : "正常");
  }
  delay(100);   // 量測間隔需大於 60 ms，避免收到上一次的殘響
}
