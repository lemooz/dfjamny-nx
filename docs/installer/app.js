// Main UI controller for Def Jam: Fight for NY Remastered — Switch Web Installer.
import {
  t,
  formatBytes,
  formatSpeed,
  formatEta,
  preferredLanguage,
  getLanguage,
  setLanguage,
} from './lib/i18n.js';
import { listIsoFiles, listFolderFiles, readDataTransferFiles } from './lib/iso.js';
import {
  TITLE_ID,
  MAX_SONGS,
  SONG_EXT_RE,
  REQUIRED_DIRS,
  identifyGame,
  generateEnvTxt,
  probePackAvailability,
  inspectDroppedModSources,
  fetchCoreRelease,
  buildPackageEntries,
  writeEntriesToDirectory,
  writeEntriesToZipSink,
  buildUpdateZipBlob,
} from './lib/installer.js';

const $ = (id) => document.getElementById(id);

const state = {
  manifest: null,
  rawGameSource: null, // { kind: 'iso', file } | { kind: 'folder', name, files }
  gameInfo: null,
  enableZarf: true,
  enabledPacks: new Set(),
  packSources: new Map(), // packId -> { mode: 'local'|'remote'|'dropped', baseUrl?, sourceLabel?, files? }
  songs: [],              // [{ name, file }]
  config: {
    gpuMhz: 384,
    lang: 'auto',
    af: 16,
    lodBias: '-0.25',
    fpsLog: false,
  },
  isBuilding: false,
  abortCtrl: null,
  swReady: false,
};

function log(msg, level = 'info') {
  const box = $('log-box');
  const line = document.createElement('div');
  line.className = `log-line ${level}`;
  const ts = new Date().toLocaleTimeString();
  line.textContent = `[${ts}] ${msg}`;
  box.appendChild(line);
  box.scrollTop = box.scrollHeight;
}

function showModal(message, title = null) {
  $('modal-title').textContent = title || t('modalTitle');
  $('modal-body').textContent = message;
  $('modal').hidden = false;
}

function applyTranslations() {
  const lang = getLanguage();
  document.documentElement.lang = lang;
  document.title = t('pageTitle');
  for (const el of document.querySelectorAll('[data-i18n]')) {
    el.textContent = t(el.dataset.i18n);
  }
  for (const el of document.querySelectorAll('[data-i18n-html]')) {
    el.innerHTML = t(el.dataset.i18nHtml);
  }
  for (const btn of document.querySelectorAll('#lang-switch button')) {
    btn.setAttribute('aria-pressed', String(btn.dataset.lang === lang));
  }
  renderHdPacks();
  renderGameStatus();
  renderSongs();
  updateSummaryAndButtons();
}

