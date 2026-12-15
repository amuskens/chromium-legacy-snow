// Report VP8/VP9 and AV1 as unsupported so YouTube chooses H.264 (avc1), which Chromium
// decodes far more cheaply in software. Only on YouTube pages (see manifest.json).
(function () {
  const heavy = /vp0?[89]|av01/i;
  const wrap = (obj, name) => {
    if (!obj || typeof obj[name] !== 'function') return;
    const orig = obj[name];
    obj[name] = function (type) {
      if (typeof type === 'string' && heavy.test(type)) return name === 'canPlayType' ? '' : false;
      return orig.apply(this, arguments);
    };
  };
  wrap(window.MediaSource, 'isTypeSupported');
  wrap(window.ManagedMediaSource, 'isTypeSupported');
  wrap(HTMLMediaElement.prototype, 'canPlayType');
  if (navigator.mediaCapabilities && navigator.mediaCapabilities.decodingInfo) {
    const orig = navigator.mediaCapabilities.decodingInfo.bind(navigator.mediaCapabilities);
    navigator.mediaCapabilities.decodingInfo = function (cfg) {
      const t = cfg && cfg.video && cfg.video.contentType;
      if (t && heavy.test(t)) return Promise.resolve({ supported: false, smooth: false, powerEfficient: false });
      return orig(cfg);
    };
  }
})();
