// HB Download Manager bridge extension — background script (Chrome MV3 / Safari / Firefox)
'use strict';

const api = typeof browser !== 'undefined' ? browser : chrome;
const t = (k, subs) => { try { return api.i18n.getMessage(k, subs) || k; } catch { return k; } };
// Firefox (and its forks) serve extension pages from moz-extension:// URLs; works in content scripts too.
const IS_FIREFOX = typeof browser !== 'undefined' && String(browser.runtime.getURL('')).startsWith('moz-extension:');
const IS_SAFARI = !IS_FIREFOX && typeof browser !== 'undefined' && !!browser.runtime.sendNativeMessage && !chrome.downloads?.onDeterminingFilename;

const DEFAULTS = { port: 48213, intercept: true, minSizeMB: 0, sniff: true, autoLaunch: true, showOverlay: true, disabledHosts: [] };
const NATIVE_HOST = 'com.hasanbucak.hbdownloadmanager';
// Native messaging host bundled with the app (Chrome/Brave/Edge/Firefox); Safari talks to its app extension.
const BROWSER = IS_FIREFOX ? 'firefox' : IS_SAFARI ? 'safari' : (navigator.brave ? 'brave' : (/OPR\/|Opera/i.test(navigator.userAgent) ? 'opera' : (/Edg\//.test(navigator.userAgent) ? 'edge' : 'chrome')));

const MEDIA_EXT = /\.(mp4|m4v|webm|mkv|mov|avi|flv|mp3|m4a|aac|ogg|opus|wav|flac)(\?|#|$)/i;
const NON_MEDIA_EXT = /\.(zip|rar|7z|tar|gz|tgz|bz2|xz|dmg|pkg|iso|exe|msi|apk|deb|rpm|pdf|doc|docx|xls|xlsx|ppt|pptx|wasm|bin|js|css|json|xml|woff2?|ttf|otf)(\?|#|$)/i;
const FRAGMENT = /\.(ts|m4s|m4f|cmfv|cmfa|fmp4|init)(\?|#|$)|[/_.-](seg|segment|chunk|frag|fragment)[-_]?\d+/i;
const IGNORED_HOSTS = /(^|\.)googlevideo\.com$|(^|\.)fbcdn\.net$|(^|\.)twimg\.com$/i;
const KNOWN_YT_PLATFORMS = /(^|\.)(youtube\.com|youtu\.be|vimeo\.com|dailymotion\.com|twitter\.com|x\.com|facebook\.com|fb\.watch|instagram\.com|tiktok\.com|twitch\.tv|reddit\.com)$/i;

// ---------- Settings ----------
async function getSettings() {
  const s = await api.storage.local.get('settings');
  return { ...DEFAULTS, ...(s.settings || {}) };
}
async function setSettings(patch) {
  const cur = await getSettings();
  await api.storage.local.set({ settings: { ...cur, ...patch } });
}
const base = (s) => `http://127.0.0.1:${s.port}`;

// ---------- Auth token (native host handshake) ----------
// The token is only ever used as an HMAC key: it is never sent to the bridge. A process that
// squats the port while the app is down therefore learns nothing it could reuse.
let cachedToken = null;
const HAS_SESSION_STORAGE = !!api.storage?.session;

if (api.storage?.session?.setAccessLevel) {
  try {
    api.storage.session.setAccessLevel({ accessLevel: 'TRUSTED_CONTEXTS' }).catch(() => {});
  } catch {}
}

async function requestTokenFromNativeHost() {
  if (!api.runtime.sendNativeMessage) return null;
  try {
    const r = await api.runtime.sendNativeMessage(IS_SAFARI ? 'application.id' : NATIVE_HOST, { action: 'getToken' });
    if (r && r.ok && typeof r.token === 'string' && /^[0-9a-f]{64}$/.test(r.token)) {
      cachedToken = r.token;
      if (HAS_SESSION_STORAGE) {
        await api.storage.session.set({ token: r.token });
      } else {
        await api.storage.local.set({ token: r.token });
      }
      return r.token;
    }
  } catch {}
  return null;
}

async function getAuthToken() {
  if (cachedToken) return cachedToken;
  try {
    const area = HAS_SESSION_STORAGE ? api.storage.session : api.storage.local;
    const s = await area.get('token');
    if (s?.token) {
      cachedToken = s.token;
      return cachedToken;
    }
  } catch {}
  return await requestTokenFromNativeHost();
}

const enc = new TextEncoder();
const toHex = (buf) => [...new Uint8Array(buf)].map((b) => b.toString(16).padStart(2, '0')).join('');
function randomHex(bytes) {
  const a = new Uint8Array(bytes);
  crypto.getRandomValues(a);
  return toHex(a);
}
async function hmacHex(keyStr, msg) {
  const key = await crypto.subtle.importKey('raw', enc.encode(keyStr), { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
  return toHex(await crypto.subtle.sign('HMAC', key, enc.encode(msg)));
}
async function sha256Hex(str) {
  return toHex(await crypto.subtle.digest('SHA-256', enc.encode(str)));
}

// Signs one request; the server accepts each nonce once and only within 30 s of ts
async function signedHeaders(token, method, path, body, extraHeaders = {}) {
  const ts = String(Math.floor(Date.now() / 1000));
  const nonce = randomHex(16);
  const bodyHash = await sha256Hex(body || '');
  const sig = await hmacHex(token, `hbdm-req:v1\n${method}\n${path}\n${ts}\n${nonce}\n${bodyHash}`);
  return {
    'X-HBDM-Extension': BROWSER,
    'X-HBDM-Extension-Id': api.runtime.id,
    'X-HBDM-Ts': ts,
    'X-HBDM-Nonce': nonce,
    'X-HBDM-Sig': sig,
    ...extraHeaders,
  };
}

// fetch + JSON with one timeout that also covers reading the body
async function fetchJSON(url, init = {}, ms = 5000) {
  const ctrl = new AbortController();
  const timer = setTimeout(() => ctrl.abort(), ms);
  try {
    const r = await fetch(url, { cache: 'no-store', ...init, signal: ctrl.signal });
    const body = await r.json().catch(() => null);
    return { status: r.status, ok: r.ok, body };
  } finally {
    clearTimeout(timer);
  }
}

// ---------- App communication ----------
// lastPingStatus: 'ok' | 'offline' (nothing answered) | 'unverified' (no token to check with) |
// 'mismatch' (something answered but could not prove it knows our token)
let lastPingStatus = 'offline';
let lastVerified = { port: 0, at: 0 };
let mismatchNotified = false;

async function ping(settings) {
  settings = settings || (await getSettings());
  const nonce = randomHex(16);
  let app = null;
  try {
    const res = await fetchJSON(
      base(settings) + '/ping?nonce=' + nonce + '&browser=' + BROWSER,
      { headers: { 'X-HBDM-Extension': BROWSER, 'X-HBDM-Extension-Id': api.runtime.id } },
      1500,
    );
    app = res.ok ? res.body : null;
  } catch {
    app = null;
  }
  if (!app || !app.ok) {
    lastPingStatus = 'offline';
    return null;
  }

  const proofMsg = `hbdm-ping:v1:${settings.port}:${nonce}`;
  let token = await getAuthToken();
  if (!token) {
    // Fail closed: without a token we cannot tell the app from an impostor
    lastPingStatus = 'unverified';
    return null;
  }
  if (app.proof !== (await hmacHex(token, proofMsg))) {
    // The token may have been recreated since we cached it: fetch it once more
    const fresh = await requestTokenFromNativeHost();
    if (!fresh || app.proof !== (await hmacHex(fresh, proofMsg))) {
      lastPingStatus = 'mismatch';
      if (!mismatchNotified) {
        mismatchNotified = true;
        notify(t('notifOfflineTitle'), t('notifMismatchBody', [String(settings.port)]));
      }
      return null;
    }
    token = fresh;
  }

  mismatchNotified = false;
  lastPingStatus = 'ok';
  lastVerified = { port: settings.port, at: Date.now() };
  app.genuine = true;
  if (app.active > 0) startProgress();
  if (Array.isArray(app.captureExtensions)) api.storage.local.set({ captureExtensions: app.captureExtensions });
  return app;
}

async function ensureVerified(settings) {
  if (lastPingStatus === 'ok' && lastVerified.port === settings.port && Date.now() - lastVerified.at < 10000) {
    return true;
  }
  return !!(await ping(settings));
}

// Signed request to the bridge; one retry with a refreshed token after a 403
async function bridgeRequest(settings, method, path, payload) {
  const body = payload === undefined ? '' : JSON.stringify(payload);
  const send = async (token) => {
    const headers = await signedHeaders(token, method, path, body, body ? { 'Content-Type': 'application/json' } : {});
    return fetchJSON(base(settings) + path, method === 'GET' ? { method, headers } : { method, headers, body }, 8000);
  };
  let token = await getAuthToken();
  if (!token) throw new Error('no bridge token');
  let res = await send(token);
  if (res.status === 403) {
    token = await requestTokenFromNativeHost();
    if (!token) throw new Error('forbidden');
    res = await send(token);
  }
  return res;
}

// ---------- Download progress: toolbar badge + popup list ----------
async function bridgeJSON(path, method = 'GET', payload) {
  const settings = await getSettings();
  if (!(await ensureVerified(settings))) throw new Error('app offline or unverified');
  const res = await bridgeRequest(settings, method, path, payload);
  return res.body;
}
async function getDownloads() {
  try { const j = await bridgeJSON('/downloads'); return (j && j.items) || []; } catch { return []; }
}
async function downloadAction(id, action) {
  try {
    const j = await bridgeJSON('/action', 'POST', { id, action });
    tickProgress();
    return j || { ok: false, error: 'no answer' };
  } catch (e) { return { ok: false, error: String(e) }; }
}
const ACTIVE_STATES = new Set(['downloading', 'probing']);
let progressTimer = null;
let badgeShown = false;
async function setGlobalBadge(text, color) {
  try { await api.action.setBadgeText({ text }); if (color) await api.action.setBadgeBackgroundColor({ color }); } catch {}
}
// Per-tab media counts override the global badge; while downloads run, every tab falls back to the global text.
async function useGlobalBadgeOnAllTabs(on) {
  try {
    const tabs = await api.tabs.query({});
    for (const tab of tabs) {
      if (on) { try { await api.action.setBadgeText({ tabId: tab.id, text: null }); } catch {} }
      else { const list = await readMedia(tab.id); try { await api.action.setBadgeText({ tabId: tab.id, text: list.length ? String(list.length) : '' }); } catch {} }
    }
  } catch {}
}
async function tickProgress() {
  const list = await getDownloads();
  const active = list.filter((i) => ACTIVE_STATES.has(i.state));
  if (active.length) {
    const measurable = active.filter((i) => i.total > 0);
    let text = '…';
    if (active.length > 1) text = active.length + '↓';
    else if (measurable.length) {
      const total = measurable.reduce((a, i) => a + i.total, 0);
      const got = measurable.reduce((a, i) => a + Math.min(i.received, i.total), 0);
      text = Math.round((100 * got) / total) + '%';
    }
    if (!badgeShown) { badgeShown = true; await useGlobalBadgeOnAllTabs(true); }
    await setGlobalBadge(text, '#2f6feb');
  } else {
    stopProgress();
    if (badgeShown) {
      badgeShown = false;
      await setGlobalBadge('✓', '#2ebd59');
      setTimeout(async () => { await setGlobalBadge('', '#2f6feb'); await useGlobalBadgeOnAllTabs(false); }, 4000);
    }
  }
}
function startProgress() {
  if (progressTimer) return;
  tickProgress();
  progressTimer = setInterval(tickProgress, 1500);  // each fetch keeps the MV3 worker alive while something runs
}
function stopProgress() {
  if (progressTimer) { clearInterval(progressTimer); progressTimer = null; }
}

function sameSiteOrHost(urlA, urlB) {
  try {
    const a = new URL(urlA).hostname.toLowerCase();
    const b = new URL(urlB).hostname.toLowerCase();
    if (!a || !b) return false;
    if (a === b || a.endsWith('.' + b) || b.endsWith('.' + a)) return true;
    const pa = a.split('.'), pb = b.split('.');
    return pa.length >= 2 && pb.length >= 2 && pa.slice(-2).join('.') === pb.slice(-2).join('.');
  } catch {
    return false;
  }
}

async function cookiesFor(url, referer) {
  try {
    const primary = await api.cookies.getAll({ url });
    const mergedMap = new Map();
    const put = (c) => {
      const k = `${c.domain || ''}\t${c.path || '/'}\t${c.name}`;
      if (!mergedMap.has(k)) mergedMap.set(k, c);
    };
    primary.forEach(put);

    // Chrome CHIPS partitioned cookies (e.g. embedded LMS/Vimeo/SSO iframes)
    if (referer) {
      try {
        const topOrigin = new URL(referer).origin;
        const part = await api.cookies.getAll({ url, partitionKey: { topLevelSite: topOrigin } });
        (part || []).forEach(put);
      } catch {}
    }

    // Include path-scoped cookies from the page URL on the same site (e.g. Tomcat JSESSIONID on /ilkadim/eep)
    if (referer && sameSiteOrHost(url, referer)) {
      try {
        const refCookies = await api.cookies.getAll({ url: referer });
        (refCookies || []).forEach(put);
      } catch {}
    }

    const all = [...mergedMap.values()];
    const headerSource = primary.length ? primary : all;
    const seenNames = new Set();
    const headerPairs = [];
    for (const c of headerSource) {
      if (!seenNames.has(c.name)) {
        seenNames.add(c.name);
        headerPairs.push(`${c.name}=${c.value}`);
      }
    }
    return {
      header: headerPairs.join('; '),
      list: all.map((c) => ({
        name: c.name, value: c.value, domain: c.domain, path: c.path,
        secure: !!c.secure, httpOnly: !!c.httpOnly, expirationDate: c.expirationDate || 0,
      })),
    };
  } catch {
    return { header: '', list: [] };
  }
}

function notify(title, message) {
  try {
    api.notifications?.create?.('', {
      type: 'basic', iconUrl: 'icons/icon128.png', title, message: String(message || '').slice(0, 200),
    });
  } catch {}
}

// Maps an internal error code to a localized message so pages and the popup never show raw codes
const ERROR_KEYS = { 'app offline': 'errOffline', 'app unverified': 'errUnverified', 'app mismatch': 'errMismatch', 'app error': 'errApp', network: 'errNetwork' };
function failure(code) {
  return { ok: false, error: code, message: t(ERROR_KEYS[code] || 'errNetwork') };
}

async function sendToApp({ url, filename, title, referer, kind, quality, estimatedBytes, headers }) {
  const settings = await getSettings();
  let app = await ping(settings);
  if (!app && settings.autoLaunch && lastPingStatus === 'offline') {
    app = await ensureApp(settings);
  }
  if (!app) {
    // Cookies are only ever sent to a bridge that proved it knows our token
    return failure('app ' + lastPingStatus);
  }

  const ck = await cookiesFor(url, referer);
  const payload = {
    url, filename: filename || '', title: title || '', referer: referer || '', kind: kind || 'file',
    estimatedBytes: estimatedBytes || 0,
    userAgent: navigator.userAgent, cookieHeader: ck.header, cookies: ck.list,
  };
  if (headers && typeof headers === 'object' && Object.keys(headers).length > 0) {
    payload.headers = headers;
  }
  if (kind === 'video' || kind === 'audio') {
    payload.quality = quality || 'best';
  }
  let res;
  try {
    res = await bridgeRequest(settings, 'POST', '/download', payload);
  } catch (e) {
    notify(t('notifOfflineTitle'), t('notifOfflineBody'));
    return failure('network');
  }
  const j = res && res.body;
  if (!j || !j.ok) {
    notify(t('notifOfflineTitle'), t('errApp'));
    return failure('app error');
  }
  if (j.duplicate) {
    notify(t('msgDuplicate'), filename || title || url);
    startProgress();
    return { ok: true, duplicate: true };
  }
  notify(kind === 'video' || kind === 'audio' ? t('notifVideoTitle') : t('notifSentTitle'), filename || title || url);
  startProgress();
  return { ok: true };
}

// Launch the app through native messaging: Safari's app extension, or the host bundled with the app
// (registered by the app in each browser's NativeMessagingHosts folder).
async function launchApp(background = false) {
  if (!api.runtime.sendNativeMessage) return false;
  try {
    const r = await api.runtime.sendNativeMessage(
      IS_SAFARI ? 'application.id' : NATIVE_HOST,
      { action: 'launchApp', background: !!background },
    );
    return !!(r && r.ok);
  } catch {
    return false;
  }
}

// Returns the app's verified ping answer, starting the app first when NOTHING answers on the port
// (waits up to ~12 s). A port that answers but cannot be verified is never "fixed" by launching.
let launching = null;
async function ensureApp(settings) {
  const app = await ping(settings);
  if (app) return app;
  if (lastPingStatus !== 'offline') return null;
  if (!launching) {
    launching = (async () => {
      if (!(await launchApp(true))) return null;
      const until = Date.now() + 12000;
      while (Date.now() < until) {
        await new Promise((r) => setTimeout(r, 500));
        const a = await ping(settings);
        if (a) return a;
        if (lastPingStatus === 'mismatch' || lastPingStatus === 'unverified') return null;
      }
      return null;
    })();
    launching.finally(() => { launching = null; });
  }
  return launching;
}

// ---------- Capture file-type filter (list comes from the app) ----------
function extOf(name) {
  const m = String(name || '').split(/[?#]/)[0].match(/\.([a-z0-9]{1,8})$/i);
  return m ? m[1].toLowerCase() : '';
}
function matchesCaptureTypes(app, filename, url) {
  const list = app && Array.isArray(app.captureExtensions) ? app.captureExtensions : [];
  if (!list.length) return true;
  let path = '';
  try { path = new URL(url).pathname; } catch {}
  const e = extOf(filename) || extOf(path);
  return !!e && list.includes(e);
}

// ---------- Download interception (Chrome / Firefox) ----------
async function interceptDownload(item) {
  const settings = await getSettings();
  if (!settings.intercept) return false;
  const url = item.finalUrl || item.url;
  if (!/^https?:/i.test(url)) return false;
  if (item.byExtensionId) return false;
  if (settings.minSizeMB > 0 && item.totalBytes > 0 && item.totalBytes < settings.minSizeMB * 1024 * 1024) return false;
  let app = await ping(settings);
  if (!app && settings.autoLaunch && lastPingStatus === 'offline') {
    // Only start the app for file types it would take (list remembered from its last answer).
    const { captureExtensions } = await api.storage.local.get('captureExtensions');
    if (matchesCaptureTypes({ captureExtensions }, item.filename || '', url)) app = await ensureApp(settings);
  }
  if (!app) return false;
  if (!matchesCaptureTypes(app, item.filename || '', url)) return false;

  const filename = item.filename ? item.filename.split(/[\\/]/).pop() : '';
  const kind = 'file';
  const res = await sendToApp({
    url,
    filename,
    referer: item.referrer,
    kind,
    estimatedBytes: item.totalBytes > 0 ? item.totalBytes : 0,
  });

  // Only cancel the browser download AFTER the app responds with {ok: true}.
  // If the app returns ok: false or is offline, let the browser download proceed!
  if (!res || !res.ok) {
    return false;
  }

  try { await api.downloads.cancel(item.id); } catch {}
  if (IS_FIREFOX) {
    // A small file can finish before the app has answered; delete the browser's duplicate copy.
    try {
      const [d] = await api.downloads.search({ id: item.id });
      if (d && d.state === 'complete' && d.exists !== false) await api.downloads.removeFile(item.id);
    } catch {}
  }
  try { await api.downloads.erase({ id: item.id }); } catch {}
  return true;
}

if (api.downloads?.onDeterminingFilename) {
  api.downloads.onDeterminingFilename.addListener((item, suggest) => {
    interceptDownload(item)
      .then((took) => { if (!took) { try { suggest(); } catch {} } })
      .catch(() => { try { suggest(); } catch {} });
    return true;
  });
} else if (api.downloads?.onCreated) {
  // Firefox has no onDeterminingFilename: the browser download is already running when we hear about it.
  // Pause it at once so it does not keep downloading while the app is asked; resume it if the app declines.
  api.downloads.onCreated.addListener((item) => {
    const paused = item.state === 'in_progress' ? Promise.resolve(api.downloads.pause(item.id)).then(() => true, () => false) : Promise.resolve(false);
    interceptDownload(item).then(async (took) => {
      if (!took && (await paused)) { try { await api.downloads.resume(item.id); } catch {} }
    });
  });
}

// ---------- Media sniffing & request header capture ----------
const mem = new Map(); // tabId -> Map(url -> info)   (fallback when storage.session is unavailable)
const reqMetaById = new Map();   // requestId -> { method, headers, time }
const headersByKey = new Map();  // normalizeKey(url) -> { method, headers, time }
const SAFE_FORWARD_HEADERS = new Set([
  'authorization', 'origin', 'accept', 'x-requested-with',
  'x-csrf-token', 'x-xsrf-token', 'x-auth-token', 'x-access-token',
]);

function pruneReqCaches() {
  const now = Date.now();
  if (reqMetaById.size > 400) {
    for (const [k, v] of reqMetaById) {
      if (now - v.time > 60000 || reqMetaById.size > 300) reqMetaById.delete(k);
    }
  }
  if (headersByKey.size > 250) {
    for (const [k, v] of headersByKey) {
      if (now - v.time > 600000 || headersByKey.size > 180) headersByKey.delete(k);
    }
  }
}

async function readMedia(tabId) {
  if (tabId === undefined || tabId === null || tabId < 0) return [];
  if (api.storage.session) {
    const key = 'media:' + tabId;
    const r = await api.storage.session.get(key);
    return r[key] || [];
  }
  return Array.from((mem.get(tabId) || new Map()).values());
}
async function writeMedia(tabId, list) {
  if (api.storage.session) {
    await api.storage.session.set({ ['media:' + tabId]: list });
  } else {
    mem.set(tabId, new Map(list.map((m) => [m.url, m])));
  }
  try {
    await api.action.setBadgeText({ tabId, text: list.length ? String(list.length) : '' });
    await api.action.setBadgeBackgroundColor({ tabId, color: '#2f6feb' });
  } catch {}
}
async function clearMedia(tabId) {
  if (api.storage.session) await api.storage.session.remove('media:' + tabId);
  mem.delete(tabId);
  try { await api.action.setBadgeText({ tabId, text: '' }); } catch {}
}

function normalizeKey(url) {
  try {
    const u = new URL(url);
    ['range', 'bytes', 'start', 'end', 'rn', 'rbuf', 'r', '_'].forEach((p) => u.searchParams.delete(p));
    return u.origin + u.pathname + (u.searchParams.toString() ? '?' + u.searchParams.toString() : '');
  } catch {
    return url;
  }
}

function looksLikeMasterHlsUrl(url) {
  return /master|playlist|manifest/i.test(url) && !/chunklist|rendition|audio[_-]|subtitles?|captions?|\.vtt/i.test(url);
}

async function addMedia(tabId, info) {
  if (tabId < 0) return;
  const settings = await getSettings();
  if (!settings.sniff) return;
  const list = await readMedia(tabId);
  const key = normalizeKey(info.url);
  const cachedReq = headersByKey.get(key);
  const mergedHeaders = { ...(cachedReq?.headers || {}), ...(info.headers || {}) };
  const method = info.method || cachedReq?.method || 'GET';
  const isMaster = !!(info.isMaster || (info.kind === 'hls' && looksLikeMasterHlsUrl(info.url)));
  const idx = list.findIndex((m) => m.key === key);
  const entry = {
    ...info,
    key,
    method,
    isMaster,
    heights: Array.isArray(info.heights) ? info.heights : [],
    headers: Object.keys(mergedHeaders).length ? mergedHeaders : undefined,
    name: withExtension(info.name, info.url, info.type, info.kind),
  };
  if (idx >= 0) {
    const prev = list[idx];
    list[idx] = {
      ...prev,
      ...entry,
      size: Math.max(prev.size || 0, entry.size || 0),
      isMaster: !!(prev.isMaster || entry.isMaster),
      heights: (entry.heights && entry.heights.length) ? entry.heights : (prev.heights || []),
      headers: { ...(prev.headers || {}), ...(entry.headers || {}) },
      name: (info.name && info.name.trim()) ? entry.name : prev.name,
    };
    await writeMedia(tabId, list);
    return;
  }
  list.unshift(entry);
  if (list.length > 40) list.length = 40;
  await writeMedia(tabId, list);
}

function parseContentDispositionName(cd) {
  if (!cd) return '';
  const utf8 = cd.match(/filename\*\s*=\s*(?:UTF-8|utf-8)''([^;\r\n]+)/);
  if (utf8) {
    try { return decodeURIComponent(utf8[1].trim().replace(/^"|"$/g, '')); } catch {}
  }
  const plain = cd.match(/filename\s*=\s*"([^"]+)"/i) || cd.match(/filename\s*=\s*([^;\r\n]+)/i);
  return plain ? plain[1].trim().replace(/^"|"$/g, '') : '';
}

function extFromMime(type, kind) {
  const tLower = String(type || '').toLowerCase().split(';')[0].trim();
  const map = {
    'video/mp4': 'mp4', 'video/webm': 'webm', 'video/x-matroska': 'mkv',
    'video/quicktime': 'mov', 'audio/mpeg': 'mp3', 'audio/mp4': 'm4a',
    'audio/x-m4a': 'm4a', 'audio/aac': 'aac', 'audio/ogg': 'ogg', 'audio/wav': 'wav',
  };
  if (map[tLower]) return map[tLower];
  if (kind === 'media') return 'mp4';
  return '';
}

function guessName(url, type, kind) {
  try {
    const u = new URL(url);
    let n = decodeURIComponent(u.pathname.split('/').filter(Boolean).pop() || '') || u.hostname;
    if (!/\.[a-z0-9]{2,5}$/i.test(n)) {
      const ext = extFromMime(type, kind);
      if (ext) n += '.' + ext;
    }
    return n;
  } catch {
    return url;
  }
}

function sanitizeTitleText(raw) {
  return String(raw || '').replace(/[\/:*?"<>|\x00-\x1f]+/g, ' ').replace(/\s+/g, ' ').trim().slice(0, 120);
}

// Page-provided names (e.g. document.title) carry no extension: take it from the URL or the MIME type
function withExtension(name, url, type, kind) {
  const fallback = guessName(url, type, kind);
  if (!name) return fallback;
  const clean = sanitizeTitleText(name);
  if (!clean) return fallback;
  if (/\.[a-z0-9]{2,5}$/i.test(clean)) return clean;
  const m = fallback.match(/\.([a-z0-9]{2,5})$/i);
  if (m && !/^(m3u8|mpd)$/i.test(m[1])) return clean + '.' + m[1];
  const ext = extFromMime(type, kind);
  return ext ? clean + '.' + ext : clean;
}

function headerVal(headers, name) {
  const h = (headers || []).find((x) => x.name.toLowerCase() === name);
  return h ? h.value : '';
}

function classify(url, ct, details) {
  ct = (ct || '').toLowerCase();
  if (/\.m3u8(\?|#|$)/i.test(url) || /[?&](format|type|ext)=m3u8(\b|&|$)/i.test(url) || /mpegurl/.test(ct)) return 'hls';
  if (/\.mpd(\?|#|$)/i.test(url) || /[?&](format|type|ext)=mpd(\b|&|$)/i.test(url) || /dash\+xml/.test(ct)) return 'dash';
  if (FRAGMENT.test(url)) return null;
  if (/^(text\/html|text\/css|text\/javascript|application\/javascript|application\/json|image\/)/i.test(ct)) return null;
  if (/^(video|audio)\//.test(ct)) {
    if (/mp2t|iso\.segment|x-mpegurl/.test(ct)) return null;
    return 'media';
  }
  const cdName = details?.cdName || '';
  if (cdName && MEDIA_EXT.test(cdName)) return 'media';
  // Requests initiated directly by <video>/<audio> elements often come back as application/octet-stream on enterprise portals
  if (details?.resourceType === 'media' && !NON_MEDIA_EXT.test(url)) return 'media';
  if (/octet-stream/.test(ct)) {
    if (MEDIA_EXT.test(url)) return 'media';
    if (details?.hasContentRange && (details.size || 0) >= 1024 * 1024 && !NON_MEDIA_EXT.test(url)) return 'media';
  }
  return null;
}

if (api.webRequest?.onSendHeaders) {
  const onSend = (d) => {
    if (d.tabId < 0) return;
    const hdrs = {};
    for (const h of d.requestHeaders || []) {
      const lower = (h.name || '').toLowerCase();
      if (SAFE_FORWARD_HEADERS.has(lower) && h.value) {
        hdrs[h.name] = h.value;
      }
    }
    const meta = { method: (d.method || 'GET').toUpperCase(), headers: hdrs, time: Date.now() };
    reqMetaById.set(d.requestId, meta);
    if (Object.keys(hdrs).length > 0 || meta.method !== 'GET') {
      headersByKey.set(normalizeKey(d.url), meta);
    }
    pruneReqCaches();
  };
  const filter = { urls: ['<all_urls>'], types: ['media', 'xmlhttprequest', 'other', 'object'] };
  try {
    api.webRequest.onSendHeaders.addListener(onSend, filter, ['requestHeaders', 'extraHeaders']);
  } catch {
    try { api.webRequest.onSendHeaders.addListener(onSend, filter, ['requestHeaders']); } catch {}
  }
}

if (api.webRequest?.onHeadersReceived) {
  api.webRequest.onHeadersReceived.addListener(
    (d) => {
      if (d.tabId < 0 || d.statusCode >= 400) return;
      // Clear captured streams only on a real top-level document load (never on SPA pushState route changes)
      if (d.type === 'main_frame' && d.frameId === 0) {
        clearMedia(d.tabId);
      }
      let host = '';
      try { host = new URL(d.url).hostname; } catch {}
      if (IGNORED_HOSTS.test(host)) return;
      const ct = headerVal(d.responseHeaders, 'content-type');
      const cd = headerVal(d.responseHeaders, 'content-disposition');
      const cdName = parseContentDispositionName(cd);
      let size = parseInt(headerVal(d.responseHeaders, 'content-length'), 10) || 0;
      const crHeader = headerVal(d.responseHeaders, 'content-range');
      const cr = crHeader.match(/\/(\d+)/);
      if (cr) size = parseInt(cr[1], 10);
      const kind = classify(d.url, ct, { resourceType: d.type, cdName, hasContentRange: !!crHeader, size });
      if (!kind) return;
      if (kind === 'media' && size > 0 && size < 300 * 1024) return;
      const reqMeta = reqMetaById.get(d.requestId);
      reqMetaById.delete(d.requestId);
      addMedia(d.tabId, {
        url: d.url,
        type: ct.split(';')[0].trim(),
        size,
        kind,
        frameId: d.frameId || 0,
        method: reqMeta?.method || (d.method || 'GET').toUpperCase(),
        headers: reqMeta?.headers,
        name: cdName || '',
        time: Date.now(),
      });
    },
    { urls: ['<all_urls>'], types: ['media', 'xmlhttprequest', 'other', 'object', 'main_frame'] },
    ['responseHeaders']
  );
}

api.tabs.onRemoved.addListener((tabId) => clearMedia(tabId));

function hostOf(rawUrl) {
  try { return new URL(rawUrl).hostname.toLowerCase(); } catch { return ''; }
}

function isGenericBasename(name) {
  const stem = String(name || '').replace(/\.[a-z0-9]{2,5}$/i, '').trim();
  return !stem || /^(master|index|playlist|manifest|stream|video|media|playback|download|content|file|\d+)$/i.test(stem);
}

// Selects the best replayable GET stream captured in a tab (preferring master HLS/DASH playlists, then largest media)
function pickBestStream(list) {
  const replayable = (list || []).filter((m) => (m.method || 'GET') === 'GET' && /^https?:/i.test(m.url));
  if (!replayable.length) return null;

  const manifests = replayable.filter((m) => m.kind === 'hls' || m.kind === 'dash');
  if (manifests.length) {
    const explicitMaster = manifests.find((m) => m.isMaster);
    if (explicitMaster) return explicitMaster;
    const urlMaster = manifests.find((m) => looksLikeMasterHlsUrl(m.url));
    if (urlMaster) return urlMaster;
    // Players fetch the master playlist right before variant renditions: within a 15 s window, pick the earliest manifest
    const newestTime = manifests[0].time || 0;
    const recentBatch = manifests.filter((m) => newestTime - (m.time || 0) < 15000 && !/audio[_-]|subtitles?|\.vtt/i.test(m.url));
    if (recentBatch.length) return recentBatch[recentBatch.length - 1];
    return manifests[0];
  }

  const mediaItems = replayable.filter((m) => m.kind === 'media');
  if (mediaItems.length) {
    return [...mediaItems].sort((a, b) => (b.size || 0) - (a.size || 0) || (b.time || 0) - (a.time || 0))[0];
  }
  return replayable[0];
}

async function dispatchStreamDownload({ streamUrl, entry, pageTitle, referer, quality }) {
  const key = normalizeKey(streamUrl);
  const cachedReq = headersByKey.get(key);
  const headers = { ...(cachedReq?.headers || {}), ...(entry?.headers || {}) };
  const isManifest = entry?.kind === 'hls' || entry?.kind === 'dash' || /\.(m3u8|mpd)(\?|#|$)/i.test(streamUrl);
  const cleanTitle = sanitizeTitleText(pageTitle || (entry?.name && !isGenericBasename(entry.name) ? entry.name : ''));

  if (KNOWN_YT_PLATFORMS.test(hostOf(streamUrl))) {
    return sendToApp({
      url: streamUrl,
      referer: referer || streamUrl,
      kind: quality === 'audio' ? 'audio' : 'video',
      quality: quality || 'best',
      headers,
    });
  }

  if (isManifest || quality === 'audio') {
    return sendToApp({
      url: streamUrl,
      title: cleanTitle,
      referer: referer || streamUrl,
      kind: quality === 'audio' ? 'audio' : 'video',
      quality: quality || 'best',
      estimatedBytes: entry?.size || 0,
      headers,
    });
  }

  // Direct progressive MP4/WebM/API video stream -> download via multi-segment SegmentedDownloader
  const rawName = (entry?.name && !isGenericBasename(entry.name)) ? entry.name : (cleanTitle || entry?.name || '');
  const filename = withExtension(rawName, streamUrl, entry?.type || 'video/mp4', 'media');
  return sendToApp({
    url: streamUrl,
    filename,
    referer: referer || streamUrl,
    kind: 'file',
    estimatedBytes: entry?.size || 0,
    headers,
  });
}

async function smartVideoDownload({ tabId, frameId, pageUrl, directUrl, pageTitle, referer, quality, estimatedBytes, fromContentScript }) {
  const effectiveReferer = referer || pageUrl || '';
  const pageHost = hostOf(pageUrl || effectiveReferer);

  // 1) Known yt-dlp platforms (YouTube, X, Instagram, Vimeo, etc.) always go straight to yt-dlp
  if (!directUrl && KNOWN_YT_PLATFORMS.test(pageHost)) {
    return sendToApp({
      url: pageUrl,
      referer: effectiveReferer,
      kind: quality === 'audio' ? 'audio' : 'video',
      quality: quality || 'best',
      estimatedBytes: estimatedBytes || 0,
    });
  }

  const list = await readMedia(tabId);

  // 2) Explicit stream URL (either chosen in menu/popup or direct <video src="https://...">)
  if (directUrl && /^https?:/i.test(directUrl)) {
    const key = normalizeKey(directUrl);
    const matched = list.find((m) => m.key === key || m.url === directUrl);
    return dispatchStreamDownload({
      streamUrl: directUrl,
      entry: matched || (estimatedBytes ? { size: estimatedBytes } : null),
      pageTitle,
      referer: effectiveReferer,
      quality,
    });
  }

  // 3) Generic / enterprise SPA page (e.g. blob: MSE player): use the best sniffed network stream for this frame/tab
  const frameMatches = (frameId && frameId > 0) ? list.filter((m) => m.frameId === frameId) : [];
  const best = pickBestStream(frameMatches.length ? frameMatches : list);
  if (best) {
    return dispatchStreamDownload({
      streamUrl: best.url,
      entry: best,
      pageTitle: pageTitle || best.name,
      referer: effectiveReferer,
      quality,
    });
  }

  // 4) No GET stream sniffed yet: let the content script check in-memory Blob (POST/createObjectURL) or embedded iframes
  if (fromContentScript) {
    return { ok: false, tryBlobFallback: true };
  }

  if (tabId >= 0 && api.tabs?.sendMessage) {
    try {
      const tabRes = await new Promise((resolve) => {
        api.tabs.sendMessage(tabId, { type: 'extractOrSaveTabVideo', quality: quality || 'best' }, (r) => {
          resolve(api.runtime.lastError ? null : r);
        });
      });
      if (tabRes && tabRes.savedBlob) {
        return { ok: true, savedBlob: true };
      }
      if (tabRes && tabRes.directUrl && /^https?:/i.test(tabRes.directUrl)) {
        return dispatchStreamDownload({
          streamUrl: tabRes.directUrl,
          entry: null,
          pageTitle: tabRes.title || pageTitle,
          referer: tabRes.referer || effectiveReferer,
          quality,
        });
      }
    } catch {}
  }

  // 5) Ultimate fallback: pass page URL to yt-dlp generic extractor
  if (pageUrl && /^https?:/i.test(pageUrl)) {
    return sendToApp({
      url: pageUrl,
      title: sanitizeTitleText(pageTitle),
      referer: effectiveReferer,
      kind: quality === 'audio' ? 'audio' : 'video',
      quality: quality || 'best',
    });
  }
  return failure('app error');
}

// ---------- Context menu ----------
const menus = api.contextMenus || api.menus;
function createMenus() {
  if (!menus) return;
  let created = false;
  const create = () => {
    if (created) return;
    created = true;
    try {
      menus.create({ id: 'dm-link', title: t('menuDownloadLink'), contexts: ['link', 'video', 'audio', 'image'] });
      menus.create({ id: 'dm-page-video', title: t('menuPageVideo'), contexts: ['page', 'video', 'frame', 'action'] });
    } catch {}
  };
  // Chrome/Safari take a callback; Firefox's browser.menus returns a promise.
  try {
    const r = IS_FIREFOX ? menus.removeAll() : menus.removeAll(create);
    if (r && typeof r.then === 'function') r.then(create, create);
  } catch { create(); }
}
async function initServiceWorker() {
  createMenus();
  if (HAS_SESSION_STORAGE) {
    // Older versions kept the token in storage.local, which content scripts can read
    try { await api.storage.local.remove(['bridgeToken', 'token']); } catch {}
  }
  const token = await getAuthToken();
  if (!token) {
    await requestTokenFromNativeHost();
  }
  await ping();
}

api.runtime.onInstalled.addListener(() => { initServiceWorker(); });
api.runtime.onStartup?.addListener(() => { initServiceWorker(); });
initServiceWorker();
menus?.onClicked.addListener((info, tab) => {
  if (info.menuItemId === 'dm-link') {
    const url = info.linkUrl || info.srcUrl;
    if (url && /^https?:/i.test(url)) {
      sendToApp({ url, referer: info.pageUrl || tab?.url, kind: 'file' });
    } else if (info.pageUrl || tab?.url) {
      smartVideoDownload({
        tabId: tab ? tab.id : -1,
        frameId: info.frameId || 0,
        pageUrl: info.frameUrl || info.pageUrl || tab?.url,
        pageTitle: tab?.title || '',
        referer: info.pageUrl || tab?.url,
        quality: 'best',
      });
    }
  } else if (info.menuItemId === 'dm-page-video') {
    const pageUrl = info.frameUrl || info.pageUrl || tab?.url;
    if (pageUrl) {
      smartVideoDownload({
        tabId: tab ? tab.id : -1,
        frameId: info.frameId || 0,
        pageUrl,
        directUrl: (info.srcUrl && /^https?:/i.test(info.srcUrl)) ? info.srcUrl : '',
        pageTitle: tab?.title || '',
        referer: info.pageUrl || tab?.url || pageUrl,
        quality: 'best',
      });
    }
  }
});

// ---------- Popup / content script messages ----------
api.runtime.onMessage.addListener((msg, sender, sendResponse) => {
  (async () => {
    try {
      if (sender.id && sender.id !== api.runtime.id) return;
      switch (msg?.type) {
        case 'status': {
          const settings = await getSettings();
          const app = await ping(settings);
          const cached = app ? null : (await api.storage.local.get('captureExtensions')).captureExtensions;
          sendResponse({
            online: !!app, authState: lastPingStatus, app, settings, clickIntercept: !api.downloads?.onDeterminingFilename, isSafari: IS_SAFARI,
            canLaunch: !!api.runtime.sendNativeMessage, captureExtensions: (app && app.captureExtensions) || cached || [],
          });
          break;
        }
        case 'getMedia': {
          const targetTabId = sender.tab ? sender.tab.id : msg.tabId;
          sendResponse(await readMedia(targetTabId));
          break;
        }
        case 'downloads': {
          if (sender.tab) throw new Error('Unauthorized');
          sendResponse(await getDownloads());
          break;
        }
        case 'action': {
          if (sender.tab) throw new Error('Unauthorized');
          sendResponse(await downloadAction(msg.id, msg.action));
          break;
        }
        case 'download': sendResponse(await sendToApp(msg)); break;
        case 'smartVideoDownload': {
          const tabId = sender.tab ? sender.tab.id : msg.tabId;
          const frameId = sender.tab ? (sender.frameId || 0) : (msg.frameId || 0);
          sendResponse(await smartVideoDownload({
            tabId,
            frameId,
            pageUrl: msg.pageUrl || msg.url || sender.tab?.url || '',
            directUrl: msg.directUrl || '',
            pageTitle: msg.pageTitle || sender.tab?.title || '',
            referer: msg.referer || sender.tab?.url || msg.pageUrl || '',
            quality: msg.quality || 'best',
            estimatedBytes: msg.estimatedBytes || 0,
            fromContentScript: !!sender.tab,
          }));
          break;
        }
        case 'overlayVisibility': {
          const cur = await getSettings();
          const hosts = Array.isArray(cur.disabledHosts) ? [...cur.disabledHosts] : [];
          if (msg.action === 'disableGlobal') {
            await setSettings({ showOverlay: false });
          } else if (msg.action === 'enableGlobal') {
            await setSettings({ showOverlay: true });
          } else if (msg.host) {
            const h = String(msg.host).toLowerCase().trim();
            if (h) {
              const filtered = hosts.filter((x) => x !== h);
              if (msg.disable) filtered.push(h);
              await setSettings({ disabledHosts: filtered });
            }
          }
          sendResponse({ ok: true, settings: await getSettings() });
          break;
        }
        case 'setSettings': {
          if (sender.tab) throw new Error('Unauthorized');
          await setSettings(msg.settings || {});
          sendResponse({ ok: true });
          break;
        }
        case 'launchApp': {
          if (sender.tab) throw new Error('Unauthorized');
          sendResponse({ ok: await launchApp() });
          break;
        }
        case 'pageMedia': {
          if (sender.tab) {
            for (const m of msg.items || []) {
              const explicitKind = (m.kind === 'hls' || m.kind === 'dash' || m.kind === 'media') ? m.kind : null;
              const kind = explicitKind || classify(m.url, m.type || '');
              if (kind || MEDIA_EXT.test(m.url)) {
                await addMedia(sender.tab.id, {
                  url: m.url,
                  type: m.type || '',
                  size: m.size || 0,
                  kind: kind || 'media',
                  frameId: sender.frameId || 0,
                  method: m.method || 'GET',
                  isMaster: !!m.isMaster,
                  heights: m.heights || [],
                  time: Date.now(),
                  name: m.name || '',
                });
              }
            }
          }
          sendResponse({ ok: true });
          break;
        }
        default: sendResponse(null);
      }
    } catch (e) {
      sendResponse({ ok: false, error: String(e) });
    }
  })();
  return true;
});