function renderHdPacks() {
  const grid = $('hd-packs-grid');
  grid.innerHTML = '';
  if (!state.manifest) return;

  const lang = getLanguage();
  for (const pack of state.manifest.hd_packs || []) {
    const enabled = state.enabledPacks.has(pack.id);
    const src = state.packSources.get(pack.id);

    let pillClass = 'warn';
    let pillText = t('packManual');
    if (src?.mode === 'local') {
      pillClass = 'ok';
      pillText = t('packLocal');
    } else if (src?.mode === 'remote') {
      pillClass = 'auto';
      pillText = t('packAuto');
    } else if (src?.mode === 'dropped') {
      pillClass = 'ok';
      pillText = t('packDropped');
    }

    const card = document.createElement('article');
    card.className = `mod-card${enabled ? ' enabled' : ''}`;

    const main = document.createElement('div');
    main.className = 'mod-main';

    const head = document.createElement('div');
    head.className = 'mod-head-row';
    const title = document.createElement('span');
    title.className = 'mod-title';
    title.textContent = lang === 'es' ? pack.name_es : pack.name;
    const pill = document.createElement('span');
    pill.className = `status-pill ${pillClass}`;
    pill.textContent = pillText;
    head.append(title, pill);

    const desc = document.createElement('p');
    desc.className = 'mod-desc';
    desc.textContent = lang === 'es' ? pack.description_es : pack.description_en;

    const meta = document.createElement('div');
    meta.className = 'mod-meta';
    const sizeSpan = document.createElement('span');
    sizeSpan.textContent = formatBytes(pack.total_size);
    const texSpan = document.createElement('span');
    texSpan.textContent = t('packTexCount', { n: pack.textures.toLocaleString() });
    meta.append(sizeSpan, document.createTextNode('·'), texSpan);
    if (pack.wide_entries > 0) {
      const wideSpan = document.createElement('span');
      wideSpan.textContent = t('packWideTag', { n: pack.wide_entries });
      meta.append(document.createTextNode('·'), wideSpan);
    }
    if (!src && pack.url) {
      const link = document.createElement('a');
      link.href = pack.url;
      link.target = '_blank';
      link.rel = 'noopener noreferrer';
      link.className = 'mod-link';
      link.textContent = `↗ ${t('packGetLink')}`;
      meta.append(document.createTextNode('·'), link);
    }

    main.append(head, desc, meta);

    const label = document.createElement('label');
    label.className = 'toggle';
    const cb = document.createElement('input');
    cb.type = 'checkbox';
    cb.checked = enabled;
    cb.addEventListener('change', () => {
      if (cb.checked) state.enabledPacks.add(pack.id);
      else state.enabledPacks.delete(pack.id);
      card.classList.toggle('enabled', cb.checked);
      updatePresetHighlight();
      updateSummaryAndButtons();
    });
    const track = document.createElement('span');
    track.className = 'toggle-track';
    label.append(cb, track);

    card.append(main, label);
    grid.appendChild(card);
  }
}

function updatePresetHighlight() {
  const allIds = (state.manifest?.hd_packs || []).map((p) => p.id);
  const isFull = state.enableZarf && allIds.every((id) => state.enabledPacks.has(id));
  const isEsUi =
    state.enableZarf &&
    state.enabledPacks.size === 1 &&
    state.enabledPacks.has('menu-ui-hd-wide-v1-7-1');
  const isBase = !state.enableZarf && state.enabledPacks.size === 0;
  $('preset-full').classList.toggle('active', isFull);
  $('preset-es-ui').classList.toggle('active', isEsUi);
  $('preset-base').classList.toggle('active', isBase);
}

function applyPreset(kind) {
  const allIds = (state.manifest?.hd_packs || []).map((p) => p.id);
  if (kind === 'full') {
    state.enableZarf = true;
    state.enabledPacks = new Set(allIds);
  } else if (kind === 'es-ui') {
    state.enableZarf = true;
    state.enabledPacks = new Set(allIds.includes('menu-ui-hd-wide-v1-7-1') ? ['menu-ui-hd-wide-v1-7-1'] : []);
  } else {
    state.enableZarf = false;
    state.enabledPacks = new Set();
  }
  $('toggle-zarf').checked = state.enableZarf;
  renderHdPacks();
  updatePresetHighlight();
  updateSummaryAndButtons();
}

