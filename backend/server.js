require("dotenv").config({ path: require("path").join(__dirname, "..", ".env") });
const express = require("express");
const path = require("path");
const fs = require("fs");
const Database = require("better-sqlite3");

const app = express();
app.use(express.json({ limit: "32kb" }));
app.use(express.static(path.join(__dirname, "public")));

const PORT = Number(process.env.PORT || 3000);
const DEVICE_ID = process.env.DEVICE_ID || "smart-feeder-01";
const DEVICE_API_KEY = process.env.DEVICE_API_KEY || "change-this-device-key";
const BOT_TOKEN = process.env.TELEGRAM_BOT_TOKEN || "";
const CHAT_ID = process.env.TELEGRAM_CHAT_ID || "";

const dataDir = path.join(__dirname, "..", "data");
fs.mkdirSync(dataDir, { recursive: true });
const db = new Database(path.join(dataDir, "smart-feeder.db"));
db.pragma("journal_mode = WAL");
db.exec(`
CREATE TABLE IF NOT EXISTS settings (
  id INTEGER PRIMARY KEY CHECK(id=1),
  schedule1 TEXT NOT NULL DEFAULT '08:00',
  schedule2 TEXT NOT NULL DEFAULT '17:00',
  open_angle INTEGER NOT NULL DEFAULT 120,
  closed_angle INTEGER NOT NULL DEFAULT 90,
  feed_duration_ms INTEGER NOT NULL DEFAULT 1000,
  food_threshold_cm REAL NOT NULL DEFAULT 15,
  wait_pet_minutes INTEGER NOT NULL DEFAULT 30
);
INSERT OR IGNORE INTO settings (id) VALUES (1);

CREATE TABLE IF NOT EXISTS telemetry (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  device_id TEXT NOT NULL,
  received_at TEXT NOT NULL,
  rtc_time TEXT,
  pet_detected INTEGER,
  distance_cm REAL,
  food_available INTEGER,
  feeding INTEGER,
  wifi_rssi INTEGER
);
CREATE TABLE IF NOT EXISTS feed_logs (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  created_at TEXT NOT NULL,
  source TEXT NOT NULL,
  status TEXT NOT NULL,
  note TEXT
);
CREATE TABLE IF NOT EXISTS commands (
  id INTEGER PRIMARY KEY AUTOINCREMENT,
  type TEXT NOT NULL,
  status TEXT NOT NULL DEFAULT 'pending',
  created_at TEXT NOT NULL,
  completed_at TEXT
);
`);

const q = {
  settings: db.prepare("SELECT * FROM settings WHERE id=1"),
  updateSettings: db.prepare(`UPDATE settings SET schedule1=@schedule1, schedule2=@schedule2,
    open_angle=@open_angle, closed_angle=@closed_angle, feed_duration_ms=@feed_duration_ms,
    food_threshold_cm=@food_threshold_cm, wait_pet_minutes=@wait_pet_minutes WHERE id=1`),
  telemetry: db.prepare(`INSERT INTO telemetry
    (device_id, received_at, rtc_time, pet_detected, distance_cm, food_available, feeding, wifi_rssi)
    VALUES (@device_id,@received_at,@rtc_time,@pet_detected,@distance_cm,@food_available,@feeding,@wifi_rssi)`),
  latest: db.prepare("SELECT * FROM telemetry ORDER BY id DESC LIMIT 1"),
  logs: db.prepare("SELECT * FROM feed_logs ORDER BY id DESC LIMIT 30"),
  addLog: db.prepare("INSERT INTO feed_logs (created_at,source,status,note) VALUES (?,?,?,?)"),
  pending: db.prepare("SELECT * FROM commands WHERE status='pending' ORDER BY id ASC LIMIT 1"),
  addCommand: db.prepare("INSERT INTO commands (type,status,created_at) VALUES (?,'pending',?)"),
  finishCommand: db.prepare("UPDATE commands SET status=?, completed_at=? WHERE id=?")
};

async function telegram(message) {
  if (!BOT_TOKEN || !CHAT_ID) return;
  try {
    await fetch(`https://api.telegram.org/bot${BOT_TOKEN}/sendMessage`, {
      method: "POST",
      headers: { "content-type": "application/json" },
      body: JSON.stringify({ chat_id: CHAT_ID, text: message })
    });
  } catch (e) {
    console.error("Telegram error:", e.message);
  }
}

function deviceAuth(req, res, next) {
  const id = req.headers["x-device-id"] || req.body?.deviceId || req.query.deviceId;
  const key = req.headers["x-device-key"] || req.body?.apiKey || req.query.apiKey;
  if (id !== DEVICE_ID || key !== DEVICE_API_KEY) {
    return res.status(401).json({ error: "Unauthorized device" });
  }
  next();
}

function validTime(s) { return typeof s === "string" && /^([01]\d|2[0-3]):[0-5]\d$/.test(s); }

app.get("/api/health", (_req, res) => res.json({ ok: true, service: "smart-pet-feeder" }));

