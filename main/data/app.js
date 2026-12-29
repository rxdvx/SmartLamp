/* ---------- Утилиты ---------- */
function pad(n) { return String(n).padStart(2, '0'); }
function fmtHM(h, m) { return pad(h) + ':' + pad(m); }
function mod24(h) { return ((h % 24) + 24) % 24; }

/* ---------- Splash ---------- */
const splashEl    = document.getElementById('splash');
const splashStart = Date.now();
let   dataReady   = false;

function tryHideSplash() {
  const elapsed = Date.now() - splashStart;
  if ((dataReady && elapsed >= 700) || elapsed >= 1500) {
    if (splashEl) {
      splashEl.classList.add('fade');
      setTimeout(() => splashEl.remove(), 400);
    }
    return;
  }
  setTimeout(tryHideSplash, 100);
}

/* ---------- Pending-защита от race condition ---------- */
const pending = {};
function setPending(field, value, ms) {
  pending[field] = { value: value, until: Date.now() + (ms || 1500) };
}
function shouldApply(field, serverValue) {
  const p = pending[field];
  if (!p) return true;
  if (Date.now() > p.until) { delete pending[field]; return true; }
  if (p.value === serverValue) { delete pending[field]; return true; }
  return false;
}

/* ---------- Темы ---------- */
const THEMES = [
  { id: 'dark',      name: 'Тёмная',       dark: true  },
  { id: 'light',     name: 'Светлая',      dark: false },
  { id: 'flipper',   name: 'Flipper Zero', dark: true  },
  { id: 'watchdogs', name: 'Watch Dogs',   dark: true  },
  { id: 'terminal',  name: 'Терминал',     dark: true  },
  { id: 'amber',     name: 'Янтарный',     dark: true  },
];

const SUN_SVG  = '<svg width="22" height="22" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M4.93 4.93l1.41 1.41M17.66 17.66l1.41 1.41M2 12h2M20 12h2M6.34 17.66l-1.41 1.41M19.07 4.93l-1.41 1.41"/></svg>';
const MOON_SVG = '<svg width="22" height="22" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M21 12.79A9 9 0 1 1 11.21 3 7 7 0 0 0 21 12.79z"/></svg>';

const themeBtn = document.getElementById('theme-btn');
const selTheme = document.getElementById('sel-theme');
let currentTheme = localStorage.getItem('lamp_theme') || 'dark';

function isDarkTheme(id) {
  const t = THEMES.find(x => x.id === id);
  return t ? t.dark : true;
}

function applyTheme(id, sync) {
  document.documentElement.setAttribute('data-theme', id);
  currentTheme = id;
  localStorage.setItem('lamp_theme', id);
  if (selTheme) selTheme.value = id;
  if (themeBtn) themeBtn.innerHTML = isDarkTheme(id) ? SUN_SVG : MOON_SVG;
  if (sync) {
    setPending('theme', id, 2000);
    fetch('/api/set', { method: 'POST', body: 'theme=' + encodeURIComponent(id) }).catch(() => {});
  }
}

if (themeBtn) themeBtn.addEventListener('click', () => applyTheme(isDarkTheme(currentTheme) ? 'light' : 'dark', true));
if (selTheme) selTheme.addEventListener('change', (e) => applyTheme(e.target.value, true));

/* ---------- Навигация ---------- */
document.querySelectorAll('[data-go]').forEach(el => {
  el.addEventListener('click', (e) => {
    e.preventDefault();
    const target = el.dataset.go;
    document.querySelectorAll('.screen').forEach(s => s.classList.remove('active'));
    document.getElementById('screen-' + target).classList.add('active');
    /* пока экран скрыт, scrollTop не применяется - прокручиваем барабаны заново */
    if (target === 'dawn') [drAlarmH, drAlarmM].forEach(d => d.setValue(d.getValue()));
    if (target === 'dusk') [drSleepH, drSleepM].forEach(d => d.setValue(d.getValue()));
    window.scrollTo({ top: 0, behavior: 'instant' });
  });
});