function renderGameStatus() {
  const chosenEl = $('game-chosen');
  const box = $('game-detected');
  const titleEl = $('detected-title');
  const stateEl = $('detected-state');
  const hashWrap = $('detected-hash-wrap');
  const hashEl = $('detected-hash');
  const pillsEl = $('dir-pills');

  if (!state.rawGameSource) {
    chosenEl.textContent = t('nothingChosen');
    box.hidden = true;
    $('chip-step-1').classList.remove('done');
    return;
  }

  if (state.rawGameSource.kind === 'iso') {
    chosenEl.textContent = t('chosenFile', {
      name: state.rawGameSource.file.name,
      size: formatBytes(state.rawGameSource.file.size),
    });
  } else {
    const total = state.rawGameSource.files.reduce((acc, f) => acc + f.size, 0);
    chosenEl.textContent = t('chosenFolder', {
      name: state.rawGameSource.name,
      count: state.rawGameSource.files.length,
      size: formatBytes(total),
    });
  }

  if (!state.gameInfo) {
    box.hidden = false;
    box.className = 'detected-box';
    titleEl.textContent = t('statusChecking');
    stateEl.textContent = '';
    hashWrap.hidden = true;
    pillsEl.innerHTML = '';
    return;
  }

  const info = state.gameInfo;
  box.hidden = false;
  pillsEl.innerHTML = '';

  if (info.error) {
    box.className = 'detected-box bad';
    titleEl.textContent = 'default.xbe';
    stateEl.textContent = info.error;
    stateEl.className = 'detected-state bad';
    hashWrap.hidden = true;
    $('chip-step-1').classList.remove('done');
    return;
  }

  const ok = Boolean(info.build && info.complete);
  box.className = `detected-box ${ok ? 'good' : 'bad'}`;
  titleEl.textContent = ok
    ? 'Def Jam: Fight for NY (USA NTSC-U)'
    : info.titleName || 'default.xbe';

  if (ok) {
    stateEl.textContent = t('statusSupported');
    stateEl.className = 'detected-state good';
    $('chip-step-1').classList.add('done');
  } else if (info.titleId !== TITLE_ID) {
    stateEl.textContent = t('statusNotGame');
    stateEl.className = 'detected-state bad';
    $('chip-step-1').classList.remove('done');
  } else if (!info.isUsaRegion) {
    stateEl.textContent = t('statusWrongRegion');
    stateEl.className = 'detected-state bad';
    $('chip-step-1').classList.remove('done');
  } else if (!info.build) {
    stateEl.textContent = t('statusWrongRelease');
    stateEl.className = 'detected-state bad';
    $('chip-step-1').classList.remove('done');
  } else {
    stateEl.textContent = t('statusExecutableOnly', { missing: info.missingDirs.join(', ') });
    stateEl.className = 'detected-state bad';
    $('chip-step-1').classList.remove('done');
  }

  hashEl.textContent = info.xbeHash;
  hashWrap.hidden = false;

  for (const d of REQUIRED_DIRS) {
    const st = info.dirStats[d] || { count: 0, bytes: 0 };
    const pill = document.createElement('span');
    pill.className = `dir-pill ${st.count > 0 ? 'ok' : 'miss'}`;
    pill.textContent = st.count > 0 ? `✓ ${d}/ (${formatBytes(st.bytes)})` : `✗ ${d}/`;
    pillsEl.appendChild(pill);
  }
}

function renderSongs() {
  const countEl = $('songs-count');
  const listEl = $('songs-list');
  const clearBtn = $('btn-clear-songs');
  listEl.innerHTML = '';
  clearBtn.hidden = state.songs.length === 0;
  countEl.textContent = state.songs.length
    ? t('songsCount', { count: state.songs.length })
    : '';
  state.songs.forEach((s, idx) => {
    const li = document.createElement('li');
    const name = document.createElement('span');
    name.textContent = `${idx + 1}. ${s.name} (${formatBytes(s.file.size)})`;
    const rm = document.createElement('button');
    rm.type = 'button';
    rm.textContent = '✕';
    rm.addEventListener('click', () => {
      state.songs.splice(idx, 1);
      renderSongs();
      updateSummaryAndButtons();
    });
    li.append(name, rm);
    listEl.appendChild(li);
  });
}

function getEnvConfig() {
  return {
    gpuMhz: state.config.gpuMhz,
    lang: state.config.lang,
    af: state.config.af,
    lodBias: state.config.lodBias,
    fpsLog: state.config.fpsLog,
    enableZarf: state.enableZarf,
    enabledPacks: (state.manifest?.hd_packs || [])
      .map((p) => p.id)
      .filter((id) => state.enabledPacks.has(id)),
  };
}

