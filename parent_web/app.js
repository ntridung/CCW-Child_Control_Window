'use strict';
const CAT = { study: 'Học tập', leisure: 'Giải trí', game: 'Game' };
const CAT_COLOR = { study: '#10b981', leisure: '#f59e0b', game: '#ef4444' };
const WEB_LABEL = { adult: 'Người lớn', gambling: 'Cờ bạc', social: 'Mạng xã hội', webgame: 'Game web' };
const $ = (id) => document.getElementById(id);
const esc = (s) => String(s ?? '').replace(/[&<>"']/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
let KEY = sessionStorage.getItem('nbdh_key') || '';
let currentTab = 'dashboard', weekChart = null, pieChart = null, editingRule = null, lastPending = -1;

async function api(path, method = 'GET', body) {
  const r = await fetch(path, { method, headers: { 'X-Api-Key': KEY, 'Content-Type': 'application/json' },
    body: body === undefined ? undefined : JSON.stringify(body) });
  if (r.status === 401 || r.status === 403) { showLogin(); throw new Error('auth'); }
  if (!r.ok) { let m = ''; try { m = (await r.json()).detail; } catch (e) {} throw new Error(m || r.statusText); }
  return r.json();
}
function showLogin(err) { $('login').classList.remove('hidden'); $('loginErr').classList.toggle('hidden', !err); }
$('loginBtn').onclick = async () => {
  KEY = $('keyInput').value.trim();
  try { await api('/api/dashboard'); sessionStorage.setItem('nbdh_key', KEY); $('login').classList.add('hidden'); refresh(); }
  catch (e) { showLogin(true); }
};
$('keyInput').addEventListener('keydown', (e) => { if (e.key === 'Enter') $('loginBtn').click(); });

function showTab(name) {
  currentTab = name;
  document.querySelectorAll('main > section').forEach((s) => s.classList.toggle('hidden', s.id !== 'tab-' + name));
  document.querySelectorAll('#tabs .tab').forEach((b) => b.classList.toggle('active', b.dataset.tab === name));
  refresh(true);
}
document.querySelectorAll('#tabs .tab').forEach((b) => (b.onclick = () => showTab(b.dataset.tab)));

const fmtMin = (m) => (m == null ? '∞' : Math.round(m) + ' phút');

async function loadDashboard() {
  const d = await api('/api/dashboard');
  $('dUsed').textContent = fmtMin(d.usedMin);
  $('dLimit').textContent = d.dailyLimitMin ? `/ hạn mức ${d.effectiveLimitMin} phút` + (d.bonusMin ? ` (+${d.bonusMin} thưởng)` : '') : 'Không giới hạn';
  $('dBar').style.width = d.effectiveLimitMin ? Math.min(100, (d.usedMin * 100) / d.effectiveLimitMin) + '%' : '0%';
  $('dLeisure').textContent = d.leisureRemainingMin == null ? 'Không giới hạn' : fmtMin(d.leisureRemainingMin);
  $('dLeisureSub').textContent = `Đã dùng ${fmtMin(d.leisureUsedMin)} / ${d.leisureLimitMin || '∞'} phút`;
  $('dPending').textContent = d.pendingRequests;
  $('dSchedule').textContent = d.schedule.inWindow ? '🟢 Được dùng máy' : '🔴 Ngoài khung giờ';
  $('dScheduleSub').textContent = `${d.schedule.start}h – ${d.schedule.end}h (bây giờ ${d.schedule.nowHour}h)`;
  setBadge(d.pendingRequests);
  if (!weekChart) {
    weekChart = new Chart($('weekChart'), { type: 'bar',
      data: { labels: d.weekly.labels, datasets: [{ label: 'Phút', data: d.weekly.minutes, backgroundColor: '#6366f1', borderRadius: 6 }] },
      options: { maintainAspectRatio: false, plugins: { legend: { display: false } }, scales: { y: { beginAtZero: true } } } });
  } else { weekChart.data.datasets[0].data = d.weekly.minutes; weekChart.update(); }
}

function setBadge(n) {
  const b = $('badge'); b.textContent = n; b.classList.toggle('hidden', !n);
  document.title = (n ? `(${n}) ` : '') + 'Người Bạn Đồng Hành - Phụ huynh';
}

/* ---- Ứng dụng ---- */
function resetRuleForm() {
  editingRule = null; $('ruleFormTitle').textContent = 'Thêm luật ứng dụng'; $('ruleCancel').classList.add('hidden');
  $('rName').value = ''; $('rSha').value = ''; $('rCat').value = ''; $('rStart').value = 0; $('rEnd').value = 24;
  $('rBlocked').checked = false; $('rSig').checked = false; $('rEnabled').checked = true;
}
const ruleBody = (r) => ({ appName: r.appName, sha256: r.sha256, isBlocked: r.isBlocked, startHour: r.startHour,
  endHour: r.endHour, requireValidSignature: r.requireValidSignature, category: r.category, enabled: r.enabled });
let rulesCache = [];
async function loadRules() {
  rulesCache = await api('/api/rules');
  $('ruleEmpty').classList.toggle('hidden', rulesCache.length > 0);
  $('ruleRows').innerHTML = rulesCache.map((r) => `<tr class="border-b">
    <td class="py-2 font-medium">${esc(r.appName) || '<i class="text-slate-400">(theo hash)</i>'}</td>
    <td class="font-mono text-xs">${esc(r.sha256.slice(0, 12))}${r.sha256 ? '…' : ''}</td>
    <td>${esc(CAT[r.category] || '—')}</td><td>${r.startHour}h–${r.endHour}h</td>
    <td>${r.requireValidSignature ? '✔ bắt buộc' : '—'}</td>
    <td><input type="checkbox" data-id="${r.id}" data-f="isBlocked" ${r.isBlocked ? 'checked' : ''}></td>
    <td><input type="checkbox" data-id="${r.id}" data-f="enabled" ${r.enabled ? 'checked' : ''}></td>
    <td class="whitespace-nowrap"><button class="text-indigo-600 underline mr-2" data-edit="${r.id}">Sửa</button>
      <button class="text-red-600 underline" data-del="${r.id}">Xóa</button></td></tr>`).join('');
}
$('ruleRows').addEventListener('change', async (e) => {
  const id = e.target.dataset.id; if (!id) return;
  const r = rulesCache.find((x) => x.id == id); r[e.target.dataset.f] = e.target.checked;
  await api('/api/rules/' + id, 'PUT', ruleBody(r)); loadRules();
});
$('ruleRows').addEventListener('click', async (e) => {
  if (e.target.dataset.del) { if (confirm('Xóa luật này?')) { await api('/api/rules/' + e.target.dataset.del, 'DELETE'); loadRules(); } }
  if (e.target.dataset.edit) {
    const r = rulesCache.find((x) => x.id == e.target.dataset.edit); editingRule = r.id;
    $('ruleFormTitle').textContent = 'Sửa luật #' + r.id; $('ruleCancel').classList.remove('hidden');
    $('rName').value = r.appName; $('rSha').value = r.sha256; $('rCat').value = r.category; $('rStart').value = r.startHour;
    $('rEnd').value = r.endHour; $('rBlocked').checked = r.isBlocked; $('rSig').checked = r.requireValidSignature;
    $('rEnabled').checked = r.enabled; window.scrollTo({ top: 0, behavior: 'smooth' });
  }
});
$('ruleCancel').onclick = resetRuleForm;
$('ruleSave').onclick = async () => {
  const body = { appName: $('rName').value.trim(), sha256: $('rSha').value.trim(), isBlocked: $('rBlocked').checked,
    startHour: +$('rStart').value, endHour: +$('rEnd').value, requireValidSignature: $('rSig').checked,
    category: $('rCat').value, enabled: $('rEnabled').checked };
  try {
    if (editingRule) await api('/api/rules/' + editingRule, 'PUT', body); else await api('/api/rules', 'POST', body);
    resetRuleForm(); loadRules();
  } catch (e) { alert('Lỗi: ' + e.message); }
};

/* ---- Lọc web ---- */
async function loadWeb() {
  const w = await api('/api/webfilter');
  $('webCats').innerHTML = Object.keys(w.categories).map((k) => `<label class="flex items-center gap-2">
    <input type="checkbox" data-cat="${k}" ${w.categories[k] ? 'checked' : ''}> <span class="font-medium">${WEB_LABEL[k] || k}</span>
    <span class="text-xs text-slate-500">(${w.domainCounts[k]} tên miền)</span></label>`).join('');
  $('safeSearch').checked = w.safeSearch;
}
$('webSave').onclick = async () => {
  const categories = {}; document.querySelectorAll('[data-cat]').forEach((c) => (categories[c.dataset.cat] = c.checked));
  await api('/api/webfilter', 'PUT', { categories, safeSearch: $('safeSearch').checked });
  $('webMsg').textContent = '✔ Đã lưu - máy trẻ cập nhật trong ~3 giây'; setTimeout(() => ($('webMsg').textContent = ''), 4000);
};

/* ---- Yêu cầu ---- */
const fmtTime = (t) => new Date(t * 1000).toLocaleTimeString('vi-VN');
async function loadRequests() {
  const list = await api('/api/requests');
  const pend = list.filter((r) => r.status === 'pending').length; setBadge(pend);
  if (lastPending >= 0 && pend > lastPending) { $('liveDot').textContent = '🔔 Có yêu cầu mới!'; }
  lastPending = pend;
  $('reqList').innerHTML = list.length ? list.map((r) => {
    const what = r.type === 'time' ? `xin thêm <b>${r.minutes} phút</b> sử dụng máy` : `xin mở ứng dụng <b>${esc(r.appName || r.sha256.slice(0, 12))}</b>`;
    const st = { pending: '', approved: '<span class="text-green-700 font-semibold">✔ Đã duyệt</span>', denied: '<span class="text-red-600 font-semibold">✖ Đã từ chối</span>' }[r.status];
    return `<div class="card ${r.status === 'pending' ? 'border-l-4 border-amber-400' : 'opacity-75'}">
      <div class="flex flex-wrap items-center gap-2"><span class="text-sm text-slate-500">${fmtTime(r.createdAt)}</span><span>Con ${what}</span>
      <span class="ml-auto">${st}</span></div>
      <p class="mt-1 text-slate-700">“${esc(r.reason) || '(không ghi lý do)'}”</p>
      ${r.status === 'pending' ? `<div class="mt-2 flex gap-2"><button class="btn bg-green-600" data-act="approve" data-id="${r.id}">Duyệt</button>
      <button class="btn bg-red-600" data-act="deny" data-id="${r.id}">Từ chối</button></div>` : ''}</div>`;
  }).join('') : '<p class="text-slate-500">Chưa có yêu cầu nào.</p>';
}
$('reqList').addEventListener('click', async (e) => {
  const id = e.target.dataset.id; if (!id) return;
  try { await api(`/api/requests/${id}/${e.target.dataset.act}`, 'POST'); } catch (err) { alert(err.message); }
  loadRequests();
});

/* ---- Báo cáo ---- */
async function loadReports() {
  const r = await api('/api/reports?days=' + $('repDays').value);
  const max = Math.max(1, ...r.topApps.map((a) => a.minutes));
  $('topApps').innerHTML = r.topApps.length ? r.topApps.map((a) => `<li><div class="flex justify-between"><span>${esc(a.app)}
    <span class="text-xs text-slate-500">(${esc(CAT[a.category] || a.category)})</span></span><span>${a.minutes} phút</span></div>
    <div class="h-2 bg-slate-200 rounded"><div class="h-2 rounded" style="width:${(a.minutes * 100) / max}%;background:${CAT_COLOR[a.category] || '#6366f1'}"></div></div></li>`).join('')
    : '<li class="text-slate-500">Chưa có dữ liệu.</li>';
  const data = { labels: r.categories.map((c) => `${CAT[c.category]} (${c.percent}%)`), datasets: [{ data: r.categories.map((c) => c.minutes),
    backgroundColor: r.categories.map((c) => CAT_COLOR[c.category]) }] };
  if (!pieChart) pieChart = new Chart($('pieChart'), { type: 'doughnut', data, options: { maintainAspectRatio: false } });
  else { pieChart.data = data; pieChart.update(); }
}
$('repDays').onchange = loadReports;

/* ---- Cài đặt ---- */
async function loadSettings() {
  const s = await api('/api/settings');
  $('sDaily').value = s.dailyLimitMin; $('sLeisure').value = s.leisureLimitMin; $('sStart').value = s.allowedStart; $('sEnd').value = s.allowedEnd;
}
$('setSave').onclick = async () => {
  try {
    await api('/api/settings', 'PUT', { dailyLimitMin: +$('sDaily').value, leisureLimitMin: +$('sLeisure').value,
      allowedStart: +$('sStart').value, allowedEnd: +$('sEnd').value });
    $('setMsg').textContent = '✔ Đã lưu'; setTimeout(() => ($('setMsg').textContent = ''), 3000);
  } catch (e) { alert('Lỗi: ' + e.message); }
};

/* ---- Vòng lặp làm mới ---- */
const loaders = { dashboard: loadDashboard, apps: loadRules, web: loadWeb, requests: loadRequests, reports: loadReports, settings: loadSettings };
async function refresh(force) {
  if (!KEY) return showLogin();
  try {
    if (force) await loaders[currentTab]();
    else if (currentTab === 'dashboard' || currentTab === 'requests') await loaders[currentTab]();
    if (currentTab !== 'requests') { // luôn cập nhật số yêu cầu chờ duyệt
      const p = await api('/api/requests?status=pending');
      if (lastPending >= 0 && p.length > lastPending) $('liveDot').textContent = '🔔 Có yêu cầu mới!';
      lastPending = p.length; setBadge(p.length);
    }
    if (!$('liveDot').textContent.startsWith('🔔')) $('liveDot').textContent = '● trực tiếp ' + new Date().toLocaleTimeString('vi-VN');
  } catch (e) { if (e.message !== 'auth') $('liveDot').textContent = '⚠ mất kết nối server'; }
}
setInterval(() => refresh(false), 3000);
setInterval(() => { if ($('liveDot').textContent.startsWith('🔔')) $('liveDot').textContent = '● trực tiếp'; }, 8000);
showTab('dashboard');