/* ---------- Барабаны ---------- */
function makeDrum(el, min, max, initial, onChange) {
  el.innerHTML = '';
  for (let i = min; i <= max; i++) {
    const d = document.createElement('div');
    d.className = 'drum-item';
    d.textContent = pad(i);
    d.dataset.value = i;
    el.appendChild(d);
  }
  let current = initial;
  function update() {
    for (const c of el.children) {
      c.classList.toggle('selected', +c.dataset.value === current);
    }
  }
  let t = null;
  el.addEventListener('scroll', () => {
    clearTimeout(t);
    t = setTimeout(() => {
      const idx = Math.round(el.scrollTop / 40);
      const item = el.children[idx];
      if (item) {
        const v = +item.dataset.value;
        if (v !== current) { current = v; update(); if (onChange) onChange(); }
      }
    }, 120);
  });
  const obj = {
    getValue: () => current,
    setValue: (v) => {
      v = Math.max(min, Math.min(max, v));
      current = v;
      el.scrollTop = v * 40;
      update();
    }
  };
  for (const c of el.children) {
    c.addEventListener('click', () => { obj.setValue(+c.dataset.value); if (onChange) onChange(); });
  }
  obj.setValue(initial);
  return obj;
}

let saveTimer = null;
function scheduleSave() {
  clearTimeout(saveTimer);
  saveTimer = setTimeout(() => doSave(), 300);
}

const drAlarmH = makeDrum(document.getElementById('dr-alarm-h'), 0, 23, 6, scheduleSave);
const drAlarmM = makeDrum(document.getElementById('dr-alarm-m'), 0, 59, 0, scheduleSave);
const drSleepH = makeDrum(document.getElementById('dr-sleep-h'), 0, 23, 23, scheduleSave);
const drSleepM = makeDrum(document.getElementById('dr-sleep-m'), 0, 59, 0, scheduleSave);

/* ---------- Ссылки ---------- */
const $ = (id) => document.getElementById(id);

const timeNowEl      = $('time-now');
const stateNowEl     = $('state-now');
const stateDotEl     = $('state-dot');
const alarmBadge     = $('alarm-badge');
const dawnInfo       = $('dawn-info');
const duskInfo       = $('dusk-info');
const sceneDawnSub   = $('scene-dawn-sub');
const sceneDuskSub   = $('scene-dusk-sub');
const settingsTime   = $('settings-time');
const settingsRtc    = $('settings-rtc');
const wifiBanner     = $('wifi-banner');
const wifiStatusLine = $('wifi-status-line');

const stateNames = {
  BOOT: 'Загрузка…', IDLE: 'Ожидание', DAWN: 'Рассвет идёт',
  DUSK: 'Закат идёт', RING: 'Пробуждение', MANUAL: 'Ручной режим',
  NEED_SYNC: 'Нужна синхронизация'
};

function stateDotClass(state) {
  if (state === 'DAWN' || state === 'DUSK' || state === 'RING') return 'state-dot on';
  if (state === 'MANUAL') return 'state-dot manual';
  if (state === 'NEED_SYNC') return 'state-dot warn';
  return 'state-dot';
}

/* ---------- Сеть ---------- */
function collectBody(extra) {
  const p = {
    alarm_h: drAlarmH.getValue(),
    alarm_m: drAlarmM.getValue(),
    sleep_h: drSleepH.getValue(),
    sleep_m: drSleepM.getValue(),
    morning_on: $('chk-morning').checked ? 1 : 0,
    evening_on: $('chk-evening').checked ? 1 : 0,
    dawn: $('sel-dawn').value,
    keep: $('sel-keep').value,
    dusk: $('sel-dusk').value,
    sleep_hours_before: $('sel-sleep-hb').value,
  };
  if (extra) Object.assign(p, extra);
  return new URLSearchParams(p);
}

async function doSave(extra) {
  try {
    await fetch('/api/set', { method: 'POST', body: collectBody(extra) });
  } catch (e) {}
}

function localUnixNow() {
  return Math.floor(Date.now() / 1000) - new Date().getTimezoneOffset() * 60;
}

/* ---------- localStorage ---------- */
function saveLocal() {
  try {
    localStorage.setItem('lamp_cfg', JSON.stringify({
      ah: drAlarmH.getValue(), am: drAlarmM.getValue(),
      sh: drSleepH.getValue(), sm: drSleepM.getValue(),
      dawn: +$('sel-dawn').value, keep: +$('sel-keep').value,
      dusk: +$('sel-dusk').value, shb: +$('sel-sleep-hb').value,
      mon: $('chk-morning').checked ? 1 : 0,
      eve: $('chk-evening').checked ? 1 : 0,
      mb:  +$('rng-bright').value,
    }));
  } catch (e) {}
}
function loadLocal() {
  try {
    const s = JSON.parse(localStorage.getItem('lamp_cfg') || 'null');
    if (!s) return;
    drAlarmH.setValue(s.ah); drAlarmM.setValue(s.am);
    drSleepH.setValue(s.sh); drSleepM.setValue(s.sm);
    $('sel-dawn').value = s.dawn; $('sel-keep').value = s.keep;
    $('sel-dusk').value = s.dusk; $('sel-sleep-hb').value = s.shb;
    $('chk-morning').checked = !!s.mon;
    $('chk-evening').checked = !!s.eve;
    if (typeof s.mb === 'number') { $('rng-bright').value = s.mb; updateRangeFill(); }
  } catch (e) {}
}

