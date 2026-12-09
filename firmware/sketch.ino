// Virtuelna pametna sigurnosna kamera (ESP32)
// PIR pokret -> LED + buzzer + kamera se uključi + MQTT obaveštenje
// Veb šalje komande: servo levo/desno, kamera on/off, alarm on/off

#include <WiFi.h>          // Wi-Fi
#include <PubSubClient.h>  // MQTT
#include <ESP32Servo.h>    // servo

// ---- MQTT teme (isti prefiks mora biti i u index.html) ----
#define PREFIKS "pmf-iot/marko-7k2x/"
#define T_POKRET        PREFIKS "motion"        // ESP32 -> veb: pokret / mirno
#define T_STATUS        PREFIKS "status"        // ESP32 -> veb: online / offline
#define T_SERVO_SET     PREFIKS "servo/set"     // veb -> ESP32: levo / desno
#define T_SERVO_STANJE  PREFIKS "servo/state"   // ESP32 -> veb: ugao
#define T_KAMERA_SET    PREFIKS "camera/set"    // veb -> ESP32: on / off
#define T_KAMERA_STANJE PREFIKS "camera/state"  // ESP32 -> veb: on / off
#define T_ALARM_SET     PREFIKS "alarm/set"     // veb -> ESP32: on / off
#define T_ALARM_STANJE  PREFIKS "alarm/state"   // ESP32 -> veb: on / off

// ---- Pinovi ----
const int PIN_PIR = 13, PIN_SERVO = 18, PIN_LED = 26, PIN_BUZZER = 27;
const int PIN_LEVO = 32, PIN_DESNO = 33, PIN_KAMERA = 14;

const int KORAK = 15;  // stepeni po jednoj komandi

WiFiClient wifi;
PubSubClient mqtt(wifi);
Servo servo;

String id;                  // jedinstven ID MQTT klijenta
int ugao = 90;
bool kamera = false;
bool alarmAktivan = false;
unsigned long alarmStart = 0;
int brojPokreta = 0;
bool pirPre = false, levoPre = false, desnoPre = false, kameraPre = false;  // prethodna stanja

// Objavi stanje kao "retained": broker ga pamti pa ga novi klijent odmah dobije
void javi(const char* tema, const char* vrednost) {
  mqtt.publish(tema, vrednost, true);
}

void postaviKameru(bool ukljuci) {
  kamera = ukljuci;
  javi(T_KAMERA_STANJE, kamera ? "on" : "off");
}

void postaviAlarm(bool ukljuci) {
  alarmAktivan = ukljuci;
  alarmStart = millis();
  if (!alarmAktivan) digitalWrite(PIN_LED, pirPre);   // posle alarma LED opet prati PIR
  javi(T_ALARM_STANJE, alarmAktivan ? "on" : "off");
}

void pomeriServo(int delta) {
  ugao = constrain(ugao + delta, 0, 180);      // ugao ostaje između 0 i 180
  servo.write(ugao);
  javi(T_SERVO_STANJE, String(ugao).c_str());
}

// Zvuk: pin brzo menjamo HIGH/LOW (2 kHz). Ne koristimo tone() zbog sukoba sa servo bibliotekom.
void beep(int ms) {
  unsigned long kraj = millis() + ms;
  while (millis() < kraj) {
    digitalWrite(PIN_BUZZER, HIGH); delayMicroseconds(250);
    digitalWrite(PIN_BUZZER, LOW);  delayMicroseconds(250);
  }
}

// Vraća true samo u trenutku pritiska dugmeta (pritisnuto = LOW zbog INPUT_PULLUP)
bool klik(int pin, bool &pre) {
  bool sada = (digitalRead(pin) == LOW);
  bool novi = sada && !pre;
  pre = sada;
  return novi;
}

