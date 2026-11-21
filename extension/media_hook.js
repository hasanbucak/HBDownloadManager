// HB Download Manager — MAIN-world early media & blob observer
// Detects MSE vs real Blob object URLs and inspects HLS/DASH manifests (including extensionless API endpoints).
(() => {
  'use strict';
  if (window.__hbdmMediaHookInstalled) return;
  window.__hbdmMediaHookInstalled = true;

  const blobHistory = new Map();   // blobUrl -> { blobUrl, isBlob, isMSE, size, type }
  const streamHistory = new Map(); // url -> { url, kind, type, size, method, isMaster, heights }

  function emitBlob(entry) {
    try {
      window.dispatchEvent(new CustomEvent('HBDM_BLOB_META', { detail: entry }));
    } catch {}
  }

  function emitStream(entry) {
    try {
      window.dispatchEvent(new CustomEvent('HBDM_STREAM_DETECTED', { detail: entry }));
    } catch {}
  }

  function recordBlob(entry) {
    if (!entry || !entry.blobUrl) return;
    if (blobHistory.size >= 30 && !blobHistory.has(entry.blobUrl)) {
      const oldest = blobHistory.keys().next().value;
      if (oldest) blobHistory.delete(oldest);
    }
    blobHistory.set(entry.blobUrl, entry);
    emitBlob(entry);
  }

  function recordStream(entry) {
    if (!entry || !entry.url || !/^https?:/i.test(entry.url)) return;
    const prev = streamHistory.get(entry.url);
    const merged = prev ? {
      ...prev,
      ...entry,
      isMaster: !!(prev.isMaster || entry.isMaster),
      heights: (entry.heights && entry.heights.length) ? entry.heights : (prev.heights || []),
      size: Math.max(prev.size || 0, entry.size || 0),
    } : entry;
    if (streamHistory.size >= 50 && !streamHistory.has(entry.url)) {
      const oldest = streamHistory.keys().next().value;
      if (oldest) streamHistory.delete(oldest);
    }
    streamHistory.set(entry.url, merged);
    emitStream(merged);
  }

  window.addEventListener('HBDM_SYNC_MEDIA_HOOK', () => {
    blobHistory.forEach((b) => emitBlob(b));
    streamHistory.forEach((s) => emitStream(s));
  });

  // 1) Distinguish real in-memory Blob URLs from MSE MediaSource URLs
  try {
    const origCreate = URL.createObjectURL;
    if (typeof origCreate === 'function') {
      URL.createObjectURL = function (obj) {
        const url = origCreate.apply(this, arguments);
        try {
          const isMSE = (typeof MediaSource !== 'undefined' && obj instanceof MediaSource) ||
                        (typeof ManagedMediaSource !== 'undefined' && obj instanceof ManagedMediaSource);
          const isBlob = typeof Blob !== 'undefined' && obj instanceof Blob;
          if (isMSE || isBlob) {
            recordBlob({
              blobUrl: String(url),
              isBlob: !!isBlob,
              isMSE: !!isMSE,
              size: isBlob ? (obj.size || 0) : 0,
              type: isBlob ? String(obj.type || '') : '',
            });
          }
        } catch {}
        return url;
      };
    }
  } catch {}

  function parseHlsInfo(text) {
    if (typeof text !== 'string' || !text.includes('#EXTM3U')) return null;
    const isMaster = text.includes('#EXT-X-STREAM-INF');
    const heights = new Set();
    if (isMaster) {
      const re = /RESOLUTION=\d+x(\d{3,4})/gi;
      let m;
      while ((m = re.exec(text)) !== null) {
        const h = parseInt(m[1], 10);
        if (h >= 144 && h <= 8640) heights.add(h);
      }
    }
    const isSegmentList = text.includes('#EXTINF:');
    if (!isMaster && !isSegmentList) return null;
    return {
      kind: 'hls',
      isMaster,
      heights: [...heights].sort((a, b) => b - a),
    };
  }

  function looksLikeManifestCandidate(url, ct) {
    const lowerCt = String(ct || '').toLowerCase();
    if (/mpegurl|dash\+xml/.test(lowerCt)) return true;
    if (/\.(m3u8|mpd)(\?|#|$)/i.test(url)) return true;
    // Extensionless endpoints sometimes return HLS/DASH as text/plain or octet-stream
    if (/^(text\/plain|application\/octet-stream)/i.test(lowerCt) && /m3u8|hls|manifest|playlist|mpd|dash/i.test(url)) {
      return true;
    }
    return false;
  }

  function resolveUrl(raw) {
    try {
      return new URL(String(raw), location.href).href;
    } catch {
      return '';
    }
  }

  // 2) Passive fetch observer
  try {
    const origFetch = window.fetch;
    if (typeof origFetch === 'function') {
      window.fetch = function (input, init) {
        let reqUrl = '';
        let method = 'GET';
        try {
          reqUrl = typeof input === 'string' ? resolveUrl(input) : (input && input.url ? resolveUrl(input.url) : '');
          method = String((init && init.method) || (input && input.method) || 'GET').toUpperCase();
        } catch {}
        const p = origFetch.apply(this, arguments);
        if (reqUrl && /^https?:/i.test(reqUrl)) {
          p.then((res) => {
            try {
              if (!res || !res.ok) return;
              const finalUrl = res.url || reqUrl;
              const ct = (res.headers && res.headers.get('content-type')) || '';
              const cl = parseInt((res.headers && res.headers.get('content-length')) || '0', 10) || 0;
              if (looksLikeManifestCandidate(finalUrl, ct) && (cl === 0 || cl < 524288)) {
                res.clone().text().then((txt) => {
                  const hls = parseHlsInfo(txt);
                  if (hls) {
                    recordStream({ url: finalUrl, kind: 'hls', type: 'application/vnd.apple.mpegurl', size: 0, method, isMaster: hls.isMaster, heights: hls.heights });
                  } else if (typeof txt === 'string' && txt.includes('<MPD')) {
                    recordStream({ url: finalUrl, kind: 'dash', type: 'application/dash+xml', size: 0, method, isMaster: true, heights: [] });
                  }
                }).catch(() => {});
              } else if (/^(video|audio)\/(?!mp2t|iso\.segment)/i.test(ct) && (cl === 0 || cl >= 262144)) {
                recordStream({ url: finalUrl, kind: 'media', type: ct.split(';')[0].trim(), size: cl, method, isMaster: false, heights: [] });
              }
            } catch {}
          }, () => {});
        }
        return p;
      };
    }
  } catch {}

  // 3) Passive XMLHttpRequest observer (used by hls.js, video.js, Angular HttpClient, SCORM players)
  try {
    const origOpen = XMLHttpRequest.prototype.open;
    const origSend = XMLHttpRequest.prototype.send;
    if (typeof origOpen === 'function' && typeof origSend === 'function') {
      XMLHttpRequest.prototype.open = function (method, url) {
        try {
          this.__hbdmMethod = String(method || 'GET').toUpperCase();
          this.__hbdmUrl = resolveUrl(url);
        } catch {}
        return origOpen.apply(this, arguments);
      };
      XMLHttpRequest.prototype.send = function () {
        try {
          if (this.__hbdmUrl && /^https?:/i.test(this.__hbdmUrl)) {
            this.addEventListener('load', function () {
              try {
                if (this.status < 200 || this.status >= 400) return;
                const finalUrl = this.responseURL || this.__hbdmUrl;
                const method = this.__hbdmMethod || 'GET';
                const ct = this.getResponseHeader('content-type') || '';
                const cl = parseInt(this.getResponseHeader('content-length') || '0', 10) || 0;
                const rType = this.responseType || '';

                if ((rType === '' || rType === 'text') && typeof this.responseText === 'string' && this.responseText.length < 524288) {
                  const hls = parseHlsInfo(this.responseText);
                  if (hls) {
                    recordStream({ url: finalUrl, kind: 'hls', type: 'application/vnd.apple.mpegurl', size: 0, method, isMaster: hls.isMaster, heights: hls.heights });
                    return;
                  }
                  if (this.responseText.includes('<MPD')) {
                    recordStream({ url: finalUrl, kind: 'dash', type: 'application/dash+xml', size: 0, method, isMaster: true, heights: [] });
                    return;
                  }
                }
                if (rType === 'blob' && this.response instanceof Blob) {
                  const bType = this.response.type || ct.split(';')[0].trim();
                  if (/^(video|audio)\//i.test(bType) || (this.response.size >= 524288 && /octet-stream/i.test(bType))) {
                    recordStream({ url: finalUrl, kind: 'media', type: bType || 'video/mp4', size: this.response.size, method, isMaster: false, heights: [] });
                  }
                } else if (/^(video|audio)\/(?!mp2t|iso\.segment)/i.test(ct) && (cl === 0 || cl >= 262144)) {
                  recordStream({ url: finalUrl, kind: 'media', type: ct.split(';')[0].trim(), size: cl, method, isMaster: false, heights: [] });
                }
              } catch {}
            }, { once: true });
          }
        } catch {}
        return origSend.apply(this, arguments);
      };
    }
  } catch {}
})();
