// Set to 1 once the I2C LCD is connected (needs the LiquidCrystal I2C library)
#define USE_LCD 0

#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <SoftwareSerial.h>
#include <PZEM004Tv30.h>
#include <LittleFS.h>
#include <ArduinoOTA.h>
#include <ESP8266HTTPUpdateServer.h>
#if USE_LCD
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#endif
#include <time.h>
#include <sys/time.h>

#define PZEM_RX D6
#define PZEM_TX D5
#define RELAY_PIN D1

// Active LOW relay
#define RELAY_ON  LOW
#define RELAY_OFF HIGH

// ---------- CHANGE THESE ----------
const char* ssid     = "PZEM_Monitor";
const char* password = "ChangeMe-2026!";   // min 8 chars, make it unique

// Safety limits
const float         MAX_CURRENT_A   = 12.0;   // ~20% above heater's normal current
const float         MIN_VOLTAGE     = 170.0;  // trip below this while heater is ON
const float         MAX_VOLTAGE     = 260.0;  // trip above this while heater is ON
const float         STUCK_CURRENT_A = 0.5;    // current seen while relay is OFF = stuck relay
const int           TRIP_READS      = 3;      // bad readings in a row (2 s each) before a trip
const unsigned long MANUAL_MAX_MS   = 4UL * 60UL * 60UL * 1000UL;   // manual ON auto-off (4 h)
const unsigned long MAX_RUN_MS      = 12UL * 60UL * 60UL * 1000UL;  // any ON longer than this trips (12 h)
const unsigned long SENSOR_LOSS_MS  = 20UL * 1000UL;                // heater ON but no PZEM data -> trip
const bool          REQUIRE_SENSOR  = true;   // set false for bench tests without the PZEM

// Optional login for the web page (the browser asks for user name + password)
#define USE_LOGIN 0
const char* LOGIN_USER = "admin";
const char* LOGIN_PASS = "ChangeThis-1234";

// Wi-Fi updates (OTA)
#define OTA_HOSTNAME "heater"
const char* OTA_PASSWORD = "ChangeThis-OTA";   // also the browser updater password (user: admin)
// ----------------------------------

SoftwareSerial pzemSerial(PZEM_RX, PZEM_TX);
PZEM004Tv30 pzem(pzemSerial);
ESP8266WebServer server(80);
ESP8266HTTPUpdateServer httpUpdater;
bool otaPageReady = false;

#if USE_LCD
// 16x2 I2C LCD (SDA = D2, SCL = D7; D1 stays free for the relay)
#define LCD_SDA D2
#define LCD_SCL D7
#define LCD_ADDR 0x27   // try 0x3F if the screen stays blank
LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);
#endif

bool relayState = false;
bool scheduleEnabled = true;   // runtime (false while manual override)
bool savedEnabled = true;      // persisted setting

String onTime = "08:00";
String offTime = "18:00";

// Cached sensor values
float cv = 0, ca = 0, cw = 0, ce = 0;
bool sensorOk = false;

bool fault = false;
bool faultLatched = false;   // needs inspection; cannot be cleared from the web page
String faultMsg = "";
int overCount = 0, voltCount = 0, stuckCount = 0;
unsigned long relayOnSince = 0, relayOffSince = 0, lastSensorOk = 0;
bool manualActive = false;
unsigned long manualOnSince = 0;

unsigned long lastScheduleCheck = 0;
unsigned long lastPzemRead = 0;
unsigned long lastLcd = 0;

