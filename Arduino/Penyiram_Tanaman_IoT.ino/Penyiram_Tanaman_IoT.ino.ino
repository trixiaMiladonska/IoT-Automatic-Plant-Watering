#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <DHT.h>

#define SOIL_PIN   A0
#define DHT_PIN    D2
#define RELAY_PIN  D1
#define DHTTYPE    DHT11

DHT dht(DHT_PIN, DHTTYPE);
ESP8266WebServer server(80);

// Pengaturan Hotspot Wi-Fi
const char* WIFI_SSID = "Penyiram_Tanaman_IoT";
const char* WIFI_PASS = "12345678";

// Kalibrasi & Parameter Otomatis
const int ADC_KERING = 1023;
const int ADC_BASAH  = 400;
const int BATAS_KERING = 30;

const unsigned long INTERVAL_BACA = 2000;
const unsigned long MAX_DURASI_SIRAM = 10000;
const unsigned long JEDA_AMAN_POMPA = 5000;

unsigned long waktuBacaTerakhir = 0;
unsigned long waktuMulaiSiram = 0;
unsigned long waktuMulaiJeda = 0;

bool pompaAktif = false;
bool modeJedaAman = false;
String modeSistem = "AUTO";

int rawSoil = 1023;
int kelembabanTanah = 0;
const char* statusTanah = "Kering";
float suhuUdara = 0.0;
float kelembabanUdara = 0.0;