function updateSummaryAndButtons() {
  const envText = generateEnvTxt(getEnvConfig());
  $('env-preview').textContent = envText;

  const gameBytes = state.gameInfo?.totalGameBytes || 3050000000;
  const build = state.manifest?.builds?.[0];
  const coreBytes = build ? build.nro_size + build.licenses_size + envText.length : 21900000;
  const zarfBytes = state.enableZarf && state.manifest?.es_zarf
    ? state.manifest.es_zarf.total_size + state.manifest.es_zarf.estimated_patched_game_size
    : 0;
  const enabledList = (state.manifest?.hd_packs || []).filter((p) => state.enabledPacks.has(p.id));
  const hdBytes = enabledList.reduce((acc, p) => acc + p.total_size, 0);
  const songsBytes = state.songs.reduce((acc, s) => acc + s.file.size, 0);
  const totalBytes = gameBytes + coreBytes + zarfBytes + hdBytes + songsBytes;

  $('bk-game').textContent = state.gameInfo?.totalGameBytes ? formatBytes(gameBytes) : `~${formatBytes(gameBytes)}`;
  $('bk-core').textContent = formatBytes(coreBytes);
  $('bk-row-zarf').hidden = !state.enableZarf;
  $('bk-zarf').textContent = `~${formatBytes(zarfBytes)}`;
  $('bk-row-hd').hidden = enabledList.length === 0;
  $('bk-hd-label').textContent = t('bkHd', { n: enabledList.length });
  $('bk-hd').textContent = formatBytes(hdBytes);
  $('bk-row-songs').hidden = state.songs.length === 0;
  $('bk-songs-label').textContent = t('bkSongs', { n: state.songs.length });
  $('bk-songs').textContent = formatBytes(songsBytes);
  $('bk-total').textContent = `~${formatBytes(totalBytes)}`;

  const gameOk = Boolean(state.gameInfo && state.gameInfo.build && state.gameInfo.complete);
  const missingEnabled = enabledList.some((p) => !state.packSources.has(p.id));
  const canBuild = Boolean(state.manifest && gameOk && !missingEnabled && !state.isBuilding);

  $('chip-step-2').classList.toggle('done', Boolean(state.manifest && !missingEnabled));
  $('chip-step-3').classList.toggle('done', Boolean(state.manifest));

  const supportsDir = typeof window.showDirectoryPicker === 'function';
  $('dir-api-note').hidden = supportsDir;
  $('btn-install-dir').disabled = !canBuild || !supportsDir;
  $('btn-build-zip').disabled = !canBuild;
  $('btn-update-only').disabled = !state.manifest || state.isBuilding;
}

function setProgressHud(show, pct = 0, label = '', file = '', stats = '') {
  const hud = $('progress-hud');
  hud.hidden = !show;
  if (!show) return;
  const clamped = Math.max(0, Math.min(100, pct));
  $('progress-fill').style.width = `${clamped.toFixed(1)}%`;
  $('progress-pct').textContent = `${Math.floor(clamped)}%`;
  $('progress-label').textContent = label;
  $('progress-file').textContent = file;
  $('progress-stats').textContent = stats;
}

async function handleGameSource(source) {
  state.rawGameSource = source;
  state.gameInfo = null;
  renderGameStatus();
  updateSummaryAndButtons();

  try {
    const files = source.kind === 'iso' ? await listIsoFiles(source.file) : source.files;
    const info = await identifyGame(files, state.manifest);
    state.gameInfo = info;
    if (info.build && info.complete) {
      log(
        t('logGameVerified', {
          count: info.gameFiles.length,
          size: formatBytes(info.totalGameBytes),
        }),
        'ok'
      );
    } else if (info.titleId !== TITLE_ID) {
      showModal(t('statusNotGame'));
      log(t('statusNotGame'), 'error');
    } else if (!info.isUsaRegion) {
      showModal(t('statusWrongRegion'));
      log(t('statusWrongRegion'), 'error');
    } else if (!info.build) {
      showModal(`${t('statusWrongRelease')} SHA-256: ${info.xbeHash.slice(0, 16)}…`);
      log(t('statusWrongRelease'), 'error');
    } else {
      const msg = t('statusExecutableOnly', { missing: info.missingDirs.join(', ') });
      showModal(msg);
      log(msg, 'error');
    }
  } catch (err) {
    const msg = err.code === 'notIso' ? t('statusBadIso') : err.code === 'noExecutable' ? t('statusNoExecutable') : err.message;
    state.gameInfo = { error: msg };
    showModal(msg);
    log(msg, 'error');
  }

  renderGameStatus();
  updateSummaryAndButtons();
}