/* ---------- Видимость ---------- */
function updateVisibility(s) {
  const morningOn = !!s.morning_on;
  const eveningOn = !!s.evening_on;
  const manualOn  = !!s.manual;

  const morningBox = $('morning-settings');
  if (morningBox) morningBox.classList.toggle('hidden', !morningOn);

  const eveningBox = $('evening-settings');
  if (eveningBox) eveningBox.classList.toggle('hidden', !eveningOn);

  const autoBox = $('dusk-auto');
  const manualBox = $('dusk-manual');
  if (autoBox && manualBox) {
    if (morningOn) { autoBox.classList.remove('hidden'); manualBox.classList.add('hidden'); }
    else           { autoBox.classList.add('hidden'); manualBox.classList.remove('hidden'); }
  }

  const rng = $('rng-bright');
  if (rng) rng.disabled = !manualOn;

  const sliderWrap = $('manual-slider-wrap');
  if (sliderWrap) sliderWrap.classList.toggle('hidden', !manualOn);
}

/* ---------- Wi-Fi UI ---------- */
function updateWifiUI(s) {
  if (wifiBanner) {
    if (s.wifi_configured && !s.wifi_connected) wifiBanner.classList.add('show');
    else wifiBanner.classList.remove('show');
  }
  if (wifiStatusLine) {
    if (s.wifi_connected)      wifiStatusLine.textContent = 'Подключено к «' + s.wifi_ssid + '»';
    else if (!s.wifi_configured) wifiStatusLine.textContent = 'Не настроена';
    else                        wifiStatusLine.textContent = 'Настроена «' + s.wifi_ssid + '», но нет соединения';
  }
}

/* ---------- Обновление UI ---------- */
function refreshUI(s) {
  dataReady = true;

  if (!s || typeof s !== 'object') return;

  /* Тема */
  if (s.theme && shouldApply('theme', s.theme)) {
    if (s.theme !== currentTheme) {
      document.documentElement.setAttribute('data-theme', s.theme);
      currentTheme = s.theme;
      localStorage.setItem('lamp_theme', s.theme);
      if (selTheme) selTheme.value = s.theme;
      if (themeBtn) themeBtn.innerHTML = isDarkTheme(s.theme) ? SUN_SVG : MOON_SVG;
    }
  }

  /* Время */
  let hhmm = '--:--';
  if (typeof s.now_str === 'string' && s.now_str.length >= 5) {
    hhmm = s.now_str.slice(0, 5);
  }
  if (timeNowEl) timeNowEl.textContent = hhmm;
  if (settingsTime) settingsTime.textContent = hhmm;

  /* Состояние */
  if (stateNowEl) stateNowEl.textContent = stateNames[s.state] || s.state || '—';
  if (stateDotEl) stateDotEl.className = stateDotClass(s.state);
  if (settingsRtc) settingsRtc.textContent = s.rtc ? 'OK' : 'Сбой';

  /* Skip setup */
  if (shouldApply('skip_setup', s.setup_skipped ? 1 : 0)) {
    const skipEl = $('chk-skip-setup');
    if (skipEl) skipEl.checked = !!s.setup_skipped;
    const setupSection = $('wifi-setup-section');
    if (setupSection) setupSection.classList.toggle('hidden', !!s.setup_skipped);
  }

  const alarmOn = !!s.morning_on;
  const eveOn   = !!s.evening_on;
  const manualOn = !!s.manual;
  const dawnDur = s.dawn;
  const sleepHb = s.sleep_hours_before;

  /* Бейдж */
  if (alarmBadge) {
    if (alarmOn) {
      alarmBadge.textContent = 'Будильник на ' + fmtHM(s.alarm_h, s.alarm_m);
      alarmBadge.className = 'badge ok';
    } else {
      alarmBadge.textContent = 'Будильник не включён';
      alarmBadge.className = 'badge';
    }
  }

  /* Плитки */
  const tileManual = $('tile-manual');
  if (tileManual) tileManual.classList.toggle('active', manualOn);
  const tileScenes = $('tile-scenes');
  if (tileScenes) tileScenes.classList.toggle('active', alarmOn || eveOn);

  /* Ручной режим */
  if (shouldApply('manual', manualOn ? 1 : 0)) {
    const chk = $('chk-manual');
    if (chk && chk.checked !== manualOn) chk.checked = manualOn;
  }

  /* Рассвет */
  if (shouldApply('morning_on', alarmOn ? 1 : 0)) {
    const chk = $('chk-morning');
    if (chk && chk.checked !== alarmOn) chk.checked = alarmOn;
  }

  if (alarmOn) {
    let dh = s.alarm_h, dm = s.alarm_m - dawnDur;
    while (dm < 0) { dm += 60; dh = mod24(dh - 1); }
    if (dawnInfo) dawnInfo.innerHTML = 'Начнётся в <b>' + fmtHM(dh, dm) + '</b> · будильник в <b>' + fmtHM(s.alarm_h, s.alarm_m) + '</b>';
    if (sceneDawnSub) sceneDawnSub.innerHTML = 'Будильник в <b>' + fmtHM(s.alarm_h, s.alarm_m) + '</b>';
  } else {
    if (dawnInfo) dawnInfo.textContent = 'Утренний сценарий выключен';
    if (sceneDawnSub) sceneDawnSub.textContent = 'Выключен';
  }

  /* Закат */
  if (shouldApply('evening_on', eveOn ? 1 : 0)) {
    const chk = $('chk-evening');
    if (chk && chk.checked !== eveOn) chk.checked = eveOn;
  }

  if (eveOn) {
    /* выбранное время - это момент, когда лампа уже погасла */
    const endMin = alarmOn ? mod24(s.alarm_h - sleepHb) * 60 + s.alarm_m
                           : s.sleep_h * 60 + s.sleep_m;
    const startMin = (endMin - s.dusk + 1440) % 1440;
    const startStr = fmtHM(Math.floor(startMin / 60), startMin % 60);
    const endStr = fmtHM(Math.floor(endMin / 60), endMin % 60);
    if (duskInfo) duskInfo.innerHTML = 'Начнётся в <b>' + startStr + '</b> · погаснет в <b>' + endStr + '</b>';
    if (sceneDuskSub) sceneDuskSub.innerHTML = 'Погаснет в <b>' + endStr + '</b>';
  } else {
    if (alarmOn && duskInfo) duskInfo.textContent = 'Вечерний сценарий выключен';
    if (sceneDuskSub) sceneDuskSub.textContent = 'Выключен';
  }

  updateWifiUI(s);
  updateVisibility(s);
}