const char webpage[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Water heater</title>
<style>
:root{--bg:#171717;--card:#222;--line:#313131;--text:#f4f4f4;--mute:#a3a3a3}
*{box-sizing:border-box}
body{margin:0;padding:16px;background:var(--bg);color:var(--text);font-family:-apple-system,"Segoe UI",Roboto,Arial,sans-serif}
.wrap{max-width:480px;margin:0 auto}
.head{display:flex;justify-content:space-between;align-items:center;margin:6px 2px 14px}
.title{font-size:22px;font-weight:600}
.sub{font-size:14px;color:var(--mute);margin-top:2px}
.card{background:var(--card);border:1px solid var(--line);border-radius:16px;padding:16px;margin-bottom:12px}
.row{display:flex;justify-content:space-between;align-items:center;gap:12px}
.top{align-items:flex-start}
.lbl{font-size:14px;color:var(--mute)}
.ttl{font-size:17px;font-weight:600}
.clock{font-size:36px;font-weight:600;margin:4px 0 2px;letter-spacing:.5px}
hr{border:0;border-top:1px solid var(--line);margin:14px 0}
.badge{font-size:13px;padding:4px 10px;border-radius:8px;white-space:nowrap}
.green{color:#4ade80;background:rgba(74,222,128,.14)}
.red{color:#f87171;background:rgba(248,113,113,.14)}
.amber{color:#fbbf24;background:rgba(251,191,36,.14)}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:12px;margin-bottom:12px}
.grid .card{margin:0}
.val{font-size:28px;font-weight:600;margin-top:6px}
.val small{font-size:14px;font-weight:400;color:var(--mute)}
.frow{display:flex;justify-content:space-between;align-items:center;gap:12px;margin-top:12px}
.frow span{color:var(--mute);font-size:15px}
select{width:58%;padding:12px 14px;border-radius:10px;border:1px solid var(--line);background-color:#1b1b1b;color:var(--text);font-size:16px;-webkit-appearance:none;appearance:none;background-repeat:no-repeat;background-position:right 12px center;background-image:url("data:image/svg+xml;utf8,<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16' viewBox='0 0 24 24' fill='none' stroke='%23f4f4f4' stroke-width='2' stroke-linecap='round' stroke-linejoin='round'><path d='m6 9 6 6 6-6'/></svg>")}
option{background:#222;color:#f4f4f4}
.alert{border-radius:12px;padding:12px 14px;margin-bottom:12px;font-size:14px;line-height:1.4}
.link{background:none;border:0;color:#60a5fa;font-size:14px;padding:0;cursor:pointer}
.sw{position:relative;width:52px;height:30px;flex:none;display:block}
.sw input{position:absolute;top:0;left:0;width:100%;height:100%;margin:0;opacity:0;z-index:2;cursor:pointer}
.sw span{position:absolute;top:0;left:0;right:0;bottom:0;border-radius:16px;border:1.5px solid #5a5a5a;transition:.2s}
.sw span:after{content:"";position:absolute;top:3px;left:3px;width:21px;height:21px;border-radius:50%;background:#777;transition:.2s}
.sw input:checked+span{background:#16a34a;border-color:#16a34a}
.sw input:checked+span:after{background:#fff;transform:translateX(22px)}
</style>
</head>
<body>
<div class="wrap">

<div class="head">
  <div>
    <div class="title">Water heater</div>
    <div class="sub">Connected to device Wi-Fi</div>
  </div>
  <span class="badge amber" id="online">Connecting</span>
</div>

<div id="alerts"></div>

<div class="card">
  <div class="row top">
    <div>
      <div class="lbl">Device time</div>
      <div class="clock" id="clock">--:--:--</div>
      <div class="sub" id="date">Time not set</div>
    </div>
    <span class="badge amber" id="timeBadge">Not set</span>
  </div>
  <hr>
  <div class="row">
    <div class="sub" id="clockNote">Waiting for phone time</div>
    <button class="link" id="syncBtn">Sync with phone</button>
  </div>
</div>

<div class="card row">
  <div>
    <div class="ttl">Water heater</div>
    <div class="sub" id="heaterSub">Heater is off</div>
  </div>
  <label class="sw"><input type="checkbox" id="heaterToggle"><span></span></label>
</div>

<div class="grid">
  <div class="card"><div class="lbl">AC Volt</div><div class="val"><span id="v">--</span> <small>V</small></div></div>
  <div class="card"><div class="lbl">Amps</div><div class="val"><span id="a">--</span> <small>A</small></div></div>
  <div class="card"><div class="lbl">Power</div><div class="val"><span id="w">--</span> <small>W</small></div></div>
  <div class="card"><div class="lbl">Energy</div><div class="val"><span id="e">--</span> <small>kWh</small></div></div>
</div>

<div class="card">
  <div class="row">
    <div>
      <div class="ttl">Timer enabled</div>
      <div class="sub" id="timerSub">Timer is off</div>
    </div>
    <label class="sw"><input type="checkbox" id="timerToggle"><span></span></label>
  </div>
  <hr>
  <div class="frow"><span>Timer ON time</span><select id="onTime"></select></div>
  <div class="frow"><span>Timer OFF time</span><select id="offTime"></select></div>
</div>

</div>

<script>
window.onerror = function (m, src, line) {
  var a = document.getElementById("alerts");
  if (a) a.innerHTML = '<div class="alert red">Script error: ' + m + ' (line ' + line + ')</div>';
};
</script>
<script>
const $ = id => document.getElementById(id);
const pad = n => (n < 10 ? "0" : "") + n;

let serverEpoch = 0, lastSync = Date.now();
let loaded = false, autoTried = false, lockUntil = 0, busy = false;

const tf = new Intl.DateTimeFormat("en-GB", {
  timeZone: "Asia/Kolkata", hour: "2-digit", minute: "2-digit",
  second: "2-digit", hourCycle: "h23"
});
const df = new Intl.DateTimeFormat("en-GB", {
  timeZone: "Asia/Kolkata", weekday: "short", day: "numeric",
  month: "short", year: "numeric"
});

function dateText(d) {
  const p = {};
  df.formatToParts(d).forEach(x => p[x.type] = x.value);
  return p.weekday + ", " + p.day + " " + p.month + " " + p.year;
}

function tick() {
  if (serverEpoch > 0) {
    const cur = serverEpoch + Math.floor((Date.now() - lastSync) / 1000);
    const d = new Date(cur * 1000);
    $("clock").textContent = tf.format(d);
    $("date").textContent = dateText(d);
  } else {
    $("clock").textContent = "--:--:--";
    $("date").textContent = "Time not set";
  }
}
setInterval(tick, 1000);

const toMin = v => { const p = v.split(":"); return (+p[0]) * 60 + (+p[1]); };
const label = m => {
  const h = Math.floor(m / 60), mm = m % 60;
  return ((h % 12) || 12) + ":" + pad(mm) + (h < 12 ? "am" : "pm");
};

function fillSel(sel, value) {
  const set = {};
  for (let m = 0; m < 1440; m += 15) set[m] = 1;
  set[toMin(value)] = 1;
  sel.innerHTML = "";
  Object.keys(set).map(Number).sort((a, b) => a - b).forEach(m => {
    const o = document.createElement("option");
    o.value = pad(Math.floor(m / 60)) + ":" + pad(m % 60);
    o.textContent = label(m);
    sel.appendChild(o);
  });
  sel.value = value;
}

async function api(url) {
  const c = new AbortController();
  const t = setTimeout(() => c.abort(), 10000);
  try { return await fetch(url, { signal: c.signal }); }
  finally { clearTimeout(t); }
}

function setOnline(on) {
  const b = $("online");
  b.textContent = on ? "Online" : "Offline";
  b.className = "badge " + (on ? "green" : "red");
}

async function updateData() {
  if (busy) return;
  busy = true;
  try {
    const r = await api("/data");
    const d = await r.json();
    setOnline(true);

    if (d.ok) {
      $("v").textContent = d.voltage.toFixed(2);
      $("a").textContent = d.current.toFixed(1);
      $("w").textContent = Math.round(d.power);
      $("e").textContent = d.energy.toFixed(2);
    } else {
      ["v", "a", "w", "e"].forEach(i => $(i).textContent = "--");
    }

    if (Date.now() > lockUntil) {
      $("heaterToggle").checked = d.relay;
      $("timerToggle").checked = d.schedule;
    }
    $("heaterSub").textContent = d.relay ? "Heater is on" : "Heater is off";
    $("timerSub").textContent = d.schedule ? "Timer is on" :
      (d.savedEnabled ? "Timer paused (manual override)" : "Timer is off");

    if (!loaded) {
      fillSel($("onTime"), d.onTime);
      fillSel($("offTime"), d.offTime);
      loaded = true;
    }

    let h = "";
    if (d.fault) h += '<div class="alert red">' + d.faultMsg + (d.latched ? '. Do not use the heater until it has been checked.' : '. Turn the heater on to reset.') + '</div>';
    if (!d.ok) h += '<div class="alert red">Sensor error: check the PZEM wiring.</div>';
    if (d.epoch <= 0) h += '<div class="alert amber">Clock not set: the timer will not run until the phone time is synced.</div>';
    $("alerts").innerHTML = h;

    if (d.epoch > 0) {
      serverEpoch = d.epoch;
      lastSync = Date.now();
      $("timeBadge").textContent = "Time set";
      $("timeBadge").className = "badge green";
      $("clockNote").textContent = "Clock is running";
    } else {
      serverEpoch = 0;
      $("timeBadge").textContent = "Not set";
      $("timeBadge").className = "badge amber";
      $("clockNote").textContent = "Waiting for phone time";
      if (!autoTried) { autoTried = true; syncPhone(); }
    }
  } catch (e) {
    setOnline(false);
    $("alerts").innerHTML = '<div class="alert red">Cannot read data: ' + e.message + '</div>';
  } finally {
    busy = false;
  }
}

async function syncPhone() {
  $("clockNote").textContent = "Syncing...";
  try {
    await api("/settime?epoch=" + Math.floor(Date.now() / 1000));
  } catch (e) {}
  await updateData();
}
$("syncBtn").addEventListener("click", syncPhone);

$("heaterToggle").addEventListener("change", async e => {
  const box = e.target;
  lockUntil = Date.now() + 1500;
  try {
    await api("/relay?state=" + (box.checked ? "on" : "off"));
  } catch (x) {
    box.checked = !box.checked;
    setOnline(false);
  }
  lockUntil = 0;
  updateData();
});

async function saveSchedule(enabled) {
  lockUntil = Date.now() + 1500;
  try {
    await api("/schedule?on=" + encodeURIComponent($("onTime").value) +
      "&off=" + encodeURIComponent($("offTime").value) +
      "&enabled=" + enabled);
  } catch (e) {
    setOnline(false);
  }
  lockUntil = 0;
  updateData();
}

$("timerToggle").addEventListener("change", e => saveSchedule(e.target.checked ? 1 : 0));
$("onTime").addEventListener("change", () => saveSchedule(2));
$("offTime").addEventListener("change", () => saveSchedule(2));

setInterval(updateData, 2000);
updateData();
</script>
</body>
</html>
)rawliteral";

// ---------- Helpers ----------

void setRelay(bool on) {
  if (on && !relayState) { relayOnSince = millis(); lastSensorOk = millis(); }
  if (!on && relayState) relayOffSince = millis();
  relayState = on;
  digitalWrite(RELAY_PIN, on ? RELAY_ON : RELAY_OFF);
  Serial.print("Relay: ");
  Serial.println(on ? "ON" : "OFF");
}

bool validTime(const String &v) {
  if (v.length() != 5 || v[2] != ':') return false;
  if (!isDigit(v[0]) || !isDigit(v[1]) || !isDigit(v[3]) || !isDigit(v[4])) return false;
  int h = v.substring(0, 2).toInt();
  int m = v.substring(3, 5).toInt();
  return h < 24 && m < 60;
}

int timeToMinutes(const String &value) {
  int colon = value.indexOf(':');
  if (colon < 0) return 0;
  return value.substring(0, colon).toInt() * 60 + value.substring(colon + 1).toInt();
}

void saveConfig() {
  File f = LittleFS.open("/cfg.txt", "w");
  if (!f) { Serial.println("Config save failed"); return; }
  f.println(onTime);
  f.println(offTime);
  f.println(savedEnabled ? "1" : "0");
  f.close();
}

void loadConfig() {
  File f = LittleFS.open("/cfg.txt", "r");
  if (!f) return;
  String a = f.readStringUntil('\n'); a.trim();
  String b = f.readStringUntil('\n'); b.trim();
  String c = f.readStringUntil('\n'); c.trim();
  f.close();
  if (validTime(a) && validTime(b)) {
    onTime = a;
    offTime = b;
    savedEnabled = (c != "0");
  }
}

bool clockValid() {
  return time(nullptr) >= 1700000000;
}

// Switch the heater off and block the timer until the user resets it.
// latch = true means it cannot be reset from the web page (needs inspection).
void trip(const char *msg, bool latch = false) {
  setRelay(false);
  scheduleEnabled = false;
  manualActive = false;
  fault = true;
  if (latch) faultLatched = true;
  faultMsg = msg;
  Serial.print("FAULT: ");
  Serial.println(msg);
}

bool authOk() {
#if USE_LOGIN
  if (!server.authenticate(LOGIN_USER, LOGIN_PASS)) {
    server.requestAuthentication();
    return false;
  }
#endif
  return true;
}

#if USE_LCD
// ---------- LCD ----------

void lcdLine(uint8_t row, const char *text) {
  char buf[17];
  memset(buf, ' ', 16);
  buf[16] = 0;
  size_t n = strlen(text);
  if (n > 16) n = 16;
  memcpy(buf, text, n);
  lcd.setCursor(0, row);
  lcd.print(buf);
}

void updateLcd() {
  char l1[40];
  char l2[40];

  if (clockValid()) {
    time_t now = time(nullptr);
    struct tm lt;
    localtime_r(&now, &lt);
    snprintf(l1, sizeof(l1), "%02d:%02d:%02d %-3s%s",
             lt.tm_hour, lt.tm_min, lt.tm_sec,
             relayState ? "ON" : "OFF",
             scheduleEnabled ? "AUTO" : "MAN");
  } else {
    snprintf(l1, sizeof(l1), "SYNC TIME (WEB)");
  }

  if (fault) {
    snprintf(l2, sizeof(l2), "TRIP: HEATER OFF");
  } else if (!sensorOk) {
    snprintf(l2, sizeof(l2), "SENSOR ERROR");
  } else {
    snprintf(l2, sizeof(l2), "%3.0fV %4.1fA %4.0fW", cv, ca, cw);
  }

  lcdLine(0, l1);
  lcdLine(1, l2);
}
#endif

// ---------- Sensor + safety ----------

void readPzem() {
  float v = pzem.voltage();
  float a = pzem.current();
  float w = pzem.power();
  float e = pzem.energy();

  if (isnan(v) || isnan(a) || isnan(w)) {
    sensorOk = false;
    return;
  }

  sensorOk = true;
  lastSensorOk = millis();
  cv = v; ca = a; cw = w;
  if (!isnan(e)) ce = e;

  if (relayState) {
    stuckCount = 0;

    // Over-current
    if (ca > MAX_CURRENT_A) overCount++; else overCount = 0;
    if (overCount >= TRIP_READS) {
      trip("Over-current: heater switched off");
      return;
    }

    // Voltage out of range
    if (cv < MIN_VOLTAGE || cv > MAX_VOLTAGE) voltCount++; else voltCount = 0;
    if (voltCount >= TRIP_READS) {
      trip(cv > MAX_VOLTAGE ? "Over-voltage: heater switched off"
                            : "Under-voltage: heater switched off");
      return;
    }
  } else {
    overCount = 0;
    voltCount = 0;

    // Stuck relay: current still flows although the relay is OFF
    if (millis() - relayOffSince > 5000 && ca > STUCK_CURRENT_A) stuckCount++;
    else stuckCount = 0;

    if (stuckCount >= TRIP_READS && !faultLatched) {
      trip("Relay stuck ON: switch the heater off at the breaker", true);
    }
  }
}

void checkManualTimeout() {
  if (manualActive && relayState && millis() - manualOnSince >= MANUAL_MAX_MS) {
    setRelay(false);
    manualActive = false;
    Serial.println("Manual ON timeout - relay off");
  }
}

void checkSafety() {
  if (!relayState) return;

  if (millis() - relayOnSince >= MAX_RUN_MS) {
    trip("Max run time reached: heater switched off");
  } else if (REQUIRE_SENSOR && !sensorOk && millis() - lastSensorOk >= SENSOR_LOSS_MS) {
    trip("PZEM sensor lost: heater switched off");
  }
}

void checkSchedule() {
  if (!scheduleEnabled || fault) return;
  if (!clockValid()) return;   // never act on an unset clock

  time_t now = time(nullptr);
  struct tm lt;
  localtime_r(&now, &lt);

  int cur = lt.tm_hour * 60 + lt.tm_min;
  int start = timeToMinutes(onTime);
  int finish = timeToMinutes(offTime);

  bool shouldBeOn;
  if (start < finish)      shouldBeOn = cur >= start && cur < finish;
  else if (start > finish) shouldBeOn = cur >= start || cur < finish;
  else                     shouldBeOn = false;

  if (shouldBeOn != relayState) setRelay(shouldBeOn);
}

// ---------- Setup / loop ----------

void setup() {
  Serial.begin(115200);

  digitalWrite(RELAY_PIN, RELAY_OFF);
  pinMode(RELAY_PIN, OUTPUT);

  pzemSerial.begin(9600);

#if USE_LCD
  Wire.begin(LCD_SDA, LCD_SCL);
  lcd.init();
  lcd.backlight();
  lcdLine(0, "Heater Control");
  lcdLine(1, "Starting...");
#endif

  if (!LittleFS.begin()) {
    Serial.println("LittleFS mount failed, formatting");
    LittleFS.format();
    LittleFS.begin();
  }
  loadConfig();
  scheduleEnabled = savedEnabled;

  WiFi.mode(WIFI_AP);
  WiFi.softAP(ssid, password);

  setenv("TZ", "IST-5:30", 1);
  tzset();

  server.on("/", []() {
    if (!authOk()) return;
    server.sendHeader("Cache-Control", "no-store");
    server.send_P(200, "text/html", webpage);
  });

  server.on("/data", []() {
    if (!authOk()) return;
    time_t now = time(nullptr);
    long epoch = (now >= 1700000000) ? (long)now : 0;

    String json = "{";
    json += "\"ok\":" + String(sensorOk ? "true" : "false") + ",";
    json += "\"voltage\":" + String(cv, 2) + ",";
    json += "\"current\":" + String(ca, 3) + ",";
    json += "\"power\":" + String(cw, 2) + ",";
    json += "\"energy\":" + String(ce, 3) + ",";
    json += "\"relay\":" + String(relayState ? "true" : "false") + ",";
    json += "\"schedule\":" + String(scheduleEnabled ? "true" : "false") + ",";
    json += "\"savedEnabled\":" + String(savedEnabled ? "true" : "false") + ",";
    json += "\"fault\":" + String(fault ? "true" : "false") + ",";
    json += "\"latched\":" + String(faultLatched ? "true" : "false") + ",";
    json += "\"faultMsg\":\"" + faultMsg + "\",";
    json += "\"onTime\":\"" + onTime + "\",";
    json += "\"offTime\":\"" + offTime + "\",";
    json += "\"epoch\":" + String(epoch);
    json += "}";

    server.send(200, "application/json", json);
  });

  server.on("/relay", []() {
    if (!authOk()) return;
    if (!server.hasArg("state")) {
      server.send(400, "text/plain", "Missing state");
      return;
    }

    String state = server.arg("state");

    if (state == "on") {
      if (faultLatched) {
        server.send(423, "text/plain", "Locked: relay fault");
        return;
      }
      fault = false;            // deliberate action clears a trip
      faultMsg = "";
      overCount = 0;
      voltCount = 0;
      scheduleEnabled = false;  // manual override
      manualActive = true;
      manualOnSince = millis();
      setRelay(true);
    } else if (state == "off") {
      scheduleEnabled = false;
      manualActive = false;
      setRelay(false);
    } else {
      server.send(400, "text/plain", "Invalid state");
      return;
    }

    server.send(200, "text/plain", "Relay command accepted");
  });

  server.on("/settime", []() {
    if (!authOk()) return;
    if (!server.hasArg("epoch")) {
      server.send(400, "text/plain", "Missing time");
      return;
    }

    time_t epoch = (time_t)server.arg("epoch").toInt();
    if (epoch < 1700000000) {
      server.send(400, "text/plain", "Invalid time");
      return;
    }

    struct timeval tv;
    tv.tv_sec = epoch;
    tv.tv_usec = 0;
    settimeofday(&tv, nullptr);

    server.send(200, "text/plain", "Time synchronised");
  });

  server.on("/schedule", []() {
    if (!authOk()) return;
    if (!server.hasArg("on") || !server.hasArg("off") || !server.hasArg("enabled")) {
      server.send(400, "text/plain", "Missing settings");
      return;
    }

    String on = server.arg("on");
    String off = server.arg("off");

    if (!validTime(on) || !validTime(off)) {
      server.send(400, "text/plain", "Invalid time format");
      return;
    }

    onTime = on;
    offTime = off;

    // enabled=1/0 switches the timer on/off; any other value only changes the times
    String en = server.arg("enabled");
    if (en == "1" || en == "0") {
      savedEnabled = (en == "1");
      scheduleEnabled = savedEnabled;   // resumes timer after manual override
      manualActive = false;
    }
    saveConfig();

    server.send(200, "text/plain", "Schedule saved");
  });

  // Browser update: open http://192.168.4.1/ota (the heater is switched off first)
  server.on("/ota", []() {
    if (!authOk()) return;
    setRelay(false);
    scheduleEnabled = false;
    manualActive = false;
    if (!otaPageReady) {
      httpUpdater.setup(&server, "/update", "admin", OTA_PASSWORD);
      otaPageReady = true;
    }
    server.sendHeader("Location", "/update");
    server.send(303, "text/plain", "Heater off. Go to /update");
  });

  // Update from the Arduino IDE over Wi-Fi
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);
  ArduinoOTA.onStart([]() {
    setRelay(false);
    Serial.println("OTA start: heater off");
  });
  ArduinoOTA.onEnd([]() { Serial.println("OTA done"); });
  ArduinoOTA.begin();

  server.begin();

  Serial.println();
  Serial.println("PZEM Dashboard Started");
  Serial.print("IP Address: ");
  Serial.println(WiFi.softAPIP());
}

void loop() {
  server.handleClient();
  ArduinoOTA.handle();

  unsigned long ms = millis();

  if (ms - lastPzemRead >= 2000) {
    lastPzemRead = ms;
    readPzem();
  }

#if USE_LCD
  if (ms - lastLcd >= 500) {
    lastLcd = ms;
    updateLcd();
  }
#endif

  if (ms - lastScheduleCheck >= 1000) {
    lastScheduleCheck = ms;
    checkSchedule();
    checkManualTimeout();
    checkSafety();
  }
}