async function handleModEntries(entries, label) {
  if (!state.manifest || !entries.length) return;
  try {
    const found = await inspectDroppedModSources(entries, state.manifest.hd_packs || []);
    if (found.size === 0) {
      log(t('errModUnrecognized', { name: label }), 'warn');
      return;
    }
    for (const [pid, info] of found.entries()) {
      state.packSources.set(pid, {
        mode: 'dropped',
        sourceLabel: info.sourceLabel,
        files: info.files,
      });
      state.enabledPacks.add(pid);
      log(
        t('logPackReady', { name: pid, source: info.sourceLabel, count: info.files.length }),
        'ok'
      );
    }
    renderHdPacks();
    updatePresetHighlight();
    updateSummaryAndButtons();
  } catch (err) {
    log(`Error: ${err.message}`, 'error');
  }
}

function addSongs(files) {
  for (const f of files) {
    if (!SONG_EXT_RE.test(f.name)) continue;
    if (state.songs.length >= MAX_SONGS) {
      log(t('songsLimitWarn'), 'warn');
      break;
    }
    if (state.songs.some((s) => s.name.toLowerCase() === f.name.toLowerCase())) continue;
    state.songs.push({ name: f.name, file: f });
  }
  renderSongs();
  updateSummaryAndButtons();
}

async function runBuild(mode) {
  if (state.isBuilding || !state.manifest) return;
  state.isBuilding = true;
  state.abortCtrl = new AbortController();
  const signal = state.abortCtrl.signal;
  updateSummaryAndButtons();

  try {
    if (mode === 'update') {
      setProgressHud(true, 15, t('logDownloadingNro'));
      const blob = await buildUpdateZipBlob(state.manifest, signal);
      triggerBlobDownload(blob, 'defjamx_re_update.zip');
      setProgressHud(true, 100, t('doneUpdate'));
      log(t('doneUpdate'), 'ok');
      return;
    }

    const enabledPackIds = (state.manifest.hd_packs || [])
      .map((p) => p.id)
      .filter((id) => state.enabledPacks.has(id));

    let dirHandle = null;
    let saveHandle = null;
    if (mode === 'dir') {
      dirHandle = await window.showDirectoryPicker({ mode: 'readwrite' });
    } else if (mode === 'zip' && typeof window.showSaveFilePicker === 'function') {
      try {
        saveHandle = await window.showSaveFilePicker({
          suggestedName: 'defjamx_re_switch.zip',
          types: [{ description: 'ZIP Archive', accept: { 'application/zip': ['.zip'] } }],
        });
      } catch (err) {
        if (err.name === 'AbortError') throw err;
        log(`Save picker unavailable (${err.message}); falling back to streaming download.`, 'warn');
      }
    }

    // Fallback for Firefox/Safari: stream ZIP64 through Worker + Service Worker
    if (mode === 'zip' && !saveHandle) {
      await runZipViaServiceWorker(enabledPackIds, signal);
      return;
    }

    setProgressHud(true, 4, t('logDownloadingNro'));
    const core = await fetchCoreRelease(state.manifest, getEnvConfig(), log, signal);
    const entries = await buildPackageEntries({
      manifest: state.manifest,
      gameInfo: state.gameInfo,
      core,
      enableZarf: state.enableZarf,
      enabledPackIds,
      packSources: state.packSources,
      songs: state.songs,
      log,
      signal,
      onPatchProgress: (done, total, rel) => {
        setProgressHud(true, 6 + (done / Math.max(1, total)) * 8, t('logPatchingZarf'), rel);
      },
    });

    const onProgress = ({ written, totalBytes, currentFile, speedBps, etaSec }) => {
      const pct = 15 + (written / Math.max(1, totalBytes)) * 85;
      setProgressHud(
        true,
        pct,
        `${formatBytes(written)} / ${formatBytes(totalBytes)}`,
        currentFile,
        `${formatSpeed(speedBps)} · ETA ${formatEta(etaSec)}`
      );
    };

    if (mode === 'dir') {
      await writeEntriesToDirectory({ rootDirHandle: dirHandle, entries, onProgress, signal });
      setProgressHud(true, 100, t('doneDir'));
      log(t('doneDir'), 'ok');
    } else {
      const writable = await saveHandle.createWritable();
      const sink = {
        write: (u8) => writable.write(u8),
        close: () => writable.close(),
      };
      log(t('logBuildingZip'));
      await writeEntriesToZipSink({ sink, entries, onProgress, signal });
      setProgressHud(true, 100, t('doneZip'));
      log(t('doneZip'), 'ok');
    }
    $('chip-step-4').classList.add('done');
  } catch (err) {
    if (err.name === 'AbortError') {
      log(t('errCancelled'), 'warn');
      setProgressHud(false);
    } else {
      log(err.message || String(err), 'error');
      showModal(err.message || String(err));
      setProgressHud(false);
    }
  } finally {
    state.isBuilding = false;
    state.abortCtrl = null;
    updateSummaryAndButtons();
  }
}