// Biblioteka je zove sama kad stigne MQTT poruka
void naPoruku(char* tema, byte* payload, unsigned int duzina) {
  String t = tema, poruka;
  for (unsigned int i = 0; i < duzina; i++) poruka += (char)payload[i];
  Serial.println("Primljeno: " + t + " = " + poruka);

  if (t == T_SERVO_SET)  pomeriServo(poruka == "levo" ? -KORAK : KORAK);
  if (t == T_KAMERA_SET) postaviKameru(poruka == "on");
  if (t == T_ALARM_SET)  postaviAlarm(poruka == "on");
}

// Povezivanje na Wi-Fi i MQTT broker
void spoji() {
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.begin("Wokwi-GUEST", "", 6);          // Wokwi Wi-Fi: bez lozinke, kanal 6
    while (WiFi.status() != WL_CONNECTED) delay(250);
    Serial.println("Wi-Fi povezan");
  }
  // Last Will: ako ESP32 nestane, broker sam objavi "offline"
  if (mqtt.connect(id.c_str(), nullptr, nullptr, T_STATUS, 0, true, "offline")) {
    Serial.println("MQTT povezan");
    javi(T_STATUS, "online");
    mqtt.subscribe(T_SERVO_SET);
    mqtt.subscribe(T_KAMERA_SET);
    mqtt.subscribe(T_ALARM_SET);
    javi(T_SERVO_STANJE, String(ugao).c_str());
    javi(T_KAMERA_STANJE, kamera ? "on" : "off");
    javi(T_ALARM_STANJE, alarmAktivan ? "on" : "off");
  } else {
    Serial.println("MQTT greska, rc=" + String(mqtt.state()));
    delay(1000);                               // pa pokušaj ponovo
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_PIR, INPUT);
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_LEVO, INPUT_PULLUP);             // dugme na GND: pritisnuto = LOW
  pinMode(PIN_DESNO, INPUT_PULLUP);
  pinMode(PIN_KAMERA, INPUT_PULLUP);
  servo.attach(PIN_SERVO, 500, 2400);
  servo.write(ugao);

  id = "marko-cam-" + String(random(0xffff), HEX) + String(micros() & 0xfff, HEX);
  mqtt.setServer("broker.hivemq.com", 1883);   // javni broker, običan MQTT port
  mqtt.setKeepAlive(30);
  mqtt.setCallback(naPoruku);
}

void loop() {
  if (!mqtt.connected()) spoji();
  mqtt.loop();                                 // prima poruke i održava vezu

  // PIR: reaguj samo u trenutku promene stanja
  bool pir = (digitalRead(PIN_PIR) == HIGH);
  if (pir && !pirPre) {                        // pokret počeo
    brojPokreta++;
    digitalWrite(PIN_LED, HIGH);
    beep(300);
    postaviKameru(true);
    String poruka = "{\"stanje\":\"pokret\",\"broj\":" + String(brojPokreta) + "}";
    mqtt.publish(T_POKRET, poruka.c_str());
    Serial.println("POKRET #" + String(brojPokreta));
  }
  if (!pir && pirPre) {                        // pokret prestao
    digitalWrite(PIN_LED, LOW);
    mqtt.publish(T_POKRET, "{\"stanje\":\"mirno\"}");
  }
  pirPre = pir;

  // Alarm: LED treperi i zvuk traje 8 sekundi, pa se sam gasi
  if (alarmAktivan) {
    if (millis() - alarmStart > 8000) {
      postaviAlarm(false);
    } else {
      bool upaljeno = (millis() / 300) % 2 == 0;
      digitalWrite(PIN_LED, upaljeno);
      if (upaljeno) beep(20);
    }
  }

  // Lokalna dugmad
  if (klik(PIN_LEVO, levoPre))     pomeriServo(-KORAK);
  if (klik(PIN_DESNO, desnoPre))   pomeriServo(KORAK);
  if (klik(PIN_KAMERA, kameraPre)) postaviKameru(!kamera);

  delay(20);
}
