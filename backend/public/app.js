
const $ = id => document.getElementById(id);
const fmt = value => value ? new Date(value).toLocaleString("id-ID") : "-";
let settingsEditing = false;

async function api(url, options={}) {
  const response = await fetch(url, { headers: {"Content-Type":"application/json"}, ...options });
  const data = await response.json().catch(()=>({}));
  if (!response.ok) throw new Error(data.error || "Permintaan gagal");
  return data;
}

function setSettings(s) {
  $("schedule1").value=s.schedule1; $("schedule2").value=s.schedule2;
  $("closedAngle").value=90; $("openAngle").value=5;
  $("feedDuration").value=s.feed_duration_ms; $("threshold").value=s.food_threshold_cm;
  $("waitMinutes").value=s.wait_pet_minutes;
}

function renderLogs(logs) {
  $("logs").innerHTML = logs.length ? logs.map(x=>`<tr><td>${fmt(x.created_at)}</td><td>${x.source}</td><td>${x.status}</td><td>${escapeHtml(x.note||"")}</td></tr>`).join("") : '<tr><td colspan="4">Belum ada riwayat.</td></tr>';
}

function escapeHtml(s) {
  return String(s).replace(/[&<>"']/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[c]));
}

async function refresh() {
  try {
    const d=await api("/api/dashboard");
    const t=d.latest;
    const online=t && (Date.now()-new Date(t.received_at).getTime()<30000);
    $("connection").textContent=online?"Perangkat online":"Perangkat offline";
    $("connection").className="pill "+(online?"online":"offline");
    $("deviceStatus").textContent=online?(t.feeding?"Sedang memberi pakan":"Terhubung"):"Tidak terhubung";
    $("lastSeen").textContent=t?"Data diterima "+fmt(t.received_at):"Belum ada data perangkat";
    $("petStatus").textContent=t?(t.pet_detected?"Terdeteksi":"Tidak terdeteksi"):"-";
    $("distance").textContent=t && t.distance_cm!==null?Number(t.distance_cm).toFixed(1)+" cm":"-";
    $("foodStatus").textContent=t?(t.food_available?"Tersedia":"Kosong / tidak terbaca"):"-";
    if (!settingsEditing) setSettings(d.settings);
    renderLogs(d.logs);
  } catch(e) {
    $("connection").textContent="Backend tidak tersedia";
    $("connection").className="pill offline";
  }
}

$("feedBtn").addEventListener("click",async()=>{
  $("feedBtn").disabled=true; $("actionMessage").textContent="Mengirim perintah...";
  try {
    const r=await api("/api/feed/manual",{method:"POST",body:"{}"});
    $("actionMessage").textContent=r.message;
  } catch(e) {
    $("actionMessage").textContent=e.message;
  } finally {
    $("feedBtn").disabled=false; setTimeout(refresh,1200);
  }
});

$("settingsForm").addEventListener("input",()=>settingsEditing=true);

$("settingsForm").addEventListener("submit",async e=>{
  e.preventDefault();
  const body={
    schedule1:$("schedule1").value,schedule2:$("schedule2").value,
    closed_angle:90,open_angle:5,
    feed_duration_ms:Number($("feedDuration").value),
    food_threshold_cm:Number($("threshold").value),
    wait_pet_minutes:Number($("waitMinutes").value)
  };
  try {
    await api("/api/settings",{method:"PUT",body:JSON.stringify(body)});
    settingsEditing=false;
    $("settingsMessage").textContent="Pengaturan tersimpan.";
    refresh();
  } catch(err) {
    $("settingsMessage").textContent=err.message;
  }
});

$("refreshBtn").addEventListener("click",refresh);
refresh(); setInterval(refresh,5000);