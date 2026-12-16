// Report VP8/VP9 and AV1 as unsupported so YouTube chooses H.264 (avc1), which Chromium
// decodes far more cheaply in software, and frame rates above 30 as unsupported so it picks
// the 30 fps stream of each resolution (half the frames to decode, copy and composite).
// Only on YouTube pages (see manifest.json).
(function () {
  const heavy = /vp0?[89]|av01/i;
  const fast = (type) => { const m = /framerate=(\d+)/i.exec(type); return m && +m[1] > 30; };
  const blocked = (type) => heavy.test(type) || fast(type);
  const wrap = (obj, name) => {
    if (!obj || typeof obj[name] !== 'function') return;
    const orig = obj[name];
    obj[name] = function (type) {
      if (typeof type === 'string' && blocked(type)) return name === 'canPlayType' ? '' : false;
      return orig.apply(this, arguments);
    };
  };
  wrap(window.MediaSource, 'isTypeSupported');
  wrap(window.ManagedMediaSource, 'isTypeSupported');
  wrap(HTMLMediaElement.prototype, 'canPlayType');
  if (navigator.mediaCapabilities && navigator.mediaCapabilities.decodingInfo) {
    const orig = navigator.mediaCapabilities.decodingInfo.bind(navigator.mediaCapabilities);
    navigator.mediaCapabilities.decodingInfo = function (cfg) {
      const v = cfg && cfg.video, t = v && v.contentType;
      if (t && (heavy.test(t) || v.framerate > 30)) return Promise.resolve({ supported: false, smooth: false, powerEfficient: false });
      return orig(cfg);
    };
  }
})();