async function runZipViaServiceWorker(enabledPackIds, signal) {
  if (!('serviceWorker' in navigator)) {
    throw new Error('Tu navegador no soporta descargas ZIP64 en streaming. Usa Chrome, Edge o Brave.');
  }
  await navigator.serviceWorker.ready;
  const reg = await navigator.serviceWorker.getRegistration();
  if (!reg || !reg.active) {
    throw new Error('Service Worker no activo. Recarga la página e inténtalo de nuevo.');
  }

  // Filter dropped pack entries out into serializable File objects for the worker
  const serializableSources = {};
  for (const pid of enabledPackIds) {
    const src = state.packSources.get(pid);
    if (!src) throw new Error(t('errMissingPack', { id: pid }));
    if (src.mode === 'dropped') {
      const packed = [];
      for (const f of src.files) {
        packed.push({ relPath: f.relPath, size: f.size, blob: await f.getBlob() });
      }
      serializableSources[pid] = { mode: 'dropped', files: packed };
    } else {
      serializableSources[pid] = { mode: src.mode, baseUrl: src.baseUrl };
    }
  }

  const worker = new Worker('./installer/worker.js', { type: 'module' });
  const channel = new MessageChannel();

  const cleanup = () => worker.terminate();
  signal.addEventListener('abort', () => {
    channel.port1.postMessage({ type: 'cancel' });
    cleanup();
  }, { once: true });

  await new Promise((resolve, reject) => {
    worker.onmessage = ({ data }) => {
      if (data.type === 'log') {
        log(data.text, data.level || 'info');
      } else if (data.type === 'size') {
        const dlId = `${Date.now()}-${Math.random().toString(16).slice(2)}`;
        reg.active.postMessage(
          { type: 'download', id: dlId, filename: 'defjamx_re_switch.zip', size: data.size, port: channel.port2 },
          [channel.port2]
        );
        const iframe = document.createElement('iframe');
        iframe.hidden = true;
        iframe.src = `./__download__/${dlId}`;
        document.body.appendChild(iframe);
        setTimeout(() => iframe.remove(), 120000);
      } else if (data.type === 'progress') {
        const pct = 15 + (data.written / Math.max(1, data.totalBytes)) * 85;
        setProgressHud(
          true,
          pct,
          `${formatBytes(data.written)} / ${formatBytes(data.totalBytes)}`,
          data.currentFile,
          `${formatSpeed(data.speedBps)} · ETA ${formatEta(data.etaSec)}`
        );
      } else if (data.type === 'done') {
        cleanup();
        setProgressHud(true, 100, t('doneZip'));
        log(t('doneZip'), 'ok');
        $('chip-step-4').classList.add('done');
        resolve();
      } else if (data.type === 'error') {
        cleanup();
        reject(new Error(data.message));
      }
    };
    worker.onerror = (e) => {
      cleanup();
      reject(new Error(e.message || 'Worker error'));
    };

    const rawSrc = state.rawGameSource;
    const gamePayload = rawSrc.kind === 'iso'
      ? { kind: 'iso', file: rawSrc.file }
      : { kind: 'folder', entries: rawSrc.files.map((f) => ({ path: f.path, file: f.file })) };

    worker.postMessage({
      lang: getLanguage(),
      manifest: state.manifest,
      game: gamePayload,
      envConfig: getEnvConfig(),
      enableZarf: state.enableZarf,
      enabledPackIds,
      packSources: serializableSources,
      songs: state.songs,
      port: channel.port1,
    }, [channel.port1]);
  });
}