async function poll() {
  const controller = new AbortController();
  const timeout = setTimeout(() => controller.abort(), 3000);
  try {
    const r = await fetch('/api/status', { signal: controller.signal });
    const data = await r.json();
    refreshUI(data);
  } catch (e) {
    /* таймаут, ошибка сети — тихо, следующий poll попробует */
  } finally {
    clearTimeout(timeout);
  }
}

async function loadCfg() {
  try {
    const r = await fetch('/api/status');
    const s = await r.json();

    drAlarmH.setValue(s.alarm_h);
    drAlarmM.setValue(s.alarm_m);
    drSleepH.setValue(s.sleep_h);
    drSleepM.setValue(s.sleep_m);

    $('sel-dawn').value = s.dawn;
    $('sel-keep').value = s.keep;
    $('sel-dusk').value = s.dusk;
    $('sel-sleep-hb').value = s.sleep_hours_before;

    $('chk-morning').checked = !!s.morning_on;
    $('chk-evening').checked = !!s.evening_on;
    $('chk-manual').checked = !!s.manual;

    $('rng-bright').value = s.manual_brightness;
    updateRangeFill();
    $('lbl-bright').textContent = s.manual_brightness;

    if (s.wifi_ssid && !$('inp-wifi-ssid').value) {
      $('inp-wifi-ssid').value = s.wifi_ssid;
    }
    refreshUI(s);
  } catch (e) {}
}

/* ---------- Обработчики сценариев ---------- */
$('chk-morning').addEventListener('change', () => {
  setPending('morning_on', $('chk-morning').checked ? 1 : 0, 2000);
  scheduleSave();
  setTimeout(loadCfg, 350);
});
$('chk-evening').addEventListener('change', () => {
  setPending('evening_on', $('chk-evening').checked ? 1 : 0, 2000);
  scheduleSave();
  setTimeout(loadCfg, 350);
});
$('sel-dawn').addEventListener('change', scheduleSave);
$('sel-keep').addEventListener('change', scheduleSave);
$('sel-dusk').addEventListener('change', scheduleSave);
$('sel-sleep-hb').addEventListener('change', scheduleSave);

$('chk-manual').addEventListener('change', async (e) => {
  setPending('manual', e.target.checked ? 1 : 0, 2000);
  await fetch('/api/set', { method: 'POST', body: 'manual=' + (e.target.checked ? 1 : 0) });
});

