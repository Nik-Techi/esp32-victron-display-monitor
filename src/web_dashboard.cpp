#include "web_dashboard.h"
#include "victron_ble.h"

#include <ArduinoJson.h>
#include <WiFi.h>

namespace {

WebServer* g_server = nullptr;
AppConfig* g_config = nullptr;
SaveConfigCallback g_onSave = nullptr;

int rssiToPercent(int rssi) {
    if (rssi >= -50) return 100;
    if (rssi <= -100) return 0;
    return (rssi + 100) * 2;
}

String formatUptime(uint64_t ms) {
    uint64_t totalSec = ms / 1000ULL;
    uint32_t days = static_cast<uint32_t>(totalSec / 86400ULL);
    uint32_t hours = static_cast<uint32_t>((totalSec % 86400ULL) / 3600ULL);
    uint32_t mins = static_cast<uint32_t>((totalSec % 3600ULL) / 60ULL);
    uint32_t secs = static_cast<uint32_t>(totalSec % 60ULL);

    char buf[32];
    if (days > 0) {
        snprintf(buf, sizeof(buf), "%ud %02uh %02um", days, hours, mins);
    } else if (hours > 0) {
        snprintf(buf, sizeof(buf), "%uh %02um %02us", hours, mins, secs);
    } else {
        snprintf(buf, sizeof(buf), "%um %02us", mins, secs);
    }
    return String(buf);
}

static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="de">
<head>
  <meta charset="UTF-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1.0" />
  <title>Victron SmartSolar MPPT 75/15</title>
  <style>
    :root {
      --bg: #070a12;
      --surface: #111622;
      --surface-2: #161d2d;
      --border: rgba(255, 255, 255, 0.08);
      --text: #f8fafc;
      --muted: #8b9bb4;
      --blue: #38bdf8;
      --solar: #fbbf24;
      --green: #34d399;
      --red: #f87171;
    }
    * { box-sizing: border-box; margin: 0; padding: 0; }
    body {
      font-family: -apple-system, BlinkMacSystemFont, "Inter", "Segoe UI", Roboto, sans-serif;
      background: radial-gradient(ellipse at 50% -10%, #15223b 0%, var(--bg) 60%);
      color: var(--text);
      min-height: 100vh;
      padding: 18px;
      letter-spacing: -0.01em;
    }
    .container { max-width: 920px; margin: 0 auto; display: flex; flex-direction: column; gap: 14px; }

    header {
      display: flex;
      justify-content: space-between;
      align-items: center;
      flex-wrap: wrap;
      gap: 10px;
      padding: 4px 2px;
    }
    h1 { font-size: 1.35rem; font-weight: 700; letter-spacing: -0.02em; }
    .sub { color: var(--muted); font-size: 0.82rem; margin-top: 3px; }
    .badge {
      display: inline-flex;
      align-items: center;
      gap: 8px;
      padding: 6px 13px;
      border-radius: 999px;
      font-size: 0.8rem;
      font-weight: 600;
      background: var(--surface);
      border: 1px solid var(--border);
    }
    .dot { width: 8px; height: 8px; border-radius: 50%; background: var(--muted); }
    .dot.live { background: var(--green); box-shadow: 0 0 10px var(--green); }
    .dot.wait { background: var(--solar); }

    /* Compact Signal Bar under Header */
    .signal-bar {
      display: grid;
      grid-template-columns: repeat(auto-fit, minmax(220px, 1fr));
      gap: 12px;
      background: var(--surface);
      border: 1px solid var(--border);
      border-radius: 14px;
      padding: 11px 16px;
    }
    .sig-item { display: flex; flex-direction: column; gap: 6px; }
    .sig-head { display: flex; justify-content: space-between; font-size: 0.78rem; color: var(--muted); }
    .sig-head strong { color: var(--text); font-weight: 600; }
    .sig-track { height: 6px; background: #1e293b; border-radius: 999px; overflow: hidden; }
    .sig-fill { height: 100%; width: 0%; border-radius: 999px; transition: width 0.4s ease, background-color 0.4s ease; }

    /* Tesla-style Hero Battery + Energy Flow */
    .hero {
      background: linear-gradient(160deg, var(--surface-2) 0%, var(--surface) 100%);
      border: 1px solid var(--border);
      border-radius: 20px;
      padding: 20px;
      display: grid;
      grid-template-columns: 1fr;
      gap: 18px;
    }
    .flow-row {
      display: grid;
      grid-template-columns: repeat(3, 1fr);
      gap: 12px;
      align-items: center;
      text-align: center;
    }
    @media (max-width: 600px) {
      .flow-row { grid-template-columns: 1fr; }
    }
    .flow-node {
      background: rgba(255, 255, 255, 0.025);
      border: 1px solid var(--border);
      border-radius: 14px;
      padding: 14px 12px;
    }
    .flow-node.solar-active {
      border-color: rgba(251, 191, 36, 0.4);
      box-shadow: 0 0 24px rgba(251, 191, 36, 0.08);
    }
    .flow-title { font-size: 0.74rem; color: var(--muted); text-transform: uppercase; letter-spacing: 0.06em; }
    .flow-val { font-size: 1.75rem; font-weight: 700; margin-top: 6px; font-variant-numeric: tabular-nums; }
    .flow-sub { font-size: 0.8rem; color: var(--muted); margin-top: 4px; }

    .batt-box {
      display: flex;
      flex-direction: column;
      align-items: center;
      gap: 8px;
    }
    .batt-wrap { display: flex; align-items: center; width: 100%; max-width: 240px; }
    .batt-body {
      position: relative;
      flex: 1;
      height: 44px;
      border: 2px solid #475569;
      border-radius: 10px;
      background: #0a0f1c;
      overflow: hidden;
      display: flex;
      align-items: center;
      justify-content: center;
    }
    .batt-fill {
      position: absolute;
      left: 0; top: 0; bottom: 0;
      width: 0%;
      transition: width 0.5s ease, background-color 0.5s ease;
      opacity: 0.9;
    }
    .batt-pct {
      position: relative;
      z-index: 2;
      font-size: 1.15rem;
      font-weight: 800;
      color: #ffffff;
      text-shadow: 0 1px 4px rgba(0,0,0,0.9);
    }
    .batt-cap { width: 6px; height: 18px; background: #475569; border-radius: 0 4px 4px 0; margin-left: 3px; }

    .grid {
      display: grid;
      grid-template-columns: repeat(auto-fit, minmax(195px, 1fr));
      gap: 12px;
    }
    .card {
      background: var(--surface);
      border: 1px solid var(--border);
      border-radius: 16px;
      padding: 16px 18px;
    }
    .label { color: var(--muted); font-size: 0.74rem; text-transform: uppercase; letter-spacing: 0.06em; }
    .value { font-size: 1.7rem; font-weight: 700; margin-top: 7px; font-variant-numeric: tabular-nums; }
    .unit { font-size: 0.9rem; color: var(--muted); font-weight: 500; margin-left: 4px; }
    .subval { font-size: 0.8rem; color: var(--muted); margin-top: 5px; }
    .state-text { font-size: 1.18rem; font-weight: 600; margin-top: 9px; color: var(--blue); }

    .mini-btn {
      background: rgba(255,255,255,0.06);
      color: var(--muted);
      border: 1px solid var(--border);
      border-radius: 6px;
      padding: 2px 8px;
      font-size: 0.7rem;
      cursor: pointer;
      margin-left: 8px;
    }
    .mini-btn:hover { color: var(--text); }

    /* ESP32 System Health Strip */
    .sys-grid {
      display: grid;
      grid-template-columns: repeat(auto-fit, minmax(160px, 1fr));
      gap: 12px;
      background: var(--surface);
      border: 1px solid var(--border);
      border-radius: 16px;
      padding: 14px 18px;
    }
    .sys-item .sys-val { font-size: 1.1rem; font-weight: 700; margin-top: 4px; font-variant-numeric: tabular-nums; }
    .temp-ok { color: var(--green); }
    .temp-warm { color: var(--solar); }
    .temp-hot { color: var(--red); }

    details {
      background: var(--surface);
      border: 1px solid var(--border);
      border-radius: 16px;
      padding: 14px 18px;
    }
    summary { cursor: pointer; font-weight: 600; font-size: 0.9rem; color: var(--muted); }
    summary:hover { color: var(--text); }
    form {
      display: grid;
      grid-template-columns: repeat(auto-fit, minmax(210px, 1fr));
      gap: 12px;
      margin-top: 14px;
    }
    .field label { display: block; font-size: 0.76rem; color: var(--muted); margin-bottom: 5px; }
    .field input {
      width: 100%;
      padding: 9px 11px;
      border-radius: 9px;
      border: 1px solid var(--border);
      background: #0a0f1c;
      color: var(--text);
      font-size: 0.88rem;
    }
    .actions { grid-column: 1 / -1; display: flex; align-items: center; gap: 12px; margin-top: 4px; }
    .save-btn {
      background: var(--blue);
      color: #082f49;
      border: none;
      border-radius: 9px;
      padding: 9px 18px;
      font-weight: 700;
      cursor: pointer;
    }
    #saveMsg { font-size: 0.85rem; color: var(--green); }
    .err { color: var(--red); }
  </style>
</head>
<body>
  <div class="container">
    <header>
      <div>
        <h1>Victron SmartSolar MPPT 75/15</h1>
        <div class="sub" id="netInfo">Verbinde...</div>
      </div>
      <div class="badge">
        <span class="dot wait" id="statusDot"></span>
        <span id="statusBadge">Warte auf BLE...</span>
      </div>
    </header>

    <!-- Signal Status Bar -->
    <div class="signal-bar">
      <div class="sig-item">
        <div class="sig-head">
          <span>Victron BLE Signal</span>
          <strong id="bleSigText">--</strong>
        </div>
        <div class="sig-track"><div class="sig-fill" id="bleSigBar"></div></div>
      </div>
      <div class="sig-item">
        <div class="sig-head">
          <span>WLAN Signal</span>
          <strong id="wifiSigText">--</strong>
        </div>
        <div class="sig-track"><div class="sig-fill" id="wifiSigBar"></div></div>
      </div>
    </div>

    <!-- Tesla-Style Energy Flow & 3S Battery -->
    <section class="hero">
      <div class="flow-row">
        <div class="flow-node" id="solarNode">
          <div class="flow-title">Solar (PV)</div>
          <div class="flow-val" style="color: var(--solar)"><span id="pvPower">--</span> <span class="unit">W</span></div>
          <div class="flow-sub">Erzeugung aktuell</div>
        </div>

        <div class="flow-node batt-box">
          <div class="flow-title">3S Lithium Akku</div>
          <div class="batt-wrap">
            <div class="batt-body">
              <div class="batt-fill" id="battFill"></div>
              <span class="batt-pct" id="battPct">-- %</span>
            </div>
            <div class="batt-cap"></div>
          </div>
          <div class="flow-sub"><strong id="battVoltTop">-- V</strong> &bull; <strong id="battCurrTop">-- A</strong></div>
        </div>

        <div class="flow-node">
          <div class="flow-title">Lastausgang</div>
          <div class="flow-val" style="color: var(--blue)"><span id="loadPower">--</span> <span class="unit">W</span></div>
          <div class="flow-sub"><span id="loadCurr">--</span> A Entnahme</div>
        </div>
      </div>
    </section>

    <!-- Daily Totals & Charger State -->
    <div class="grid">
      <div class="card">
        <div class="label">Tagesertrag (Solar)</div>
        <div class="value"><span id="yieldToday">--</span><span class="unit">Wh</span></div>
      </div>
      <div class="card">
        <div class="label">
          Ausgang heute (Last)
          <button class="mini-btn" onclick="resetLoadWh()">Reset</button>
        </div>
        <div class="value"><span id="loadWhToday">0.0</span><span class="unit">Wh</span></div>
      </div>
      <div class="card">
        <div class="label">Ladestatus</div>
        <div class="state-text" id="chargeState">--</div>
        <div class="subval">Fehler: <span id="errText">--</span></div>
      </div>
      <div class="card">
        <div class="label">BLE Verbindung</div>
        <div class="value"><span id="lastAge">--</span></div>
        <div class="subval">Empfangene Pakete: <strong id="pktCount">0</strong></div>
      </div>
    </div>

    <!-- ESP32-C3 System Diagnostics -->
    <div class="sys-grid">
      <div class="sys-item">
        <div class="label">ESP32 CPU-Temp</div>
        <div class="sys-val" id="cpuTemp">-- °C</div>
      </div>
      <div class="sys-item">
        <div class="label">Laufzeit (Uptime)</div>
        <div class="sys-val" id="uptime">--</div>
      </div>
      <div class="sys-item">
        <div class="label">CPU-Takt</div>
        <div class="sys-val" id="cpuFreq">-- MHz</div>
      </div>
      <div class="sys-item">
        <div class="label">Flash-Auslastung</div>
        <div class="sys-val" id="flashUsage">--</div>
      </div>
    </div>

    <details>
      <summary>Einstellungen (WLAN, Victron BLE &amp; OTA)</summary>
      <form id="cfgForm">
        <div class="field">
          <label for="ssid">WLAN SSID</label>
          <input id="ssid" name="ssid" placeholder="MeinWLAN" />
        </div>
        <div class="field">
          <label for="pass">WLAN Passwort</label>
          <input id="pass" name="pass" type="password" placeholder="••••••••" />
        </div>
        <div class="field">
          <label for="mac">Victron MAC-Adresse</label>
          <input id="mac" name="mac" placeholder="aabbccddeeff" />
        </div>
        <div class="field">
          <label for="key">Victron Encryption Key (32 Hex)</label>
          <input id="key" name="key" placeholder="0123456789abcdef..." />
        </div>
        <div class="actions">
          <button class="save-btn" type="submit">Speichern &amp; Neustarten</button>
          <span id="saveMsg"></span>
        </div>
      </form>
    </details>
  </div>

  <script>
    function sigQuality(pct) {
      if (pct >= 65) return { label: 'Stark', color: '#34d399' };
      if (pct >= 35) return { label: 'Mittel', color: '#fbbf24' };
      if (pct > 0)   return { label: 'Schwach', color: '#f87171' };
      return { label: 'Kein Signal', color: '#64748b' };
    }

    function updateSignalBar(barId, textId, pct, isAp) {
      const bar = document.getElementById(barId);
      const txt = document.getElementById(textId);
      if (isAp) {
        bar.style.width = '100%';
        bar.style.backgroundColor = '#38bdf8';
        txt.textContent = 'AP Aktiv';
        return;
      }
      const q = sigQuality(pct);
      bar.style.width = pct + '%';
      bar.style.backgroundColor = q.color;
      txt.textContent = pct + '% (' + q.label + ')';
    }

    async function refreshData() {
      try {
        const res = await fetch('/api/data');
        const d = await res.json();

        document.getElementById('netInfo').textContent = d.wifiMode + ' • IP: ' + d.ip;
        updateSignalBar('bleSigBar', 'bleSigText', d.valid ? d.bleSignalPct : 0, false);
        updateSignalBar('wifiSigBar', 'wifiSigText', d.wifiSignalPct, d.isAp);

        const dot = document.getElementById('statusDot');
        const badge = document.getElementById('statusBadge');
        if (d.valid && d.ageSec <= 15) {
          dot.className = 'dot live';
          badge.textContent = 'BLE Live';
        } else if (d.valid) {
          dot.className = 'dot wait';
          badge.textContent = 'Signal alt (' + d.ageSec + 's)';
        } else {
          dot.className = 'dot wait';
          badge.textContent = 'Warte auf BLE...';
        }

        const solarNode = document.getElementById('solarNode');
        if (d.solarPower !== null && d.solarPower > 0) {
          solarNode.classList.add('solar-active');
        } else {
          solarNode.classList.remove('solar-active');
        }

        const pct = d.batterySoc;
        const fill = document.getElementById('battFill');
        const pctEl = document.getElementById('battPct');
        if (pct !== null && pct >= 0) {
          fill.style.width = pct + '%';
          fill.style.backgroundColor = pct >= 60 ? '#34d399' : (pct >= 25 ? '#fbbf24' : '#f87171');
          pctEl.textContent = pct + ' %';
        } else {
          fill.style.width = '0%';
          pctEl.textContent = '-- %';
        }

        const vStr = d.batteryVoltage !== null ? d.batteryVoltage.toFixed(2) : '--';
        const iStr = d.batteryCurrent !== null ? d.batteryCurrent.toFixed(1) : '--';
        document.getElementById('battVoltTop').textContent = vStr + ' V';
        document.getElementById('battCurrTop').textContent = iStr + ' A';

        document.getElementById('pvPower').textContent = d.solarPower !== null ? d.solarPower : '--';
        document.getElementById('yieldToday').textContent = d.yieldTodayWh !== null ? d.yieldTodayWh : '--';
        document.getElementById('loadWhToday').textContent = d.loadWhToday !== null ? d.loadWhToday.toFixed(1) : '0.0';
        document.getElementById('loadCurr').textContent = d.loadCurrent !== null ? d.loadCurrent.toFixed(1) : '--';
        document.getElementById('loadPower').textContent = d.loadPowerW !== null ? d.loadPowerW.toFixed(1) : '--';

        document.getElementById('chargeState').textContent = d.stateText || '--';
        document.getElementById('lastAge').textContent = d.valid ? (d.ageSec + ' s') : '--';
        document.getElementById('pktCount').textContent = d.packetCount;

        const errEl = document.getElementById('errText');
        errEl.textContent = d.errorText || 'Kein Fehler';
        errEl.className = (d.chargerError && d.chargerError !== 0 && d.chargerError !== 255) ? 'err' : '';

        // ESP32 System stats
        const tempEl = document.getElementById('cpuTemp');
        if (d.cpuTempC !== null) {
          tempEl.textContent = d.cpuTempC.toFixed(1) + ' °C';
          tempEl.className = 'sys-val ' + (d.cpuTempC < 50 ? 'temp-ok' : (d.cpuTempC < 65 ? 'temp-warm' : 'temp-hot'));
        }
        document.getElementById('uptime').textContent = d.uptime || '--';
        document.getElementById('cpuFreq').textContent = d.cpuFreqMhz + ' MHz';
        document.getElementById('flashUsage').textContent = d.flashUsedPct + '% (' + d.flashUsedKb + ' KB)';
      } catch (e) {
        console.error(e);
      }
    }

    async function resetLoadWh() {
      await fetch('/api/reset-load', { method: 'POST' });
      refreshData();
    }

    async function loadConfig() {
      try {
        const res = await fetch('/api/config');
        const c = await res.json();
        document.getElementById('ssid').value = c.ssid || '';
        document.getElementById('mac').value = c.mac || '';
        document.getElementById('key').value = c.key || '';
      } catch (e) {}
    }

    document.getElementById('cfgForm').addEventListener('submit', async (ev) => {
      ev.preventDefault();
      const body = new URLSearchParams({
        ssid: document.getElementById('ssid').value,
        pass: document.getElementById('pass').value,
        mac: document.getElementById('mac').value,
        key: document.getElementById('key').value
      });
      const res = await fetch('/api/config', { method: 'POST', body });
      if (res.ok) {
        document.getElementById('saveMsg').textContent = 'Gespeichert! ESP32 startet neu...';
      }
    });

    loadConfig();
    refreshData();
    setInterval(refreshData, 2000);
  </script>
</body>
</html>
)rawliteral";

void handleRoot() {
    g_server->send_P(200, "text/html", INDEX_HTML);
}

void handleApiData() {
    VictronData d = victronBleGetData();
    JsonDocument doc;

    doc["valid"] = d.valid;
    doc["packetCount"] = d.packetCount;
    doc["rssi"] = d.rssi;
    doc["bleSignalPct"] = d.valid ? rssiToPercent(d.rssi) : 0;
    doc["ageSec"] = d.valid ? static_cast<uint32_t>((millis() - d.lastUpdateMs) / 1000) : 0;

    if (!isnan(d.batteryVoltage)) {
        doc["batteryVoltage"] = d.batteryVoltage;
        doc["batterySoc"] = victronBatterySoc3S(d.batteryVoltage);
    } else {
        doc["batteryVoltage"] = nullptr;
        doc["batterySoc"] = nullptr;
    }

    if (!isnan(d.batteryCurrent)) doc["batteryCurrent"] = d.batteryCurrent; else doc["batteryCurrent"] = nullptr;
    if (d.solarPower != 0xFFFF)   doc["solarPower"] = d.solarPower;         else doc["solarPower"] = nullptr;
    if (d.yieldTodayWh != 0xFFFF) doc["yieldTodayWh"] = d.yieldTodayWh;     else doc["yieldTodayWh"] = nullptr;

    if (!isnan(d.loadCurrent)) {
        doc["loadCurrent"] = d.loadCurrent;
        doc["loadPowerW"] = !isnan(d.batteryVoltage) ? (d.batteryVoltage * d.loadCurrent) : 0.0f;
    } else {
        doc["loadCurrent"] = nullptr;
        doc["loadPowerW"] = nullptr;
    }
    doc["loadWhToday"] = d.loadWhToday;

    doc["deviceState"] = d.deviceState;
    doc["stateText"] = victronStateToString(d.deviceState);
    doc["chargerError"] = d.chargerError;
    doc["errorText"] = victronErrorToString(d.chargerError);

    // ESP32 system diagnostics
    doc["cpuTempC"] = temperatureRead();
    doc["uptime"] = formatUptime(millis());
    doc["cpuFreqMhz"] = getCpuFrequencyMhz();
    uint32_t sketchSize = ESP.getSketchSize();
    uint32_t totalSlot = sketchSize + ESP.getFreeSketchSpace();
    doc["flashUsedKb"] = sketchSize / 1024;
    doc["flashUsedPct"] = totalSlot > 0 ? static_cast<int>((sketchSize * 100ULL) / totalSlot) : 0;

    bool isAp = (WiFi.getMode() == WIFI_AP || WiFi.status() != WL_CONNECTED);
    doc["isAp"] = isAp;
    if (isAp) {
        doc["wifiMode"] = "AP: ESP32-Victron";
        doc["ip"] = WiFi.softAPIP().toString();
        doc["wifiSignalPct"] = 100;
    } else {
        doc["wifiMode"] = "WLAN: " + WiFi.SSID();
        doc["ip"] = WiFi.localIP().toString();
        doc["wifiSignalPct"] = rssiToPercent(WiFi.RSSI());
    }

    String json;
    serializeJson(doc, json);
    g_server->send(200, "application/json", json);
}

void handleResetLoad() {
    victronResetLoadWh();
    g_server->send(200, "application/json", "{\"ok\":true}");
}

void handleGetConfig() {
    JsonDocument doc;
    doc["ssid"] = g_config->wifiSsid;
    doc["mac"] = g_config->victronMac;
    doc["key"] = g_config->victronKey;
    String json;
    serializeJson(doc, json);
    g_server->send(200, "application/json", json);
}

void handlePostConfig() {
    if (g_server->hasArg("ssid")) g_config->wifiSsid = g_server->arg("ssid");
    if (g_server->hasArg("pass") && g_server->arg("pass").length() > 0) {
        g_config->wifiPass = g_server->arg("pass");
    }
    if (g_server->hasArg("mac")) g_config->victronMac = g_server->arg("mac");
    if (g_server->hasArg("key")) g_config->victronKey = g_server->arg("key");

    if (g_onSave) {
        g_onSave(*g_config);
    }
    g_server->send(200, "application/json", "{\"ok\":true}");
    delay(400);
    ESP.restart();
}

} // namespace

void webDashboardInit(WebServer& server, AppConfig& config, SaveConfigCallback onSave) {
    g_server = &server;
    g_config = &config;
    g_onSave = onSave;

    server.on("/", HTTP_GET, handleRoot);
    server.on("/api/data", HTTP_GET, handleApiData);
    server.on("/api/reset-load", HTTP_POST, handleResetLoad);
    server.on("/api/config", HTTP_GET, handleGetConfig);
    server.on("/api/config", HTTP_POST, handlePostConfig);
    server.onNotFound(handleRoot);
    server.begin();
}