function triggerBlobDownload(blob, filename) {
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 10000);
}

function wireDropzone(zone, onDrop) {
  zone.addEventListener('dragover', (e) => {
    e.preventDefault();
    zone.classList.add('dragover');
  });
  zone.addEventListener('dragleave', () => zone.classList.remove('dragover'));
  zone.addEventListener('drop', async (e) => {
    e.preventDefault();
    zone.classList.remove('dragover');
    await onDrop(e.dataTransfer);
  });
}

async function init() {
  setLanguage(preferredLanguage());
  applyTranslations();
  log(t('logReady'));

  if ('serviceWorker' in navigator && location.protocol.startsWith('http')) {
    navigator.serviceWorker.register('./sw.js').then(() => {
      state.swReady = true;
    }).catch(() => {});
  }

  // Language switcher
  for (const btn of document.querySelectorAll('#lang-switch button')) {
    btn.addEventListener('click', () => {
      setLanguage(btn.dataset.lang);
      applyTranslations();
    });
  }

  // Step 1 controls
  $('btn-pick-iso').addEventListener('click', (e) => { e.stopPropagation(); $('input-iso').click(); });
  $('btn-pick-folder').addEventListener('click', (e) => { e.stopPropagation(); $('input-folder').click(); });
  $('drop-game').addEventListener('click', () => $('input-iso').click());
  $('input-iso').addEventListener('change', (e) => {
    const f = e.target.files?.[0];
    if (f) handleGameSource({ kind: 'iso', file: f });
    e.target.value = '';
  });
  $('input-folder').addEventListener('change', (e) => {
    if (e.target.files?.length) {
      const files = listFolderFiles(e.target.files);
      const top = (e.target.files[0].webkitRelativePath || 'game').split('/')[0];
      handleGameSource({ kind: 'folder', name: top, files });
    }
    e.target.value = '';
  });
  wireDropzone($('drop-game'), async (dt) => {
    const files = await readDataTransferFiles(dt);
    if (!files.length) return;
    if (files.length === 1 && /\.(iso|xiso)$/i.test(files[0].path)) {
      await handleGameSource({ kind: 'iso', file: files[0].file });
    } else {
      await handleGameSource({ kind: 'folder', name: 'dropped', files });
    }
  });

  // Step 2 controls
  $('toggle-zarf').addEventListener('change', (e) => {
    state.enableZarf = e.target.checked;
    updatePresetHighlight();
    updateSummaryAndButtons();
  });
  $('preset-full').addEventListener('click', () => applyPreset('full'));
  $('preset-es-ui').addEventListener('click', () => applyPreset('es-ui'));
  $('preset-base').addEventListener('click', () => applyPreset('base'));

  $('btn-pick-mod-zip').addEventListener('click', (e) => { e.stopPropagation(); $('input-mod-zip').click(); });
  $('btn-pick-mod-folder').addEventListener('click', (e) => { e.stopPropagation(); $('input-mod-folder').click(); });
  $('drop-mods').addEventListener('click', () => $('input-mod-zip').click());
  $('input-mod-zip').addEventListener('change', async (e) => {
    if (e.target.files?.length) {
      const list = [...e.target.files].map((f) => ({ path: f.name, size: f.size, file: f }));
      await handleModEntries(list, e.target.files.length === 1 ? e.target.files[0].name : `${e.target.files.length} ZIPs`);
    }
    e.target.value = '';
  });
  $('input-mod-folder').addEventListener('change', async (e) => {
    if (e.target.files?.length) {
      const files = listFolderFiles(e.target.files);
      await handleModEntries(files, 'mods/');
    }
    e.target.value = '';
  });
  wireDropzone($('drop-mods'), async (dt) => {
    const entries = await readDataTransferFiles(dt);
    await handleModEntries(entries, 'dropped');
  });

  // Beatbox songs
  $('btn-pick-songs').addEventListener('click', (e) => { e.stopPropagation(); $('input-songs').click(); });
  $('btn-clear-songs').addEventListener('click', (e) => {
    e.stopPropagation();
    state.songs = [];
    renderSongs();
    updateSummaryAndButtons();
  });
  $('drop-songs').addEventListener('click', () => $('input-songs').click());
  $('input-songs').addEventListener('change', (e) => {
    if (e.target.files?.length) addSongs([...e.target.files]);
    e.target.value = '';
  });
  wireDropzone($('drop-songs'), async (dt) => {
    const entries = await readDataTransferFiles(dt);
    addSongs(entries.map((e) => e.file).filter(Boolean));
  });

  // Step 3 segmented controls
  for (const group of document.querySelectorAll('.seg-group')) {
    const key = group.dataset.cfg;
    for (const btn of group.querySelectorAll('button')) {
      btn.addEventListener('click', () => {
        for (const b of group.querySelectorAll('button')) b.classList.remove('active');
        btn.classList.add('active');
        const raw = btn.dataset.val;
        if (key === 'fpsLog') state.config[key] = raw === 'true';
        else if (key === 'gpuMhz' || key === 'af') state.config[key] = Number(raw);
        else state.config[key] = raw;
        updateSummaryAndButtons();
      });
    }
  }

  // Step 4 actions
  $('btn-install-dir').addEventListener('click', () => runBuild('dir'));
  $('btn-build-zip').addEventListener('click', () => runBuild('zip'));
  $('btn-update-only').addEventListener('click', () => runBuild('update'));
  $('btn-cancel').addEventListener('click', () => {
    if (state.abortCtrl) {
      log(t('cancelRequested'), 'warn');
      state.abortCtrl.abort();
    }
  });
  $('btn-copy-log').addEventListener('click', async () => {
    try {
      await navigator.clipboard.writeText($('log-box').innerText);
      log(t('logCopied'), 'ok');
    } catch {}
  });
  $('btn-clear-log').addEventListener('click', () => {
    $('log-box').innerHTML = '';
  });

  // Modal close
  $('modal-close').addEventListener('click', () => { $('modal').hidden = true; });
  $('modal').addEventListener('click', (e) => { if (e.target === $('modal')) $('modal').hidden = true; });
  document.addEventListener('keydown', (e) => { if (e.key === 'Escape') $('modal').hidden = true; });

  // Load manifest.json & probe HD packs
  try {
    const resp = await fetch('./release/manifest.json', { cache: 'no-store' });
    if (!resp.ok) throw new Error(`manifest.json HTTP ${resp.status}`);
    state.manifest = await resp.json();
    $('release-version').textContent = `v${state.manifest.version}`;
    state.enabledPacks = new Set(
      (state.manifest.hd_packs || []).filter((p) => p.default_enabled).map((p) => p.id)
    );
    renderHdPacks();
    updatePresetHighlight();
    updateSummaryAndButtons();

    const candidates = [
      state.manifest.hdpacks_local_base ? { mode: 'local', url: state.manifest.hdpacks_local_base } : null,
      state.manifest.hdpacks_remote_base ? { mode: 'remote', url: state.manifest.hdpacks_remote_base } : null,
    ].filter(Boolean);

    let autoFound = 0;
    await Promise.all(
      (state.manifest.hd_packs || []).map(async (pack) => {
        const hit = await probePackAvailability(pack, candidates);
        if (hit) {
          state.packSources.set(pack.id, hit);
          autoFound++;
        }
      })
    );
    renderHdPacks();
    updateSummaryAndButtons();
    if (autoFound > 0) {
      log(t('logProbedAuto', { n: autoFound }), 'ok');
    } else {
      log(t('logProbedManual'), 'warn');
    }
  } catch (err) {
    log(`Error cargando manifest.json: ${err.message}`, 'error');
    showModal(`Error cargando release/manifest.json: ${err.message}`);
  }
}

init();