$('chk-skip-setup').addEventListener('change', async (e) => {
  setPending('skip_setup', e.target.checked ? 1 : 0, 2000);
  await fetch('/api/set', { method: 'POST', body: 'skip_setup=' + (e.target.checked ? 1 : 0) });
});

/* ---------- Ползунок ---------- */
const rngBright = $('rng-bright');
const lblBright = $('lbl-bright');

function updateRangeFill() {
  const v = +rngBright.value;
  const pct = (v / 255) * 100;
  rngBright.style.background =
    `linear-gradient(to right, var(--accent) 0%, var(--accent) ${pct}%, var(--input-bg) ${pct}%, var(--input-bg) 100%)`;
}

let brightSendTimer = null;
rngBright.addEventListener('input', () => {
  const v = +rngBright.value;
  lblBright.textContent = v;
  updateRangeFill();
  clearTimeout(brightSendTimer);
  brightSendTimer = setTimeout(() => {
    fetch('/api/set', { method: 'POST', body: 'manual_brightness=' + v }).catch(() => {});
  }, 80);
});

/* ---------- Кнопки настроек ---------- */
$('btn-sync-time').addEventListener('click', async () => {
  const tzOffsetSec = -new Date().getTimezoneOffset() * 60;
  const localUnix = Math.floor(Date.now() / 1000) + tzOffsetSec;
  await fetch('/api/set', { method: 'POST', body: 'set_time=' + localUnix + '&tz_offset=' + tzOffsetSec });
});

$('btn-ntp-sync').addEventListener('click', async () => {
  await fetch('/api/ntp_sync', { method: 'POST' });
});

$('btn-wifi-connect').addEventListener('click', async () => {
  const ssid = $('inp-wifi-ssid').value.trim();
  const pass = $('inp-wifi-pass').value;
  if (!ssid) return;
  if (wifiStatusLine) wifiStatusLine.textContent = 'Подключение…';
  await fetch('/api/wifi_connect', {
    method: 'POST',
    body: new URLSearchParams({ ssid, pass })
  });
});

$('btn-wifi-forget').addEventListener('click', async () => {
  await fetch('/api/wifi_forget', { method: 'POST' });
  if (wifiStatusLine) wifiStatusLine.textContent = 'Сеть забыта';
});

$('btn-factory-reset').addEventListener('click', async () => {
  if (!confirm('Сбросить все настройки к заводским? Устройство перезагрузится.')) return;
  await fetch('/api/factory_reset', { method: 'POST' });
});

/* ---------- Wi-Fi сканер ---------- */
const scanList  = $('wifi-scan-list');
const scanItems = $('wifi-scan-items');

$('btn-wifi-scan').addEventListener('click', async () => {
  const btn = $('btn-wifi-scan');
  btn.disabled = true;
  btn.textContent = 'Поиск…';
  try {
    const r = await fetch('/api/wifi_scan');
    const nets = await r.json();

    const seen = new Set();
    const unique = [];
    for (const n of nets) {
      if (!n.ssid || seen.has(n.ssid)) continue;
      seen.add(n.ssid);
      unique.push(n);
      if (unique.length >= 5) break;
    }

    if (unique.length === 0) {
      scanItems.innerHTML = '<div class="hint">Сети не найдены</div>';
    } else {
      scanItems.innerHTML = '';
      for (const n of unique) {
        const b = document.createElement('button');
        b.className = 'btn btn-secondary';
        b.style.marginTop = '6px';
        b.textContent = n.ssid + '  ·  ' + n.rssi + ' dBm';
        b.addEventListener('click', () => {
          $('inp-wifi-ssid').value = n.ssid;
          scanList.classList.add('hidden');
          $('inp-wifi-pass').focus();
        });
        scanItems.appendChild(b);
      }
    }
    scanList.classList.remove('hidden');
  } catch (e) {
    scanItems.innerHTML = '<div class="hint">Ошибка сканирования</div>';
    scanList.classList.remove('hidden');
  }
  btn.disabled = false;
  btn.textContent = 'Найти сети';
});

/* ---------- Старт ---------- */
applyTheme(currentTheme, false);
(async () => {
  loadLocal();
  const tzOffsetSec = -new Date().getTimezoneOffset() * 60;
  const localUnix = Math.floor(Date.now() / 1000) + tzOffsetSec;
  await fetch('/api/set', {
    method: 'POST',
    body: 'set_time=' + localUnix + '&tz_offset=' + tzOffsetSec
  }).catch(() => {});
  await loadCfg();
  poll();
  setInterval(poll, 1000);
})();

tryHideSplash();
setInterval(saveLocal, 2000);