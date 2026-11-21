// HB Download Manager — content script
// 1) Intercepts download clicks (fallback / browser-independent).
// 2) Reports <video>/<audio>/<source> URLs on the page to the background script.
// 3) IDM-Style Floating Video Download Button Overlay over all detected video players!

(() => {
  'use strict';
  const api = typeof browser !== 'undefined' ? browser : chrome;
  const t = (k, subs) => { try { return api.i18n.getMessage(k, subs) || k; } catch { return k; } };
  // Localized text for a background reply that is not ok (the background maps its error codes)
  const errText = (r) => (r && r.message) || t('errNoAnswer');
  const DL_EXT = /\.(zip|rar|7z|tar|gz|tgz|bz2|xz|dmg|pkg|iso|exe|msi|apk|deb|rpm|pdf|epub|mobi|doc|docx|xls|xlsx|ppt|pptx|mp4|mkv|avi|mov|webm|mp3|flac|wav|m4a|aac|ogg|jar|bin|img|csv|psd|ai|ttf|otf|woff2?)(\?|#|$)/i;

  let state = { online: false, clickIntercept: false, settings: { intercept: true, showOverlay: true, disabledHosts: [] } };
  const IS_FIREFOX = typeof browser !== 'undefined' && String(browser.runtime.getURL('')).startsWith('moz-extension:');
  const dismissedVideos = new WeakMap(); // video -> key when dismissed via X button
  const blobMetaMap = new Map();         // blobUrl -> { isBlob, isMSE, size, type }

  function isOverlayEnabledForPage() {
    if (state.settings && state.settings.showOverlay === false) return false;
    const host = location.hostname.toLowerCase();
    const disabled = state.settings && Array.isArray(state.settings.disabledHosts) ? state.settings.disabledHosts : [];
    return !disabled.includes(host);
  }

  function removeAllOverlays() {
    queryAllDeep(document, '.hbdm-video-overlay-host').forEach((el) => el.remove());
    document.querySelectorAll('.hbdm-x-action-btn').forEach((el) => el.remove());
  }

  function refresh() {
    const apply = (r) => {
      if (!r) return;
      state = r;
      if (!isOverlayEnabledForPage()) removeAllOverlays();
    };
    try {
      if (IS_FIREFOX) {
        browser.runtime.sendMessage({ type: 'status' }).then(apply, () => {});
      } else {
        api.runtime.sendMessage({ type: 'status' }, (r) => { if (!api.runtime.lastError) apply(r); });
      }
    } catch {}
  }
  refresh();
  setInterval(refresh, 30000);

  if (api.storage?.onChanged) {
    api.storage.onChanged.addListener((changes, area) => {
      if (area === 'local' && changes.settings && changes.settings.newValue) {
        state.settings = { ...state.settings, ...changes.settings.newValue };
        if (!isOverlayEnabledForPage()) {
          removeAllOverlays();
        } else {
          scanVideos();
        }
      }
    });
  }

  function send(msg) {
    return new Promise((resolve) => {
      try {
        if (IS_FIREFOX) browser.runtime.sendMessage(msg).then(resolve, () => resolve(null));
        else api.runtime.sendMessage(msg, (r) => resolve(api.runtime.lastError ? null : r));
      } catch { resolve(null); }
    });
  }

  // ---------- 1. Click Interception ----------
  let passThrough = null;
  document.addEventListener('click', (e) => {
    const a = e.target && e.target.closest ? e.target.closest('a[href]') : null;
    if (a && a === passThrough) {
      passThrough = null;
      return;
    }
    if (!e.isTrusted) return;
    if (!a) return;
    // YouTube ve video akış sayfalarında link tıklamalarını kesinlikle engelleme
    if (/youtube\.com|youtu\.be/i.test(location.hostname)) return;

    if (!state.clickIntercept || !state.settings?.intercept) return;
    if (!state.online && !(state.canLaunch && state.settings?.autoLaunch)) return;
    if (e.defaultPrevented || e.button !== 0 || e.metaKey || e.ctrlKey || e.altKey || e.shiftKey) return;
    const href = a.href;
    if (!/^https?:/i.test(href)) return;
    const list = state.captureExtensions || [];
    const m = href.split(/[?#]/)[0].match(/\.([a-z0-9]{1,8})$/i);
    const ext = m ? m[1].toLowerCase() : '';
    if (list.length ? !(ext && list.includes(ext)) : !(a.hasAttribute('download') || DL_EXT.test(href))) return;
    e.preventDefault();
    e.stopPropagation();
    const downloadAttr = a.getAttribute('download');
    const filename = (downloadAttr && downloadAttr.trim()) ? downloadAttr.trim() : '';
    send({ type: 'download', url: href, filename, referer: location.href, kind: 'file' }).then((r) => {
      if (r && r.ok) { if (!state.online) refresh(); return; }
      passThrough = a;
      a.click();
    });
  }, true);

  // ---------- 2. Media Sniffing Scanner & Deep Shadow DOM / MAIN-World Bridge ----------
  const reported = new Set();
  const STREAM_RES_EXT = /\.(m3u8|mpd|mp4|m4v|webm|mkv|mov|mp3|m4a|aac|ogg|opus|wav|flac)(\?|#|$)/i;
  const EMBED_PLAYER_HOST = /(^|\.)(vimeo\.com|youtube\.com|youtube-nocookie\.com|youtu\.be|dailymotion\.com|mediadelivery\.net|cloudflarestream\.com|wistia\.net|jwplatform\.com|kaltura\.com|panopto\.com)$/i;

  function queryAllDeep(root, selector, depth = 0) {
    const out = [];
    if (!root || !root.querySelectorAll || depth > 4) return out;
    try {
      root.querySelectorAll(selector).forEach((el) => out.push(el));
      root.querySelectorAll('*').forEach((el) => {
        if (el.shadowRoot) {
          queryAllDeep(el.shadowRoot, selector, depth + 1).forEach((sub) => out.push(sub));
        }
      });
    } catch {}
    return out;
  }

  function reportPageMediaItems(items) {
    if (!items || !items.length) return;
    try { api.runtime.sendMessage({ type: 'pageMedia', items }); } catch {}
  }

  window.addEventListener('HBDM_BLOB_META', (e) => {
    const d = e && e.detail;
    if (!d || !d.blobUrl) return;
    if (blobMetaMap.size > 40 && !blobMetaMap.has(d.blobUrl)) {
      const oldest = blobMetaMap.keys().next().value;
      if (oldest) blobMetaMap.delete(oldest);
    }
    blobMetaMap.set(d.blobUrl, d);
  });

  window.addEventListener('HBDM_STREAM_DETECTED', (e) => {
    const d = e && e.detail;
    if (!d || !d.url || !/^https?:/i.test(d.url)) return;
    reportPageMediaItems([{
      url: d.url,
      type: d.type || '',
      size: d.size || 0,
      kind: d.kind || '',
      method: d.method || 'GET',
      isMaster: !!d.isMaster,
      heights: Array.isArray(d.heights) ? d.heights : [],
      name: document.title ? document.title.slice(0, 100) : '',
    }]);
  });

  // Replay any streams/blobs captured at document_start before content.js mounted
  try { window.dispatchEvent(new CustomEvent('HBDM_SYNC_MEDIA_HOOK')); } catch {}

  function scanMedia() {
    const items = [];
    const pageTitle = document.title ? document.title.slice(0, 100) : '';
    queryAllDeep(document, 'video, audio, source').forEach((el) => {
      if (el.closest && el.closest('.video-ads, .ytp-ad-player-overlay, [class*="ad-container"]')) return;
      const src = el.currentSrc || el.src || el.getAttribute('src');
      if (!src || !/^https?:/i.test(src) || reported.has(src)) return;
      reported.add(src);
      items.push({ url: src, type: el.getAttribute('type') || '', name: pageTitle });
    });

    try {
      const perfEntries = performance.getEntriesByType ? performance.getEntriesByType('resource') : [];
      for (const p of perfEntries) {
        const u = p && p.name;
        if (!u || !/^https?:/i.test(u) || reported.has(u)) continue;
        const ct = String(p.contentType || '').toLowerCase();
        const isMediaInit = p.initiatorType === 'video' || p.initiatorType === 'audio';
        const isMediaCt = /^(video|audio)\/(?!mp2t|iso\.segment)|mpegurl|dash\+xml/.test(ct);
        if (STREAM_RES_EXT.test(u) || isMediaInit || isMediaCt) {
          if (/\.(ts|m4s|m4f|cmfv|cmfa|fmp4|init)(\?|#|$)/i.test(u)) continue;
          reported.add(u);
          items.push({
            url: u,
            type: ct,
            size: p.encodedBodySize || p.transferSize || 0,
            name: pageTitle,
          });
        }
      }
    } catch {}

    reportPageMediaItems(items);
  }
  scanMedia();
  document.addEventListener('play', scanMedia, true);
  document.addEventListener('loadedmetadata', scanMedia, true);
  let n = 0;
  const iv = setInterval(() => { scanMedia(); if (++n > 20) clearInterval(iv); }, 3000);

  async function trySaveInMemoryBlob(video) {
    const src = video ? (video.currentSrc || video.src || '') : '';
    if (!src || !src.startsWith('blob:')) return false;
    const meta = blobMetaMap.get(src);
    if (meta && meta.isMSE && !meta.isBlob) return false;

    try {
      const r = await fetch(src, { method: 'GET' });
      if (!r || !r.ok) return false;
      const ct = (r.headers.get('content-type') || meta?.type || 'video/mp4').toLowerCase();
      let ext = 'mp4';
      if (ct.includes('webm')) ext = 'webm';
      else if (ct.includes('quicktime')) ext = 'mov';
      else if (ct.includes('x-matroska')) ext = 'mkv';
      else if (ct.includes('mpeg') && ct.startsWith('audio/')) ext = 'mp3';
      const baseTitle = (document.title || 'video').replace(/[\/:*?"<>|\x00-\x1f]+/g, ' ').replace(/\s+/g, ' ').trim().slice(0, 100) || 'video';
      const a = document.createElement('a');
      a.href = src;
      a.download = `${baseTitle}.${ext}`;
      a.style.display = 'none';
      (document.body || document.documentElement).appendChild(a);
      passThrough = a;
      a.click();
      setTimeout(() => { try { a.remove(); } catch {} }, 1000);
      return true;
    } catch {
      return false;
    }
  }

  function findEmbeddedPlayerUrl(contextEl) {
    const scope = (contextEl && contextEl.closest && contextEl.closest('article, main, section, .player')) || document;
    const iframes = queryAllDeep(scope, 'iframe[src]');
    for (const ifr of iframes) {
      const src = ifr.src || ifr.getAttribute('src') || '';
      if (!/^https?:/i.test(src)) continue;
      try {
        const h = new URL(src).hostname.toLowerCase();
        if (EMBED_PLAYER_HOST.test(h)) return src;
      } catch {}
    }
    return '';
  }

  api.runtime.onMessage?.addListener((msg, _sender, sendResponse) => {
    if (msg && msg.type === 'extractOrSaveTabVideo') {
      (async () => {
        const videos = queryAllDeep(document, 'video').filter((v) => isMainVideo(v, true));
        const primary = videos[0] || queryAllDeep(document, 'video')[0] || null;
        if (primary) {
          const src = primary.currentSrc || primary.src || '';
          if (src && /^https?:/i.test(src)) {
            sendResponse({ directUrl: src, title: document.title || '', referer: location.href });
            return;
          }
          if (src && src.startsWith('blob:') && msg.quality !== 'audio') {
            if (await trySaveInMemoryBlob(primary)) {
              sendResponse({ savedBlob: true });
              return;
            }
          }
        }
        const embed = findEmbeddedPlayerUrl(primary);
        if (embed) {
          sendResponse({ directUrl: embed, title: document.title || '', referer: location.href });
          return;
        }
        sendResponse(null);
      })();
      return true;
    }
    return false;
  });

  // ---------- 3. IDM-Style Floating Video Download Button Overlay ----------
  const KNOWN_PLATFORMS = /(youtube\.com|youtu\.be|vimeo\.com|dailymotion\.com|twitter\.com|x\.com|facebook\.com|fb\.watch|instagram\.com|tiktok\.com|twitch\.tv|reddit\.com)/i;

  function getCanonicalVideoUrl(video) {
    const host = location.hostname.toLowerCase();

    // 1) YouTube: Reklam oynuyor olsa bile her zaman asıl videonun URL'sini al!
    if (/youtube\.com|youtu\.be/i.test(host)) {
      const v = new URLSearchParams(location.search).get('v');
      if (v) return 'https://www.youtube.com/watch?v=' + v;
      if (location.pathname.startsWith('/shorts/')) {
        return 'https://www.youtube.com' + location.pathname;
      }
      return location.href;
    }

    // 2) X (Twitter): Ana sayfa feed'inde veya arama sonuçlarındayken tweet permalink'ini bul
    if (/x\.com|twitter\.com/i.test(host)) {
      if (/\/status\/\d+/i.test(location.pathname)) {
        const m = location.pathname.match(/^(\/[^\/]+\/status\/\d+)/i);
        if (m) return 'https://x.com' + m[1];
        return location.href.split('?')[0];
      }
      const tweet = video ? (video.closest('article[data-testid="tweet"]') || video.closest('article')) : null;
      if (tweet) {
        const timeLink = tweet.querySelector('time')?.closest('a[href*="/status/"]');
        const statusLink = timeLink || tweet.querySelector('a[href*="/status/"]');
        if (statusLink && statusLink.getAttribute('href')) {
          const raw = statusLink.getAttribute('href');
          const clean = raw.split('?')[0].replace(/\/photo\/\d+|\/video\/\d+/, '');
          return clean.startsWith('http') ? clean : ('https://x.com' + clean);
        }
      }
      return location.href;
    }

    // 3) Instagram: Feed veya Reels listesindeyken asıl post/reel bağlantısını bul
    if (/instagram\.com/i.test(host)) {
      const pathMatch = location.pathname.match(/\/(reel|p)\/([A-Za-z0-9_-]+)/i);
      if (pathMatch) {
        return 'https://www.instagram.com/' + pathMatch[1] + '/' + pathMatch[2] + '/';
      }
      const container = video ? (video.closest('article') || video.closest('div[role="dialog"]') || video.closest('main') || video.parentElement) : null;
      if (container) {
        const postLink = container.querySelector('a[href*="/reel/"], a[href*="/p/"]');
        if (postLink && postLink.getAttribute('href')) {
          const raw = postLink.getAttribute('href');
          const m = raw.match(/\/(reel|p)\/([A-Za-z0-9_-]+)/i);
          if (m) return 'https://www.instagram.com/' + m[1] + '/' + m[2] + '/';
          return postLink.href.split('?')[0];
        }
      }
      const src = video ? (video.currentSrc || video.src || '') : '';
      if (src && /^https?:/i.test(src) && !src.startsWith('blob:')) {
        return src;
      }
      return location.href;
    }

    // 4) Facebook: Feed'de veya Watch'tayken video permalink'ini bul
    if (/facebook\.com|fb\.watch/i.test(host)) {
      const v = new URLSearchParams(location.search).get('v');
      if (v) return 'https://www.facebook.com/watch/?v=' + v;
      if (/\/reel\/\d+/i.test(location.pathname) || /\/videos\/\d+/i.test(location.pathname)) {
        return 'https://www.facebook.com' + location.pathname.split('?')[0];
      }
      const feedPost = video ? (video.closest('div[role="article"], div[data-pagelet*="FeedUnit"]') || video.closest('div[data-video-id]') || video.parentElement) : null;
      if (feedPost) {
        const link = feedPost.querySelector('a[href*="/videos/"], a[href*="/watch/"], a[href*="/reel/"], a[href*="permalink"], a[href*="/posts/"]');
        if (link && link.href) {
          return link.href.split('&')[0];
        }
      }
      return location.href;
    }

    if (KNOWN_PLATFORMS.test(host)) {
      return location.href;
    }

    const src = video ? (video.currentSrc || video.src || '') : '';
    if (src && /^https?:/i.test(src) && !src.startsWith('blob:')) {
      return src;
    }
    return location.href;
  }

  const OVERLAY_CSS = `
    :host {
      position: absolute !important;
      top: 14px !important;
      right: 14px !important;
      z-index: 2147483647 !important;
      display: inline-block !important;
      width: auto !important;
      height: auto !important;
      font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, "Helvetica Neue", Arial, sans-serif !important;
      font-size: 13px !important;
      line-height: 1.2 !important;
      user-select: none !important;
      pointer-events: none !important;
      opacity: 0.95 !important;
      visibility: visible !important;
      transition: opacity 0.2s ease, transform 0.2s ease !important;
    }
    :host(:hover), :host(.hbdm-menu-open) {
      opacity: 1 !important;
      transform: scale(1.02) !important;
    }
    .hbdm-bar {
      display: inline-flex !important;
      align-items: stretch !important;
      background: linear-gradient(135deg, #0078d4 0%, #005a9e 100%) !important;
      color: #ffffff !important;
      border-radius: 6px !important;
      box-shadow: 0 4px 16px rgba(0, 0, 0, 0.65), 0 0 0 1px rgba(255, 255, 255, 0.3) !important;
      cursor: pointer !important;
      backdrop-filter: blur(8px) !important;
      position: relative !important;
      pointer-events: auto !important;
      transition: background 0.2s, box-shadow 0.2s, transform 0.15s !important;
    }
    .hbdm-bar:hover {
      box-shadow: 0 6px 22px rgba(0, 120, 212, 0.75), 0 0 0 1px rgba(255, 255, 255, 0.5) !important;
    }
    .hbdm-btn-main {
      display: flex !important;
      align-items: center !important;
      gap: 6px !important;
      padding: 7px 12px !important;
      font-weight: 600 !important;
      border-top-left-radius: 5px !important;
      border-bottom-left-radius: 5px !important;
      transition: background 0.15s !important;
    }
    .hbdm-btn-main:hover {
      background: rgba(255, 255, 255, 0.18) !important;
    }
    .hbdm-icon {
      width: 16px !important;
      height: 16px !important;
      fill: currentColor !important;
      flex-shrink: 0 !important;
    }
    .hbdm-text {
      white-space: nowrap !important;
      letter-spacing: 0.2px !important;
    }
    .hbdm-toggle {
      display: flex !important;
      align-items: center !important;
      justify-content: center !important;
      padding: 7px 8px !important;
      border-left: 1px solid rgba(255, 255, 255, 0.25) !important;
      transition: background 0.15s !important;
    }
    .hbdm-toggle:hover {
      background: rgba(255, 255, 255, 0.22) !important;
    }
    .hbdm-close {
      display: flex !important;
      align-items: center !important;
      justify-content: center !important;
      padding: 7px 8px !important;
      border-left: 1px solid rgba(255, 255, 255, 0.22) !important;
      border-top-right-radius: 5px !important;
      border-bottom-right-radius: 5px !important;
      opacity: 0.85 !important;
      transition: background 0.15s, opacity 0.15s !important;
    }
    .hbdm-close:hover {
      background: rgba(235, 64, 52, 0.78) !important;
      opacity: 1 !important;
    }
    .hbdm-close-icon {
      width: 12px !important;
      height: 12px !important;
      fill: currentColor !important;
    }
    .hbdm-arrow {
      width: 14px !important;
      height: 14px !important;
      fill: currentColor !important;
    }
    .hbdm-menu {
      display: none;
      position: absolute !important;
      top: calc(100% + 6px) !important;
      right: 0 !important;
      min-width: 295px !important;
      max-height: 410px !important;
      overflow-y: auto !important;
      background: #1e1e1e !important;
      border: 1px solid #3c3c3c !important;
      border-radius: 6px !important;
      box-shadow: 0 8px 28px rgba(0, 0, 0, 0.85) !important;
      padding: 6px !important;
      z-index: 2147483647 !important;
    }
    .hbdm-menu.hbdm-open {
      display: block !important;
      animation: hbdm-anim 0.15s ease !important;
    }
    @keyframes hbdm-anim {
      from { opacity: 0; transform: translateY(-4px); }
      to { opacity: 1; transform: translateY(0); }
    }
    .hbdm-item {
      display: flex !important;
      align-items: center !important;
      justify-content: space-between !important;
      gap: 8px !important;
      padding: 8px 10px !important;
      border-radius: 4px !important;
      font-size: 12px !important;
      font-weight: 500 !important;
      color: #e0e0e0 !important;
      cursor: pointer !important;
      transition: background 0.15s, color 0.15s !important;
    }
    .hbdm-item.hbdm-item-subtle {
      color: #a8a8b0 !important;
      font-size: 11.5px !important;
      padding: 6px 10px !important;
    }
    .hbdm-item.hbdm-item-subtle:hover {
      background: rgba(255, 255, 255, 0.1) !important;
      color: #ffffff !important;
    }
    .hbdm-item-left {
      display: flex !important;
      align-items: center !important;
      gap: 8px !important;
      min-width: 0 !important;
    }
    .hbdm-item-label {
      overflow: hidden !important;
      text-overflow: ellipsis !important;
      white-space: nowrap !important;
    }
    .hbdm-item-badge {
      font-size: 10px !important;
      font-weight: 600 !important;
      padding: 2px 6px !important;
      background: rgba(255, 255, 255, 0.12) !important;
      border-radius: 3px !important;
      color: #79c0ff !important;
    }
    .hbdm-item:hover {
      background: #094771 !important;
      color: #ffffff !important;
    }
    .hbdm-item:hover .hbdm-item-badge {
      background: #1177bb !important;
      color: #ffffff !important;
    }
    .hbdm-divider {
      height: 1px !important;
      background: #333333 !important;
      margin: 4px 0 !important;
    }
    .hbdm-success {
      background: linear-gradient(135deg, #2ebd59 0%, #28a745 100%) !important;
    }
  `;

  let currentYtData = null;
  window.addEventListener('HBDM_YT_STREAM_DATA', (e) => {
    if (e.detail && Array.isArray(e.detail.adaptiveFormats)) {
      currentYtData = e.detail;
      document.querySelectorAll('.hbdm-video-overlay-host').forEach((host) => {
        if (typeof host.updateQualityMenu === 'function') {
          host.updateQualityMenu(currentYtData);
        }
      });
    }
  });

  function formatBytes(bytes) {
    if (!bytes || isNaN(bytes) || bytes <= 0) return '';
    const units = ['B', 'KB', 'MB', 'GB'];
    let i = 0;
    let val = bytes;
    while (val >= 1024 && i < units.length - 1) {
      val /= 1024;
      i++;
    }
    return val.toFixed(i === 0 ? 0 : (val >= 100 ? 0 : 1)) + ' ' + units[i];
  }

  function getQualityMeta(height) {
    const h = parseInt(height, 10);
    if (h >= 4320) return { icon: '👑', label: '8K Ultra HD', badge: '8K UHD' };
    if (h >= 2160) return { icon: '🌟', label: '4K Ultra HD', badge: '4K UHD' };
    if (h >= 1440) return { icon: '🎬', label: '2K Quad HD', badge: '1440p QHD' };
    if (h >= 1080) return { icon: '🎬', label: t('qFullHd'), badge: '1080p FHD' };
    if (h >= 720)  return { icon: '📺', label: t('qHd'), badge: '720p HD' };
    if (h >= 480)  return { icon: '📱', label: t('qStandard'), badge: '480p' };
    if (h >= 360)  return { icon: '📱', label: t('qLow'), badge: '360p' };
    return { icon: '📱', label: t('qOther', [String(h)]), badge: `${h}p` };
  }

  function getVideoScore(f) {
    const mime = (f.mimeType || '').toLowerCase();
    const isMp4 = mime.includes('video/mp4');
    let codecRank = 0;
    if (mime.includes('av01')) codecRank = 300;       // AV1 in MP4 (yt-dlp default #1)
    else if (mime.includes('avc1') || mime.includes('h264')) codecRank = 200;  // H.264 in MP4
    else if (mime.includes('vp9') || mime.includes('vp09')) codecRank = 100;   // VP9 in WebM
    else codecRank = 50;

    const containerRank = isMp4 ? 40 : 0;
    const fpsBonus = (f.fps && f.fps >= 60) ? 5 : 0;
    return codecRank + containerRank + fpsBonus;
  }

  function getAudioScore(f) {
    const mime = (f.mimeType || '').toLowerCase();
    const isM4a = mime.includes('audio/mp4') || mime.includes('m4a');
    const bitrate = f.bitrate || 0;
    return (isM4a ? 10000000 : 0) + bitrate;
  }

  function createMenuItem(opts) {
    const item = document.createElement('div');
    item.className = 'hbdm-item' + (opts.subtle ? ' hbdm-item-subtle' : '');
    if (opts.action) item.setAttribute('data-action', opts.action);
    if (opts.quality) item.setAttribute('data-quality', opts.quality);
    if (opts.streamUrl) item.setAttribute('data-stream-url', opts.streamUrl);
    if (opts.estimatedBytes !== undefined && opts.estimatedBytes !== null) {
      item.setAttribute('data-estimated-bytes', String(opts.estimatedBytes));
    }

    const left = document.createElement('div');
    left.className = 'hbdm-item-left';

    const iconSpan = document.createElement('span');
    iconSpan.textContent = opts.icon || '';

    const labelSpan = document.createElement('span');
    labelSpan.className = 'hbdm-item-label';
    labelSpan.textContent = opts.label || '';

    left.appendChild(iconSpan);
    left.appendChild(labelSpan);
    item.appendChild(left);

    if (opts.badge) {
      const badgeSpan = document.createElement('span');
      badgeSpan.className = 'hbdm-item-badge';
      badgeSpan.textContent = opts.badge;
      item.appendChild(badgeSpan);
    }
    return item;
  }

  function createMenuDivider() {
    const div = document.createElement('div');
    div.className = 'hbdm-divider';
    return div;
  }

  function appendHideMenuOptions(menu) {
    menu.appendChild(createMenuDivider());
    menu.appendChild(createMenuItem({
      action: 'hide-video',
      icon: '🙈',
      label: t('ovHideVideo'),
      subtle: true,
    }));
    if (location.hostname) {
      menu.appendChild(createMenuItem({
        action: 'hide-site',
        icon: '🚫',
        label: t('ovHideSite', [location.hostname.replace(/^www\./i, '')]),
        subtle: true,
      }));
    }
    menu.appendChild(createMenuItem({
      action: 'hide-global',
      icon: '⏸️',
      label: t('ovHideGlobal'),
      subtle: true,
    }));
  }

  function populateQualityMenu(menu, ytData, tabStreams) {
    while (menu.firstChild) menu.removeChild(menu.firstChild);

    if (ytData && Array.isArray(ytData.adaptiveFormats) && ytData.adaptiveFormats.length > 0) {
      const formats = ytData.adaptiveFormats;

      // yt-dlp bestaudio[ext=m4a] matches audio/mp4 (e.g. itag 140)
      let bestAudioBytes = 0;
      let bestAudioFmt = null;
      formats.filter(f => f.mimeType && f.mimeType.startsWith('audio/')).forEach(f => {
        const score = getAudioScore(f);
        if (!bestAudioFmt || score > bestAudioFmt.score) {
          const bytes = parseInt(f.contentLength || (f.bitrate && f.approxDurationMs ? (f.bitrate * f.approxDurationMs / 8000) : 0), 10);
          bestAudioFmt = { format: f, score: score, bytes: bytes };
          bestAudioBytes = bytes;
        }
      });

      // Group video formats by height using exact yt-dlp format priority
      const videoFormatsByHeight = {};
      formats.filter(f => f.height && f.height >= 144).forEach(f => {
        const h = f.height;
        const score = getVideoScore(f);
        const bytes = parseInt(f.contentLength || (f.bitrate && f.approxDurationMs ? (f.bitrate * f.approxDurationMs / 8000) : 0), 10);
        if (!videoFormatsByHeight[h] || score > videoFormatsByHeight[h].score) {
          videoFormatsByHeight[h] = {
            height: h,
            score: score,
            bytes: bytes,
            qualityLabel: f.qualityLabel || `${h}p`,
            fps: f.fps || 30
          };
        }
      });

      const heights = Object.keys(videoFormatsByHeight).map(Number).sort((a, b) => b - a);

      if (heights.length > 0) {
        const maxHeight = heights[0];
        const maxMeta = getQualityMeta(maxHeight);
        const maxTotal = (videoFormatsByHeight[maxHeight].bytes || 0) + bestAudioBytes;
        const maxSizeStr = formatBytes(maxTotal);

        menu.appendChild(createMenuItem({
          action: 'download',
          quality: 'best',
          estimatedBytes: maxTotal,
          icon: '🌟',
          label: t('qBestWith', [maxMeta.badge]),
          badge: maxSizeStr ? '~' + maxSizeStr : maxMeta.badge
        }));
        menu.appendChild(createMenuDivider());

        heights.forEach(h => {
          const item = videoFormatsByHeight[h];
          const meta = getQualityMeta(h);
          const totalBytes = (item.bytes || 0) + bestAudioBytes;
          const sizeStr = formatBytes(totalBytes);
          const badgeText = sizeStr ? `~${sizeStr}` : (item.qualityLabel || `${h}p`);

          menu.appendChild(createMenuItem({
            action: 'download',
            quality: String(h),
            estimatedBytes: totalBytes,
            icon: meta.icon,
            label: `${meta.label} (${item.qualityLabel || h + 'p'})`,
            badge: badgeText
          }));
        });
      }

      menu.appendChild(createMenuDivider());
      menu.appendChild(createMenuItem({
        action: 'download-audio',
        quality: 'audio',
        estimatedBytes: bestAudioBytes,
        icon: '🎵',
        label: t('qAudioOnly'),
        badge: bestAudioBytes ? '~' + formatBytes(bestAudioBytes) : 'MP3'
      }));
      menu.appendChild(createMenuItem({
        action: 'copy',
        icon: '📋',
        label: t('qCopyLink')
      }));
      appendHideMenuOptions(menu);
      return;
    }

    // Non-YouTube sites: surface captured HLS master resolutions or direct stream items when available
    const streams = Array.isArray(tabStreams) ? tabStreams.filter((s) => (s.method || 'GET') === 'GET') : [];
    const masterWithHeights = streams.find((s) => s.isMaster && Array.isArray(s.heights) && s.heights.length > 0);
    if (masterWithHeights) {
      const topMeta = getQualityMeta(masterWithHeights.heights[0]);
      menu.appendChild(createMenuItem({
        action: 'download',
        quality: 'best',
        streamUrl: masterWithHeights.url,
        icon: '🌟',
        label: t('qBestWith', [topMeta.badge]),
        badge: 'HLS',
      }));
      menu.appendChild(createMenuDivider());
      masterWithHeights.heights.forEach((h) => {
        const meta = getQualityMeta(h);
        menu.appendChild(createMenuItem({
          action: 'download',
          quality: String(h),
          streamUrl: masterWithHeights.url,
          icon: meta.icon,
          label: `${meta.label} (${h}p)`,
          badge: `${h}p MP4`,
        }));
      });
    } else if (streams.length > 0 && !KNOWN_PLATFORMS.test(location.hostname)) {
      menu.appendChild(createMenuItem({ action: 'download', quality: 'best', icon: '🌟', label: t('qBest'), badge: t('qAuto') }));
      menu.appendChild(createMenuDivider());
      streams.slice(0, 5).forEach((s) => {
        const kLabel = s.kind === 'hls' ? 'HLS' : s.kind === 'dash' ? 'DASH' : (s.type ? s.type.split('/').pop().toUpperCase() : 'MP4');
        const sizeBadge = s.size > 0 ? formatBytes(s.size) : kLabel;
        menu.appendChild(createMenuItem({
          action: 'download',
          quality: 'best',
          streamUrl: s.url,
          estimatedBytes: s.size || 0,
          icon: s.kind === 'hls' || s.kind === 'dash' ? '📡' : '🎬',
          label: s.name || t('qCapturedStream', [kLabel]),
          badge: sizeBadge,
        }));
      });
    } else {
      menu.appendChild(createMenuItem({ action: 'download', quality: 'best', icon: '🌟', label: t('qBest'), badge: t('qAuto') }));
      menu.appendChild(createMenuItem({ action: 'download', quality: '1080', icon: '🎬', label: t('qFullHd'), badge: '1080p MP4' }));
      menu.appendChild(createMenuItem({ action: 'download', quality: '720', icon: '📺', label: t('qHd'), badge: '720p MP4' }));
      menu.appendChild(createMenuItem({ action: 'download', quality: '480', icon: '📱', label: t('qStandard'), badge: '480p MP4' }));
    }

    menu.appendChild(createMenuDivider());
    menu.appendChild(createMenuItem({ action: 'download-audio', quality: 'audio', icon: '🎵', label: t('qAudioOnly'), badge: 'MP3' }));
    menu.appendChild(createMenuItem({ action: 'copy', icon: '📋', label: t('qCopyLink') }));
    appendHideMenuOptions(menu);
  }

  function currentVideoKey(video) {
    return (video && (video.currentSrc || video.src || video.getAttribute('src'))) || location.href;
  }

  function createOverlay(video, player) {
    const host = document.createElement('div');
    host.className = 'hbdm-video-overlay-host';
    host.style.cssText = 'position: absolute !important; top: 14px !important; right: 14px !important; z-index: 2147483647 !important; display: inline-block !important; width: auto !important; height: auto !important; pointer-events: none !important; opacity: 0.95 !important; visibility: visible !important;';

    const shadow = host.attachShadow({ mode: 'closed' });

    const style = document.createElement('style');
    style.textContent = OVERLAY_CSS;
    shadow.appendChild(style);

    const bar = document.createElement('div');
    bar.className = 'hbdm-bar';

    // Main download button
    const mainBtn = document.createElement('div');
    mainBtn.className = 'hbdm-btn-main';
    mainBtn.title = t('ovMainTitle');
    mainBtn.innerHTML = `
      <svg class="hbdm-icon" viewBox="0 0 24 24">
        <path d="M19.35 10.04C18.67 6.59 15.64 4 12 4 9.11 4 6.6 5.64 5.35 8.04 2.34 8.36 0 10.91 0 14c0 3.31 2.69 6 6 6h13c2.76 0 5-2.24 5-5 0-2.64-2.05-4.78-4.65-4.96zM17 13l-5 5-5-5h3V9h4v4h3z"/>
      </svg>
      <span class="hbdm-text"></span>
    `;

    // The resting label is stored once; transient states ("Sending...") must never be captured as the original
    const LABEL = t('ovLabel');
    mainBtn.querySelector('.hbdm-text').textContent = LABEL;

    // Dropdown arrow toggle
    const toggle = document.createElement('div');
    toggle.className = 'hbdm-toggle';
    toggle.title = t('ovQualityTitle');
    toggle.innerHTML = `
      <svg class="hbdm-arrow" viewBox="0 0 24 24">
        <path d="M7 10l5 5 5-5z"/>
      </svg>
    `;

    // Quick close / dismiss button on the overlay bar
    const closeBtn = document.createElement('div');
    closeBtn.className = 'hbdm-close';
    closeBtn.title = t('ovCloseTitle');
    closeBtn.innerHTML = `
      <svg class="hbdm-close-icon" viewBox="0 0 24 24">
        <path d="M19 6.41L17.59 5 12 10.59 6.41 5 5 6.41 10.59 12 5 17.59 6.41 19 12 13.41 17.59 19 19 17.59 13.41 12z"/>
      </svg>
    `;

    // Dropdown menu with dynamic quality items
    const menu = document.createElement('div');
    menu.className = 'hbdm-menu';

    bar.appendChild(mainBtn);
    bar.appendChild(toggle);
    bar.appendChild(closeBtn);
    bar.appendChild(menu);
    shadow.appendChild(bar);

    let resetTimer = null;
    let cachedStreams = [];

    function setSuccessState(text) {
      bar.classList.add('hbdm-success');
      mainBtn.querySelector('.hbdm-text').textContent = text;
      if (resetTimer) clearTimeout(resetTimer);
      resetTimer = setTimeout(() => {
        resetTimer = null;
        bar.classList.remove('hbdm-success');
        mainBtn.querySelector('.hbdm-text').textContent = LABEL;
      }, 3000);
    }

    function dismissThisOverlay() {
      dismissedVideos.set(video, currentVideoKey(video));
      host.remove();
    }

    async function triggerDownload(kind, quality, estimatedBytes, explicitStreamUrl) {
      menu.classList.remove('hbdm-open');
      host.classList.remove('hbdm-menu-open');
      if (resetTimer) { clearTimeout(resetTimer); resetTimer = null; }
      bar.classList.remove('hbdm-success');
      mainBtn.querySelector('.hbdm-text').textContent = t('ovSending');

      // Ensure latest performance/DOM resources are reported before resolving
      scanMedia();

      const hostName = location.hostname.toLowerCase();
      if (KNOWN_PLATFORMS.test(hostName) && !explicitStreamUrl) {
        const url = getCanonicalVideoUrl(video);
        const r = await send({
          type: 'download',
          url,
          filename: '',
          referer: location.href,
          kind,
          quality: quality || 'best',
          estimatedBytes: estimatedBytes || 0,
        });
        if (r && r.ok && r.duplicate) {
          setSuccessState('ℹ️ ' + t('msgDuplicate'));
        } else if (r && r.ok) {
          setSuccessState(kind === 'audio' ? t('ovSentAudio') : t('ovSentVideo'));
        } else {
          setSuccessState('⚠️ ' + errText(r));
        }
        return;
      }

      // Generic / corporate / LMS sites: resolve direct <video src>, sniffed HLS/DASH/MP4 stream, Blob, or iframe
      const rawSrc = video ? (video.currentSrc || video.src || '') : '';
      const directUrl = explicitStreamUrl || ((rawSrc && /^https?:/i.test(rawSrc) && !rawSrc.startsWith('blob:')) ? rawSrc : '');
      const effectiveQuality = kind === 'audio' ? 'audio' : (quality || 'best');

      const r = await send({
        type: 'smartVideoDownload',
        pageUrl: location.href,
        directUrl,
        pageTitle: document.title || '',
        referer: location.href,
        quality: effectiveQuality,
        estimatedBytes: estimatedBytes || 0,
      });

      if (r && r.ok && r.duplicate) {
        setSuccessState('ℹ️ ' + t('msgDuplicate'));
        return;
      }
      if (r && r.ok) {
        setSuccessState(kind === 'audio' ? t('ovSentAudio') : t('ovSentVideo'));
        return;
      }

      // Fallback 1: In-memory Blob created via URL.createObjectURL(blob) (e.g. POST/Bearer API streams)
      if (r && r.tryBlobFallback) {
        if (rawSrc && rawSrc.startsWith('blob:') && kind !== 'audio') {
          if (await trySaveInMemoryBlob(video)) {
            setSuccessState(t('ovSavedBrowser'));
            return;
          }
        }
        // Fallback 2: Embedded player iframe (Vimeo, Bunny, Cloudflare, Kaltura, etc.)
        const embedUrl = findEmbeddedPlayerUrl(player || video);
        const fallbackUrl = embedUrl || location.href;
        const r2 = await send({
          type: 'download',
          url: fallbackUrl,
          title: document.title || '',
          filename: '',
          referer: location.href,
          kind,
          quality: quality || 'best',
          estimatedBytes: estimatedBytes || 0,
        });
        if (r2 && r2.ok) {
          setSuccessState(kind === 'audio' ? t('ovSentAudio') : t('ovSentVideo'));
        } else {
          setSuccessState('⚠️ ' + errText(r2));
        }
        return;
      }

      setSuccessState('⚠️ ' + errText(r));
    }

    function bindMenuEvents() {
      menu.querySelectorAll('.hbdm-item').forEach((item) => {
        item.addEventListener('click', async (e) => {
          if (!e.isTrusted) return;
          e.stopPropagation();
          const action = item.getAttribute('data-action');
          const quality = item.getAttribute('data-quality') || 'best';
          const streamUrl = item.getAttribute('data-stream-url') || '';
          const estimatedBytes = parseInt(item.getAttribute('data-estimated-bytes') || '0', 10);
          if (action === 'download') {
            triggerDownload('video', quality, estimatedBytes, streamUrl);
          } else if (action === 'download-audio') {
            triggerDownload('audio', 'audio', estimatedBytes, streamUrl);
          } else if (action === 'copy') {
            let url = streamUrl || '';
            if (!url) {
              if (!KNOWN_PLATFORMS.test(location.hostname) && cachedStreams.length > 0) {
                url = cachedStreams[0].url;
              } else {
                url = getCanonicalVideoUrl(video);
              }
            }
            try {
              navigator.clipboard.writeText(url);
              setSuccessState(t('ovCopied'));
            } catch {}
            menu.classList.remove('hbdm-open');
            host.classList.remove('hbdm-menu-open');
          } else if (action === 'hide-video') {
            dismissThisOverlay();
          } else if (action === 'hide-site') {
            await send({ type: 'overlayVisibility', host: location.hostname, disable: true });
            if (state.settings) {
              const cur = Array.isArray(state.settings.disabledHosts) ? state.settings.disabledHosts : [];
              state.settings.disabledHosts = [...cur, location.hostname.toLowerCase()];
            }
            removeAllOverlays();
          } else if (action === 'hide-global') {
            await send({ type: 'overlayVisibility', action: 'disableGlobal' });
            if (state.settings) state.settings.showOverlay = false;
            removeAllOverlays();
          }
        });
      });
    }

    function renderMenu(data, streams) {
      if (Array.isArray(streams)) cachedStreams = streams;
      populateQualityMenu(menu, data || currentYtData, cachedStreams);
      bindMenuEvents();
    }

    host.updateQualityMenu = (data) => renderMenu(data, cachedStreams);
    renderMenu(currentYtData, cachedStreams);

    // Dismiss button click
    closeBtn.addEventListener('click', (e) => {
      if (!e.isTrusted) return;
      e.stopPropagation();
      dismissThisOverlay();
    });

    // Toggle dropdown (and refresh captured streams on generic sites)
    toggle.addEventListener('click', async (e) => {
      if (!e.isTrusted) return;
      e.stopPropagation();
      window.dispatchEvent(new CustomEvent('HBDM_REQUEST_YT_DATA'));
      const willOpen = !menu.classList.contains('hbdm-open');
      if (willOpen && !/youtube\.com|youtu\.be/i.test(location.hostname)) {
        scanMedia();
        const mediaList = await send({ type: 'getMedia' });
        if (Array.isArray(mediaList)) {
          renderMenu(currentYtData, mediaList);
        }
      }
      const open = menu.classList.toggle('hbdm-open');
      host.classList.toggle('hbdm-menu-open', open);
    });

    document.addEventListener('click', (e) => {
      if (e && !e.isTrusted) return;
      menu.classList.remove('hbdm-open');
      host.classList.remove('hbdm-menu-open');
    });

    // Prevent underlying video player from intercepting mouse clicks / pausing / navigating
    ['mousedown', 'mouseup', 'pointerdown', 'pointerup', 'dblclick', 'contextmenu'].forEach((ev) => {
      bar.addEventListener(ev, (e) => {
        e.stopPropagation();
      });
    });

    // Main button click -> Best video
    mainBtn.addEventListener('click', (e) => {
      if (!e.isTrusted) return;
      e.stopPropagation();
      const bestItem = menu.querySelector('.hbdm-item[data-quality="best"]');
      const est = bestItem ? parseInt(bestItem.getAttribute('data-estimated-bytes') || '0', 10) : 0;
      const streamUrl = bestItem ? (bestItem.getAttribute('data-stream-url') || '') : '';
      triggerDownload('video', 'best', est, streamUrl);
    });

    return host;
  }

  function isMainVideo(video, ignoreDismiss = false) {
    if (!video) return false;
    if (!ignoreDismiss && dismissedVideos.has(video) && dismissedVideos.get(video) === currentVideoKey(video)) {
      return false;
    }

    // Reklam videolarını kesinlikle atla (YouTube reklamları ve belirgin reklam kapsayıcıları)
    if (video.closest && video.closest('.video-ads, .ytp-ad-player-overlay, .ad-container, #ad-container, [data-ad-container]')) {
      return false;
    }

    const host = location.hostname.toLowerCase();

    // YouTube: Sadece ana izleme ekranı (#movie_player) içindeki videoyu al!
    if (/youtube\.com|youtu\.be/i.test(host)) {
      if (!location.pathname.startsWith('/watch') && !location.pathname.startsWith('/shorts')) {
        return false;
      }
      if (video.closest && video.closest('ytd-thumbnail, ytd-video-preview, .ytd-moving-thumbnail-renderer, ytd-compact-video-renderer, ytd-rich-grid-media, [class*="thumbnail"], [class*="preview"], [id*="preview"]')) {
        return false;
      }
      const mainPlayer = video.closest('#movie_player, .html5-video-player');
      if (!mainPlayer) return false;
      return true;
    }

    // X (Twitter): Tweet ve video player içindeki tüm videolar geçerlidir
    if (/x\.com|twitter\.com/i.test(host)) {
      return true;
    }

    // Instagram: Reels veya Post videoları
    if (/instagram\.com/i.test(host)) {
      return true;
    }

    // Facebook: Feed veya Watch videoları
    if (/facebook\.com|fb\.watch/i.test(host)) {
      return true;
    }

    // Skip silent, control-free decorative background loops on landing pages
    if (video.loop && video.muted && !video.controls && (!video.duration || video.duration < 30)) {
      return false;
    }

    // Diğer siteler: Boyut kontrolü
    const rect = video.getBoundingClientRect();
    const w = rect.width || video.videoWidth || 0;
    const h = rect.height || video.videoHeight || 0;

    if (w === 0 && h === 0 && !video.duration) {
      return false;
    }

    const isVertical = (w >= 130 && h >= 220);
    const isHorizontal = (w >= 240 && h >= 130);
    const isLargeArea = (w * h >= 32000);

    return isVertical || isHorizontal || isLargeArea;
  }

  function attachToVideo(video) {
    if (!isOverlayEnabledForPage()) return;
    if (!isMainVideo(video)) return;

    const host = location.hostname.toLowerCase();
    let player = null;

    if (/youtube\.com|youtu\.be/i.test(host)) {
      player = document.getElementById('movie_player') ||
               document.querySelector('.html5-video-player');
    } else if (/x\.com|twitter\.com/i.test(host)) {
      player = video.closest('[data-testid="videoComponent"]') ||
               video.closest('[data-testid="videoPlayer"]') ||
               video.parentElement;
    } else if (/instagram\.com/i.test(host)) {
      player = video.closest('div[style*="aspect-ratio"], article, div[role="presentation"]') ||
               video.parentElement;
    } else if (/facebook\.com|fb\.watch/i.test(host)) {
      player = video.closest('div[data-video-id], div[role="presentation"], div[role="region"]') ||
               video.parentElement;
    } else {
      player = (video.closest && video.closest('.video-js, .plyr, .jwplayer, [data-player], .player')) ||
               video.parentElement ||
               (video.getRootNode && video.getRootNode().host ? video.getRootNode() : null);
    }

    if (!player || !player.querySelector) return;

    // Zaten eklenmişse tekrar ekleme
    if (player.querySelector('.hbdm-video-overlay-host')) {
      return;
    }

    if (player instanceof Element) {
      const pos = window.getComputedStyle(player).position;
      if (pos === 'static') {
        player.style.position = 'relative';
      }
    }

    const overlay = createOverlay(video, player);
    player.appendChild(overlay);
  }

  // X (Twitter) tweetlerinin altındaki işlem butonlarına (Like, Retweet yanı) indirme butonu ekler
  function scanXTweetActions() {
    if (!isOverlayEnabledForPage()) return;
    const tweets = document.querySelectorAll('article[data-testid="tweet"]');
    tweets.forEach((tweet) => {
      const hasVideo = tweet.querySelector('video, [data-testid="videoComponent"], [data-testid="videoPlayer"]');
      if (!hasVideo) return;

      const group = tweet.querySelector('div[role="group"]');
      if (!group || group.querySelector('.hbdm-x-action-btn')) return;

      const timeLink = tweet.querySelector('time')?.closest('a[href*="/status/"]');
      const statusLink = timeLink || tweet.querySelector('a[href*="/status/"]');
      let tweetUrl = location.href;
      if (statusLink && statusLink.getAttribute('href')) {
        const raw = statusLink.getAttribute('href');
        const clean = raw.split('?')[0].replace(/\/photo\/\d+|\/video\/\d+/, '');
        tweetUrl = clean.startsWith('http') ? clean : ('https://x.com' + clean);
      }

      const btn = document.createElement('div');
      btn.className = 'hbdm-x-action-btn';
      btn.title = t('xBtnTitle');
      btn.style.cssText = 'display: inline-flex; align-items: center; margin-left: 8px; cursor: pointer; color: #1d9bf0; font-size: 13px; font-weight: 600; padding: 4px 10px; border-radius: 9999px; background: rgba(29, 155, 240, 0.12); transition: background 0.2s, transform 0.15s; user-select: none; z-index: 10;';
      const ICON_PATH = 'M19.35 10.04C18.67 6.59 15.64 4 12 4 9.11 4 6.6 5.64 5.35 8.04 2.34 8.36 0 10.91 0 14c0 3.31 2.69 6 6 6h13c2.76 0 5-2.24 5-5 0-2.64-2.05-4.78-4.65-4.96zM17 13l-5 5-5-5h3V9h4v4h3z';
      const CHECK_PATH = 'M9 16.17L4.83 12l-1.42 1.41L9 19 21 7l-1.41-1.41z';
      const WARN_PATH = 'M1 21h22L12 2 1 21zm12-3h-2v-2h2v2zm0-4h-2v-4h2v4z';
      // Built with DOM calls (not innerHTML) because the label text comes from the locale files
      const setBtn = (path, color, text, bg) => {
        btn.textContent = '';
        const NS = 'http://www.w3.org/2000/svg';
        const svg = document.createElementNS(NS, 'svg');
        svg.setAttribute('viewBox', '0 0 24 24');
        svg.style.cssText = 'width: 16px; height: 16px; margin-right: 5px; fill: ' + (color || 'currentColor') + ';';
        const pathEl = document.createElementNS(NS, 'path');
        pathEl.setAttribute('d', path);
        svg.appendChild(pathEl);
        const label = document.createElement('span');
        label.textContent = text;
        if (color) label.style.color = color;
        btn.append(svg, label);
        btn.style.background = bg;
      };
      const REST_BG = 'rgba(29, 155, 240, 0.12)';
      setBtn(ICON_PATH, null, t('xBtnLabel'), REST_BG);

      btn.addEventListener('mouseenter', () => {
        btn.style.background = 'rgba(29, 155, 240, 0.22)';
        btn.style.transform = 'scale(1.05)';
      });
      btn.addEventListener('mouseleave', () => {
        btn.style.background = REST_BG;
        btn.style.transform = 'none';
      });

      ['mousedown', 'mouseup', 'click'].forEach((ev) => {
        btn.addEventListener(ev, (e) => {
          e.stopPropagation();
          e.preventDefault();
        });
      });

      let xTimer = null;
      btn.addEventListener('click', (e) => {
        if (!e.isTrusted) return;
        e.stopPropagation();
        e.preventDefault();
        if (xTimer) clearTimeout(xTimer);
        setBtn(ICON_PATH, null, t('ovSending'), 'rgba(29, 155, 240, 0.18)');
        send({
          type: 'download',
          url: tweetUrl,
          filename: '',
          referer: location.href,
          kind: 'video',
          quality: 'best',
          estimatedBytes: 0
        }).then((r) => {
          if (r && r.ok) {
            setBtn(CHECK_PATH, '#00ba7c', r.duplicate ? t('msgDuplicate') : t('xBtnSent'), 'rgba(0, 186, 124, 0.18)');
            btn.title = t('xBtnTitle');
          } else {
            const msg = errText(r);
            setBtn(WARN_PATH, '#f4212e', t('xBtnFailed'), 'rgba(244, 33, 46, 0.15)');
            btn.title = msg;
          }
          xTimer = setTimeout(() => {
            xTimer = null;
            setBtn(ICON_PATH, null, t('xBtnLabel'), REST_BG);
            btn.title = t('xBtnTitle');
          }, 3000);
        });
      });

      group.appendChild(btn);
    });
  }

  function scanVideos() {
    if (!isOverlayEnabledForPage()) {
      removeAllOverlays();
      return;
    }

    if (/youtube\.com|youtu\.be/i.test(location.hostname)) {
      if (!location.pathname.startsWith('/watch') && !location.pathname.startsWith('/shorts')) {
        const old = document.querySelectorAll('.hbdm-video-overlay-host');
        old.forEach((o) => o.remove());
        return;
      }
      const ytPlayer = document.getElementById('movie_player') || document.querySelector('.html5-video-player');
      if (ytPlayer) {
        const vid = ytPlayer.querySelector('video');
        if (vid && isMainVideo(vid)) {
          attachToVideo(vid);
        }
      }
      return;
    }

    const videos = queryAllDeep(document, 'video');
    videos.forEach((v) => {
      if (isMainVideo(v)) attachToVideo(v);
    });

    if (/x\.com|twitter\.com/i.test(location.hostname)) {
      scanXTweetActions();
    }
  }

  function onYtNavigate() {
    currentYtData = null;
    const old = document.querySelectorAll('.hbdm-video-overlay-host');
    old.forEach((o) => o.remove());
    setTimeout(scanVideos, 600);
  }

  window.addEventListener('yt-navigate-finish', onYtNavigate);
  window.addEventListener('popstate', onYtNavigate);
  window.addEventListener('load', scanVideos);

  let scanDebounce = null;
  const observer = new MutationObserver(() => {
    if (scanDebounce) return;
    scanDebounce = setTimeout(() => {
      scanDebounce = null;
      scanVideos();
    }, 400);
  });
  observer.observe(document.body || document.documentElement, { childList: true, subtree: true });
  setInterval(scanVideos, 2000);
  scanVideos();
})();