// Simpan HTML di Flash (PROGMEM) agar tidak membebani RAM & CPU
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="id">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>Kontrol Penyiram Tanaman</title>
  <style>
    body { font-family: -apple-system, Arial, sans-serif; background: #0f172a; color: #f8fafc; margin: 0; padding: 16px; }
    .container { max-width: 420px; margin: auto; background: #1e293b; padding: 20px; border-radius: 16px; }
    h2 { text-align: center; margin: 0 0 16px 0; font-size: 20px; color: #38bdf8; }
    .card { background: #0f172a; padding: 14px; border-radius: 12px; margin-bottom: 12px; text-align: center; border: 1px solid #334155; }
    .label { font-size: 13px; color: #94a3b8; margin-bottom: 4px; }
    .value { font-size: 25px; font-weight: bold; }
    .sub { font-size: 12px; color: #64748b; margin-top: 4px; }
    .row { display: flex; gap: 10px; }
    .row .card { flex: 1; }
    .badge { display: inline-block; padding: 6px 14px; border-radius: 20px; font-size: 13px; font-weight: bold; margin-top: 8px; background: #475569; }
    .btn { display: block; width: 100%; padding: 14px; margin-top: 10px; border: none; border-radius: 10px; font-size: 15px; font-weight: bold; color: white; cursor: pointer; }
    .btn:active { opacity: 0.8; }
    .btn-on { background: #16a34a; }
    .btn-off { background: #dc2626; }
    .btn-auto { background: #2563eb; }
  </style>
</head>
<body>
  <div class="container">
    <h2>Penyiram Tanaman IoT</h2>
    <div class="card">
      <div class="label">Kelembaban Tanah</div>
      <div class="value" id="soil">--%</div>
      <div class="sub" id="raw">Raw ADC: --</div>
    </div>
    <div class="row">
      <div class="card">
        <div class="label">Suhu Udara</div>
        <div class="value" id="temp">-- &deg;C</div>
      </div>
      <div class="card">
        <div class="label">Kelembaban Udara</div>
        <div class="value" id="hum">--%</div>
      </div>
    </div>
    <div class="card">
      <div class="label">Status Sistem</div>
      <div>Mode: <strong id="mode">--</strong></div>
      <div class="badge" id="pump">Pompa: --</div>
    </div>
    <button class="btn btn-on" onclick="kirim('/on')">MANUAL ON (Nyalakan Pompa)</button>
    <button class="btn btn-off" onclick="kirim('/off')">MANUAL OFF (Matikan Pompa)</button>
    <button class="btn btn-auto" onclick="kirim('/auto')">MODE OTOMATIS (&lt; 30%)</button>
  </div>

  <script>
    function updateData() {
      if (document.hidden) return; // Berhenti meminta data jika layar HP mati/tab ditutup
      fetch('/data')
        .then(res => res.json())
        .then(d => {
          document.getElementById('soil').innerText = d.s + '% (' + d.st + ')';
          document.getElementById('raw').innerText = 'Raw ADC: ' + d.r;
          document.getElementById('temp').innerHTML = d.t + ' &deg;C';
          document.getElementById('hum').innerText = d.h + '%';
          document.getElementById('mode').innerText = d.m;
          const pBadge = document.getElementById('pump');
          pBadge.innerText = 'Pompa: ' + d.p;
          pBadge.style.background = d.on ? '#16a34a' : '#475569';
        })
        .catch(() => {});
    }

    function kirim(url) {
      fetch(url).then(() => updateData());
    }

    updateData();
    setInterval(updateData, 3000);
  </script>
</body>
</html>
)rawliteral";

void setPompa(bool nyala) {
  pompaAktif = nyala;
  digitalWrite(RELAY_PIN, nyala ? LOW : HIGH);
}

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

// Kirim data JSON super ringan (~75 byte)
void handleData() {
  char json[128];
  const char* teksPompa = modeJedaAman ? "JEDA AMAN" : (pompaAktif ? "MENYALA" : "MATI");
  snprintf(json, sizeof(json),
           "{\"s\":%d,\"st\":\"%s\",\"r\":%d,\"t\":%.1f,\"h\":%.0f,\"m\":\"%s\",\"p\":\"%s\",\"on\":%d}",
           kelembabanTanah, statusTanah, rawSoil, suhuUdara, kelembabanUdara,
           modeSistem.c_str(), teksPompa, pompaAktif ? 1 : 0);
  server.send(200, "application/json", json);
}

void handleManualOn() {
  modeSistem = "MANUAL_ON";
  modeJedaAman = false;
  setPompa(true);
  server.send(200, "text/plain", "OK");
}

void handleManualOff() {
  modeSistem = "MANUAL_OFF";
  modeJedaAman = false;
  setPompa(false);
  server.send(200, "text/plain", "OK");
}

void handleAuto() {
  modeSistem = "AUTO";
  server.send(200, "text/plain", "OK");
}

void setup() {
  Serial.begin(9600);
  digitalWrite(RELAY_PIN, HIGH);
  pinMode(RELAY_PIN, OUTPUT);
  dht.begin();

  // Turunkan daya pancar Wi-Fi ke 10.5 dBm agar chip tidak panas
  WiFi.mode(WIFI_AP);
  WiFi.setOutputPower(10.5);
  WiFi.softAP(WIFI_SSID, WIFI_PASS);

  server.on("/", handleRoot);
  server.on("/data", handleData);
  server.on("/on", handleManualOn);
  server.on("/off", handleManualOff);
  server.on("/auto", handleAuto);
  server.begin();
}

void loop() {
  server.handleClient();
  unsigned long sekarang = millis();

  if (modeSistem == "AUTO") {
    if (pompaAktif && (sekarang - waktuMulaiSiram >= MAX_DURASI_SIRAM)) {
      setPompa(false);
      modeJedaAman = true;
      waktuMulaiJeda = sekarang;
    }
    if (modeJedaAman && (sekarang - waktuMulaiJeda >= JEDA_AMAN_POMPA)) {
      modeJedaAman = false;
    }
  }

  if (sekarang - waktuBacaTerakhir >= INTERVAL_BACA) {
    waktuBacaTerakhir = sekarang;

    rawSoil = analogRead(SOIL_PIN);
    kelembabanTanah = constrain(map(rawSoil, ADC_KERING, ADC_BASAH, 0, 100), 0, 100);

    if (kelembabanTanah < 30) statusTanah = "Kering";
    else if (kelembabanTanah <= 60) statusTanah = "Lembap";
    else statusTanah = "Basah";

    float t = dht.readTemperature();
    float h = dht.readHumidity();
    if (!isnan(t)) suhuUdara = t;
    if (!isnan(h)) kelembabanUdara = h;

    if (modeSistem == "AUTO" && !modeJedaAman) {
      if (kelembabanTanah < BATAS_KERING) {
        if (!pompaAktif) {
          setPompa(true);
          waktuMulaiSiram = sekarang;
        }
      } else {
        if (pompaAktif) setPompa(false);
      }
    }
  }

  // Beri jeda 10ms agar CPU ESP8266 bisa masuk mode idle di sela siklus
  delay(10);
}