app.get("/api/dashboard", (_req, res) => {
  res.json({
    settings: q.settings.get(),
    latest: q.latest.get() || null,
    logs: q.logs.all(),
    pendingCommands: db.prepare("SELECT COUNT(*) AS count FROM commands WHERE status='pending'").get().count
  });
});

app.put("/api/settings", (req, res) => {
  const s = req.body || {};
  if (!validTime(s.schedule1) || !validTime(s.schedule2)) {
    return res.status(400).json({ error: "Format jadwal harus HH:MM." });
  }
  const open = Number(s.open_angle), closed = Number(s.closed_angle);
  const duration = Number(s.feed_duration_ms), threshold = Number(s.food_threshold_cm);
  const wait = Number(s.wait_pet_minutes);
  if (![open, closed].every(v => Number.isInteger(v) && v >= 0 && v <= 180) ||
      !Number.isInteger(duration) || duration < 200 || duration > 10000 ||
      !Number.isFinite(threshold) || threshold < 2 || threshold > 400 ||
      !Number.isInteger(wait) || wait < 1 || wait > 180) {
    return res.status(400).json({ error: "Nilai pengaturan di luar batas." });
  }
  q.updateSettings.run({
    schedule1: s.schedule1, schedule2: s.schedule2,
    open_angle: open, closed_angle: closed, feed_duration_ms: duration,
    food_threshold_cm: threshold, wait_pet_minutes: wait
  });
  res.json({ ok: true, settings: q.settings.get() });
});

app.post("/api/feed/manual", (_req, res) => {
  const info = q.addCommand.run("manual_feed", new Date().toISOString());
  q.addLog.run(new Date().toISOString(), "dashboard", "requested", `Perintah manual #${info.lastInsertRowid}`);
  telegram("🐾 Smart Pet Feeder: permintaan pemberian pakan manual dikirim dari dashboard.");
  res.json({ ok: true, commandId: info.lastInsertRowid, message: "Perintah dikirim ke perangkat." });
});

app.get("/api/device/config", deviceAuth, (_req, res) => {
  const s = q.settings.get();
  res.json({
    schedule1: s.schedule1, schedule2: s.schedule2,
    openAngle: s.open_angle, closedAngle: s.closed_angle,
    feedDurationMs: s.feed_duration_ms, foodThresholdCm: s.food_threshold_cm,
    waitPetMinutes: s.wait_pet_minutes
  });
});

app.get("/api/device/poll", deviceAuth, (_req, res) => {
  const command = q.pending.get();
  res.json({ command: command ? { id: command.id, type: command.type } : null });
});

app.post("/api/device/telemetry", deviceAuth, (req, res) => {
  const b = req.body || {};
  q.telemetry.run({
    device_id: DEVICE_ID, received_at: new Date().toISOString(),
    rtc_time: String(b.rtcTime || ""), pet_detected: b.petDetected ? 1 : 0,
    distance_cm: Number.isFinite(Number(b.distanceCm)) ? Number(b.distanceCm) : null,
    food_available: b.foodAvailable ? 1 : 0, feeding: b.feeding ? 1 : 0,
    wifi_rssi: Number.isFinite(Number(b.wifiRssi)) ? Number(b.wifiRssi) : null
  });
  res.json({ ok: true });
});

app.post("/api/device/command-result", deviceAuth, (req, res) => {
  const id = Number(req.body?.id);
  const status = req.body?.status === "completed" ? "completed" : "rejected";
  if (!Number.isInteger(id)) return res.status(400).json({ error: "Invalid command id" });
  q.finishCommand.run(status, new Date().toISOString(), id);
  q.addLog.run(new Date().toISOString(), "dashboard", status, req.body?.note || `Perintah #${id}`);
  telegram(status === "completed"
    ? "🍽️ Smart Pet Feeder: pemberian pakan manual selesai."
    : "⚠️ Smart Pet Feeder: perintah manual tidak dapat dijalankan (pakan kosong atau sensor gagal).");
  res.json({ ok: true });
});

app.post("/api/device/event", deviceAuth, (req, res) => {
  const type = String(req.body?.type || "event");
  const note = String(req.body?.note || type).slice(0, 250);
  q.addLog.run(new Date().toISOString(), "automatic", type, note);
  if (type === "feeding_started") telegram("🐾 Smart Pet Feeder: proses pemberian pakan otomatis dimulai.");
  if (type === "feeding_completed") telegram("✅ Smart Pet Feeder: pemberian pakan otomatis selesai.");
  if (type === "food_unavailable") telegram("⚠️ Smart Pet Feeder: pakan kosong atau pembacaan sensor tidak valid.");
  res.json({ ok: true });
});

app.get("*", (_req, res) => res.sendFile(path.join(__dirname, "public", "index.html")));

app.listen(PORT, "0.0.0.0", () => {
  console.log(`Smart Pet Feeder berjalan di http://localhost:${PORT}`);
  console.log(`Device ID: ${DEVICE_ID}`);
});
