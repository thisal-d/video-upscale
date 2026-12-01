(() => {
  "use strict";

  const PRESETS = [
    { id: "kling",    label: "Kling AI",     featured: true,  roi: [0.79, 0.90, 0.985, 0.985] },
    { id: "veo",      label: "Veo / Flow",   featured: true,  roi: [0.84, 0.91, 0.985, 0.985] },
    { id: "gemini",   label: "Gemini",       featured: true,  roi: [0.77, 0.885, 0.96, 0.975] },
    { id: "dola",     label: "Dola AI",      featured: false, roi: [0.80, 0.935, 0.975, 0.985] },
    { id: "runway",   label: "Runway",       featured: false, roi: [0.80, 0.91, 0.985, 0.985] },
    { id: "pika",     label: "Pika",         featured: false, roi: [0.82, 0.90, 0.985, 0.985] },
    { id: "luma",     label: "Luma",         featured: false, roi: [0.80, 0.02, 0.985, 0.10]  },
    { id: "hailuo",   label: "Hailuo AI",    featured: false, roi: [0.78, 0.91, 0.985, 0.985] },
    { id: "pixverse", label: "PixVerse",     featured: false, roi: [0.79, 0.90, 0.985, 0.985] },
    { id: "vidu",     label: "Vidu AI",      featured: false, roi: [0.82, 0.91, 0.985, 0.985] },
    { id: "dreamina", label: "Dreamina",     featured: false, roi: [0.78, 0.91, 0.985, 0.985] },
    { id: "wan",      label: "Wan AI",       featured: false, roi: [0.80, 0.91, 0.985, 0.985] },
    { id: "custom",   label: "+ Custom Box", featured: false, roi: [0.72, 0.82, 0.96, 0.96]   },
  ];

  const ALGORITHMS = [
    { key: "mfsr",           name: "MFSR (5-Frame Super-Res)", desc: "Best detail & temporal motion", def: true },
    { key: "ibp",            name: "IBP (Back-Projection)",    desc: "Fast & crisp single-frame",     def: false },
    { key: "edge",           name: "Edge-Aware",               desc: "Structure-tensor, very fast",   def: false },
    { key: "tyranox_crazy",  name: "Tyranox - Crazy",          desc: "Pure 1->sxs pixel replication", def: false },
    { key: "tyranox_edge",   name: "Tyranox Edge",             desc: "Smart diagonal anti-staircase", def: false },
    { key: "tyranox_smooth", name: "Tyranox Smooth",           desc: "Pixel replication + AA",        def: false },
    { key: "lanczos",        name: "Lanczos",                  desc: "Sharp classical resampling",    def: false },
    { key: "bicubic",        name: "Bicubic",                  desc: "Smooth standard resampling",    def: false },
    { key: "bilinear",       name: "Bilinear",                 desc: "Fast linear resampling",        def: false },
    { key: "nearest",        name: "Nearest Neighbor",         desc: "Crisp pixelated look",          def: false },
  ];

  const state = {
    videos: [],            // { path, name, width, height, fps, duration, frames, url }
    activeVideoIdx: -1,
    outputDir: "",
    viewMode: "live",      // "live" | "dual" | "compare"
    dualSource: "live",    // "live" (instant 60fps all-FX) | "exact" (rendered C++ MP4 clip)
    dualExactUrl: "",
    zoom: 1,
    splitPct: 50,
    currentFrame: 0,
    removeEnabled: true,
    overlayEnabled: true,
    upscaleEnabled: false,
    saveClean: false,
    // Default: Kling AI watermark removal ON by default!
    removals: [
      { id: 1, preset: "kling", label: "Kling AI", method: "inpaint", enabled: true, x1: 0.79, y1: 0.90, x2: 0.985, y2: 0.985, strength: 1.0 }
    ],
    selectedRemovalId: 1,
    nextId: 2,
    overlays: [],          // { id, name, imagePath, imgEl, opacity, removeBg, bgTolerance, blendMode, mode, x, y, width, rotation, rotX, rotY, rotZ, perspective, quad:[8], motion, motionSpeed, driftEndX, driftEndY }
    selectedOverlayId: null,
    timestamp: {
      enabled: false,
      style: "cctv",
      dateStr: "2026-12-01",
      timeStr: "08:14:22",
      format: "iso",
      prefixLabel: "CAM 01",
      showRecDot: true,
      x: 0.04,
      y: 0.05,
      scale: 1.0,
      opacity: 0.92,
      colorHex: "#ffffff",
      bgBox: true,
      bgOpacity: 0.58,
      lastBox: null, // cached canvas rect {x,y,w,h} for dragging
    },
    realism: {
      enabled: false,
      preset: "iphone_pov",
      shake: 0.35,
      shakeFreq: 1.0,
      grain: 0.22,
      vignette: 0.25,
      chromaAb: 0.15,
      exposureBreath: 0.15,
      warmth: 0.0,
    },
    borderCrop: {
      enabled: false,
      autoTrimBars: true,
      targetAspect: "9:16",
      extraZoomPct: 3,
      flipHorizontal: false,
      cleanMetadata: true,
    },
    colorGrade: {
      enabled: false,
      preset: "natural",
      brightness: 0.0,
      contrast: 1.0,
      saturation: 1.0,
      shadows: 0.0,
    },
    running: false,
    previewBusy: false,
    pollTimer: null,
  };

  const COLOR_PRESETS = [
    { id: "natural",   name: "Natural",       sample: "Neutral baseline",          br: 0.00, ct: 1.00, sat: 1.00, sh: 0.00 },
    { id: "vivid",     name: "iPhone Vivid",  sample: "Punchy color + contrast",   br: 0.03, ct: 1.12, sat: 1.24, sh: 0.06 },
    { id: "cinematic", name: "Cinematic T&O", sample: "Teal shadows · warm highs", br: -0.02, ct: 1.15, sat: 1.08, sh: -0.04 },
    { id: "moody",     name: "Moody Film",    sample: "Deep contrast · cool cast", br: -0.04, ct: 1.18, sat: 0.82, sh: -0.08 },
    { id: "crisp",     name: "Crisp Daylight",sample: "Bright · clean clarity",    br: 0.06, ct: 1.08, sat: 1.10, sh: 0.10 },
    { id: "golden",    name: "Golden Hour",   sample: "Warm sunlight glow",        br: 0.03, ct: 1.06, sat: 1.16, sh: 0.05 },
  ];

  const SVG_PLAY = `<svg class="ico" viewBox="0 0 24 24"><polygon points="6 4 20 12 6 20 6 4"/></svg>`;
  const SVG_PAUSE = `<svg class="ico" viewBox="0 0 24 24"><rect x="6" y="4" width="4" height="16"/><rect x="14" y="4" width="4" height="16"/></svg>`;

  const REALISM_TEMPLATES = [
    { id: "iphone_pov",   name: "iPhone Handheld",   sample: "Natural sway · light grain",      shake: 0.34, freq: 0.95, grain: 0.18, vig: 0.20, ca: 0.10, ae: 0.14, warm: 0.04 },
    { id: "walking_pov",  name: "Walking / Action",  sample: "Lively bounce · POV steps",       shake: 0.68, freq: 1.35, grain: 0.24, vig: 0.28, ca: 0.24, ae: 0.22, warm: 0.00 },
    { id: "night_phone",  name: "Low-Light Night",   sample: "High ISO grain · warm AE",        shake: 0.30, freq: 0.85, grain: 0.56, vig: 0.45, ca: 0.18, ae: 0.32, warm: 0.14 },
    { id: "bodycam_raw",  name: "Dash / Bodycam",    sample: "Micro-vibration · raw lens",      shake: 0.44, freq: 1.85, grain: 0.30, vig: 0.35, ca: 0.26, ae: 0.18, warm: -0.06 },
    { id: "handycam_90s", name: "90s Handycam",      sample: "Vintage shake · warm grain",      shake: 0.52, freq: 1.05, grain: 0.48, vig: 0.55, ca: 0.38, ae: 0.28, warm: 0.22 },
    { id: "de_ai_subtle", name: "Subtle De-AI",      sample: "Ultra-gentle · kills AI sheen",   shake: 0.16, freq: 0.75, grain: 0.12, vig: 0.12, ca: 0.06, ae: 0.08, warm: 0.00 },
  ];

  const TS_TEMPLATES = [
    { id: "cctv",    name: "CCTV Security",  sample: "● CAM 01  2026-12-01 08:14:22", format: "iso",     prefix: "CAM 01",  rec: true,  color: "#ffffff", bg: true,  bgOp: 0.62, x: 0.04, y: 0.05, scale: 0.95 },
    { id: "dashcam", name: "Dashcam DVR",    sample: "DASHCAM  2026-12-01 08:14:22",  format: "iso",     prefix: "DASHCAM", rec: false, color: "#fde047", bg: false, bgOp: 0.45, x: 0.04, y: 0.89, scale: 0.95 },
    { id: "vhs",     name: "90s VHS Cam",    sample: "PLAY ►  DEC 01 2026 08:14 AM",  format: "vhs",     prefix: "PLAY",    rec: false, color: "#fb923c", bg: false, bgOp: 0.40, x: 0.04, y: 0.88, scale: 1.05 },
    { id: "bodycam", name: "Bodycam Pro",    sample: "● AXON  2026-12-01 08:14:22",   format: "iso",     prefix: "AXON",    rec: true,  color: "#e4e4e7", bg: true,  bgOp: 0.72, x: 0.56, y: 0.05, scale: 0.85 },
    { id: "minimal", name: "Minimal Cinema", sample: "01/12/2026 08:14:22 AM",        format: "dmy12",   prefix: "",        rec: false, color: "#f4f4f5", bg: true,  bgOp: 0.42, x: 0.54, y: 0.89, scale: 0.85 },
    { id: "action",  name: "Action / Sport", sample: "● REC  2026-12-01 08:14:22.45", format: "time_ms", prefix: "REC",     rec: true,  color: "#ffffff", bg: false, bgOp: 0.45, x: 0.52, y: 0.05, scale: 0.95 },
  ];

  const $ = (id) => document.getElementById(id);
  const videoEl = $("videoPlayer");
  const canvas = $("overlayCanvas");
  const ctx = canvas.getContext("2d");
  const dualOrigEl = $("videoDualOrig");
  const dualFxEl = $("videoDualFx");
  const dualCanvas = $("dualFxCanvas");
  const dualCtx = dualCanvas.getContext("2d");

  function toast(msg) {
    const t = $("toast");
    t.textContent = msg;
    t.classList.add("show");
    clearTimeout(t._tm);
    t._tm = setTimeout(() => t.classList.remove("show"), 2600);
  }

  function basename(p) {
    return p.split(/[\\/]/).pop() || p;
  }

  function activeVideo() {
    return state.activeVideoIdx >= 0 ? state.videos[state.activeVideoIdx] : null;
  }

  function selectedOverlay() {
    return state.overlays.find((o) => o.id === state.selectedOverlayId) || null;
  }

  // ---------------- Init ----------------
  async function init() {
    buildPresetGrid();
    buildAlgoList();
    buildTsTemplates();
    syncTsInspector();
    buildRealismTemplates();
    syncRealismInspector();
    buildColorTemplates();
    syncColorInspector();
    refreshPresetDropdown();
    bindUI();
    renderRemovalsList();
    renderOverlayList();
    updateSummary();

    try {
      const info = await fetch("/api/info").then((r) => r.json());
      state.outputDir = info.default_output_dir || "";
      $("outputDirInput").value = state.outputDir;
      if (!info.cli_found) toast("Warning: videoupscale.exe not found!");
    } catch (e) {
      toast("Failed to connect to local studio server.");
    }

    requestAnimationFrame(drawLoop);
  }

  function buildPresetGrid() {
    const grid = $("presetGrid");
    grid.innerHTML = "";
    PRESETS.forEach((p) => {
      const btn = document.createElement("button");
      btn.className = "preset-chip" + (p.featured ? " featured" : "");
      btn.textContent = p.label;
      btn.onclick = () => addRemovalPreset(p);
      grid.appendChild(btn);
    });
  }

  function buildAlgoList() {
    const el = $("algoList");
    el.innerHTML = "";
    ALGORITHMS.forEach((a) => {
      const lbl = document.createElement("label");
      lbl.className = "algo-item";
      lbl.innerHTML = `<input type="checkbox" value="${a.key}" ${a.def ? "checked" : ""}/>
        <div><div class="algo-name">${a.name}</div><div class="algo-desc">${a.desc}</div></div>`;
      lbl.querySelector("input").addEventListener("change", updateSummary);
      el.appendChild(lbl);
    });
  }

  function buildColorTemplates() {
    const grid = $("cgTemplateGrid");
    grid.innerHTML = "";
    COLOR_PRESETS.forEach((p) => {
      const btn = document.createElement("button");
      btn.className = "ts-tpl-card" + (state.colorGrade.preset === p.id ? " active" : "");
      btn.innerHTML = `<div class="ts-tpl-name">${p.name}</div><div class="ts-tpl-sample">${p.sample}</div>`;
      btn.onclick = () => {
        const c = state.colorGrade;
        c.enabled = (p.id !== "natural");
        c.preset = p.id;
        c.brightness = p.br;
        c.contrast = p.ct;
        c.saturation = p.sat;
        c.shadows = p.sh;
        buildColorTemplates();
        syncColorInspector();
        updateSummary();
        toast(`Applied ${p.name} color look`);
      };
      grid.appendChild(btn);
    });
  }

  function syncColorInspector() {
    const c = state.colorGrade;
    $("chkCgEnabled").checked = c.enabled;
    $("cgBright").value = Math.round(c.brightness * 100);
    $("valCgBright").textContent = `${Math.round(c.brightness * 100)}`;
    $("cgContrast").value = Math.round(c.contrast * 100);
    $("valCgContrast").textContent = `${c.contrast.toFixed(2)}×`;
    $("cgSat").value = Math.round(c.saturation * 100);
    $("valCgSat").textContent = `${c.saturation.toFixed(2)}×`;
    $("cgShadows").value = Math.round(c.shadows * 100);
    $("valCgShadows").textContent = `${Math.round(c.shadows * 100)}`;
  }

  function loadStoredPresets() {
    try { return JSON.parse(localStorage.getItem("vu_studio_presets_v1") || "{}"); }
    catch { return {}; }
  }

  function refreshPresetDropdown() {
    const sel = $("selWorkflowPreset");
    const presets = loadStoredPresets();
    sel.innerHTML = `<option value="">Presets...</option>`;
    Object.keys(presets).sort().forEach((name) => {
      const opt = document.createElement("option");
      opt.value = name;
      opt.textContent = name;
      sel.appendChild(opt);
    });
  }

  function saveCurrentPreset() {
    const name = prompt("Enter a name for this Studio Preset (e.g. FB Reels Kling):");
    if (!name || !name.trim()) return;
    const presets = loadStoredPresets();
    presets[name.trim()] = {
      removeEnabled: state.removeEnabled,
      overlayEnabled: state.overlayEnabled,
      upscaleEnabled: state.upscaleEnabled,
      saveClean: state.saveClean,
      removals: state.removals,
      timestamp: { ...state.timestamp, lastBox: null },
      realism: { ...state.realism },
      borderCrop: { ...state.borderCrop },
      colorGrade: { ...state.colorGrade },
      ramGb: $("selRamGb").value,
      encPreset: $("selEncPreset").value,
    };
    localStorage.setItem("vu_studio_presets_v1", JSON.stringify(presets));
    refreshPresetDropdown();
    $("selWorkflowPreset").value = name.trim();
    toast(`Saved preset: ${name.trim()}`);
  }

  function applyWorkflowPreset(name) {
    const presets = loadStoredPresets();
    const p = presets[name];
    if (!p) return;
    if (p.removeEnabled !== undefined) { state.removeEnabled = !!p.removeEnabled; $("chkRemoveMaster").checked = state.removeEnabled; }
    if (p.overlayEnabled !== undefined) { state.overlayEnabled = !!p.overlayEnabled; $("chkOverlayMaster").checked = state.overlayEnabled; }
    if (p.upscaleEnabled !== undefined) {
      state.upscaleEnabled = !!p.upscaleEnabled;
      $("chkUpscaleEnabled").checked = state.upscaleEnabled;
      $("rowSaveClean").style.display = state.upscaleEnabled ? "" : "none";
      $("upscaleFields").style.opacity = state.upscaleEnabled ? "1" : "0.45";
    }
    state.saveClean = !!p.saveClean;
    $("chkSaveClean").checked = state.saveClean;
    if (Array.isArray(p.removals)) state.removals = p.removals;
    if (p.timestamp) Object.assign(state.timestamp, p.timestamp);
    if (p.realism) Object.assign(state.realism, p.realism);
    if (p.borderCrop) Object.assign(state.borderCrop, p.borderCrop);
    if (p.colorGrade) Object.assign(state.colorGrade, p.colorGrade);
    if (p.ramGb) $("selRamGb").value = p.ramGb;
    if (p.encPreset) $("selEncPreset").value = p.encPreset;

    $("chkBorderCrop").checked = state.borderCrop.enabled;
    $("borderCropFields").style.display = state.borderCrop.enabled ? "" : "none";
    $("chkAutoTrimBars").checked = state.borderCrop.autoTrimBars;
    $("selTargetAspect").value = state.borderCrop.targetAspect;
    $("rngBorderZoom").value = state.borderCrop.extraZoomPct;
    $("valBorderZoom").textContent = `${state.borderCrop.extraZoomPct}%`;
    $("chkFlipH").checked = !!state.borderCrop.flipHorizontal;
    $("chkCleanMeta").checked = state.borderCrop.cleanMetadata !== false;

    renderRemovalsList();
    buildTsTemplates(); syncTsInspector();
    buildRealismTemplates(); syncRealismInspector();
    buildColorTemplates(); syncColorInspector();
    updateSummary();
    toast(`Loaded preset: ${name}`);
  }

  function buildRealismTemplates() {
    const grid = $("realTemplateGrid");
    grid.innerHTML = "";
    REALISM_TEMPLATES.forEach((t) => {
      const btn = document.createElement("button");
      btn.className = "ts-tpl-card" + (state.realism.preset === t.id ? " active" : "");
      btn.innerHTML = `<div class="ts-tpl-name">${t.name}</div><div class="ts-tpl-sample">${t.sample}</div>`;
      btn.onclick = () => {
        const r = state.realism;
        r.enabled = true;
        r.preset = t.id;
        r.shake = t.shake;
        r.shakeFreq = t.freq;
        r.grain = t.grain;
        r.vignette = t.vig;
        r.chromaAb = t.ca;
        r.exposureBreath = t.ae;
        r.warmth = t.warm;
        buildRealismTemplates();
        syncRealismInspector();
        updateSummary();
        toast(`Applied ${t.name} POV realism — hit Play to preview live!`);
      };
      grid.appendChild(btn);
    });
  }

  function syncRealismInspector() {
    const r = state.realism;
    $("chkRealEnabled").checked = r.enabled;
    $("realShake").value = Math.round(r.shake * 100);
    $("valRealShake").textContent = `${Math.round(r.shake * 100)}%`;
    $("realFreq").value = Math.round(r.shakeFreq * 100);
    $("valRealFreq").textContent = `${r.shakeFreq.toFixed(2)}×`;
    $("realGrain").value = Math.round(r.grain * 100);
    $("valRealGrain").textContent = `${Math.round(r.grain * 100)}%`;
    $("realVig").value = Math.round(r.vignette * 100);
    $("valRealVig").textContent = `${Math.round(r.vignette * 100)}%`;
    $("realCa").value = Math.round(r.chromaAb * 100);
    $("valRealCa").textContent = `${Math.round(r.chromaAb * 100)}%`;
    $("realAe").value = Math.round(r.exposureBreath * 100);
    $("valRealAe").textContent = `${Math.round(r.exposureBreath * 100)}%`;
    $("realWarm").value = Math.round(r.warmth * 100);
    $("valRealWarm").textContent = `${Math.round(r.warmth * 100)}`;
  }

  // Computes exact live camera-shake / flip / crop-zoom transform parameters (matching C++ 1:1)
  function computeLiveTransform(r, cw, ch, timeSec, applyCropZoom = false) {
    const flipX = state.borderCrop.flipHorizontal ? -1 : 1;
    const cropZoom = (applyCropZoom && state.borderCrop.enabled)
      ? (1.0 + (state.borderCrop.extraZoomPct || 0) * 0.01)
      : 1.0;
    let dx = 0, dy = 0, deg = 0, zoom = cropZoom;
    if (r.enabled && r.shake > 0.005) {
      const sh = r.shake;
      const t = timeSec * r.shakeFreq;
      const nx = 0.55 * Math.sin(t * 2.13) + 0.30 * Math.sin(t * 5.71 + 1.3) + 0.15 * Math.sin(t * 13.4 + 0.7);
      const ny = 0.55 * Math.cos(t * 1.87 + 0.5) + 0.30 * Math.sin(t * 4.93 + 2.1) + 0.15 * Math.cos(t * 11.8 + 1.9);
      const nr = 0.65 * Math.sin(t * 1.41 + 0.9) + 0.35 * Math.cos(t * 4.17 + 2.4);
      const maxPx = Math.min(cw, ch) * 0.024 * sh;
      dx = nx * maxPx;
      dy = ny * maxPx;
      deg = nr * 1.65 * sh;
      zoom = (1.0 + 0.068 * sh) * cropZoom;
    }
    return { dx, dy, deg, zoom, flipX };
  }

  // Fast real-time 60fps watermark-removal preview patch — applied in VIDEO SPACE (BEFORE camera shake, matching C++!)
  function drawLiveWatermarkRemovalPatches(videoSrc, c, cw, ch, tf) {
    if (!state.removeEnabled || !videoSrc.videoWidth || !videoSrc.videoHeight) return;
    const active = state.removals.filter((r) => r.enabled);
    if (!active.length) return;
    const vw = videoSrc.videoWidth, vh = videoSrc.videoHeight;

    // Apply the exact same video-element transform so the removal patch stays 100% locked onto the watermark during shake/zoom/flip!
    c.save();
    if (tf) {
      c.translate(cw * 0.5 + tf.dx, ch * 0.5 + tf.dy);
      c.rotate((tf.deg * Math.PI) / 180);
      c.scale(tf.zoom * tf.flipX, tf.zoom);
      c.translate(-cw * 0.5, -ch * 0.5);
    }
    active.forEach((r) => {
      const rx = Math.round(r.x1 * cw), ry = Math.round(r.y1 * ch);
      const rw = Math.max(4, Math.round((r.x2 - r.x1) * cw));
      const rh = Math.max(4, Math.round((r.y2 - r.y1) * ch));
      const sx = Math.round(r.x1 * vw), sy = Math.round(r.y1 * vh);
      const sw = Math.max(4, Math.round((r.x2 - r.x1) * vw));
      const sh = Math.max(4, Math.round((r.y2 - r.y1) * vh));

      const stripH = Math.max(4, Math.min(14, sy));
      const srcY = sy >= stripH ? sy - stripH : Math.min(vh - stripH, sy + sh);
      c.save();
      c.beginPath();
      c.rect(rx, ry, rw, rh);
      c.clip();
      c.filter = "blur(6px)";
      c.drawImage(videoSrc, Math.max(0, sx - 6), srcY, Math.min(vw - Math.max(0, sx - 6), sw + 12), stripH, rx - 4, ry - 4, rw + 8, rh + 8);
      c.filter = "none";
      c.restore();
    });
    c.restore();
  }

  // Real-time 60fps handheld shake + exposure breathing + color grade + flip + vignette + grain preview!
  function applyLiveRealismPreview(targetVideo, c, r, cw, ch, timeSec, applyCropZoom = false, suppressShakeForEdit = false) {
    const tf = suppressShakeForEdit
      ? { dx: 0, dy: 0, deg: 0, zoom: 1, flipX: 1 }
      : computeLiveTransform(r, cw, ch, timeSec, applyCropZoom);
    if (tf.dx !== 0 || tf.dy !== 0 || tf.deg !== 0 || tf.zoom !== 1 || tf.flipX !== 1) {
      targetVideo.style.transform = `translate(${tf.dx.toFixed(2)}px, ${tf.dy.toFixed(2)}px) rotate(${tf.deg.toFixed(2)}deg) scale(${(tf.zoom * tf.flipX).toFixed(4)}, ${tf.zoom.toFixed(4)})`;
    } else {
      targetVideo.style.transform = "";
    }

    const cg = state.colorGrade;
    let bright = 1.0, cont = 1.0, sat = 1.0, sepia = 0.0, hue = 0.0;
    if (r.enabled) {
      bright *= 1.0 + 0.045 * r.exposureBreath * (0.65 * Math.sin(timeSec * 1.15) + 0.35 * Math.sin(timeSec * 3.1 + 0.8));
      if (r.warmth > 0) sepia += r.warmth * 0.35;
      else if (r.warmth < 0) hue += r.warmth * 30;
    }
    if (cg.enabled) {
      bright *= (1.0 + cg.brightness + cg.shadows * 0.35);
      cont *= cg.contrast;
      sat *= cg.saturation;
      if (cg.preset === "golden") sepia += 0.12;
      else if (cg.preset === "moody") hue -= 6;
    }
    targetVideo.style.filter = (r.enabled || cg.enabled)
      ? `brightness(${bright.toFixed(3)}) contrast(${cont.toFixed(3)}) saturate(${sat.toFixed(3)}) sepia(${sepia.toFixed(3)}) hue-rotate(${hue.toFixed(1)}deg)`
      : "";

    if (!r.enabled) return tf;

    if (r.vignette > 0.01) {
      const grad = c.createRadialGradient(cw * 0.5, ch * 0.5, Math.min(cw, ch) * 0.25, cw * 0.5, ch * 0.5, Math.max(cw, ch) * 0.72);
      grad.addColorStop(0, "rgba(0,0,0,0)");
      grad.addColorStop(1, `rgba(0,0,0,${(0.62 * r.vignette).toFixed(2)})`);
      c.fillStyle = grad;
      c.fillRect(0, 0, cw, ch);
    }

    if (r.grain > 0.02) {
      const count = Math.round(900 * r.grain);
      c.save();
      c.globalAlpha = 0.18 * r.grain;
      for (let i = 0; i < count; i++) {
        const gx = Math.random() * cw;
        const gy = Math.random() * ch;
        c.fillStyle = (i & 1) ? "#ffffff" : "#000000";
        c.fillRect(gx, gy, 1.5, 1.5);
      }
      c.restore();
    }
    return tf;
  }

  function buildTsTemplates() {
    const grid = $("tsTemplateGrid");
    grid.innerHTML = "";
    TS_TEMPLATES.forEach((t) => {
      const btn = document.createElement("button");
      btn.className = "ts-tpl-card" + (state.timestamp.style === t.id ? " active" : "");
      btn.innerHTML = `<div class="ts-tpl-name">${t.name}</div><div class="ts-tpl-sample">${t.sample}</div>`;
      btn.onclick = () => {
        const ts = state.timestamp;
        ts.enabled = true;
        ts.style = t.id;
        ts.format = t.format;
        ts.prefixLabel = t.prefix;
        ts.showRecDot = t.rec;
        ts.colorHex = t.color;
        ts.bgBox = t.bg;
        ts.bgOpacity = t.bgOp;
        ts.x = t.x;
        ts.y = t.y;
        ts.scale = t.scale;
        buildTsTemplates();
        syncTsInspector();
        updateSummary();
        toast(`Applied ${t.name} timestamp style`);
      };
      grid.appendChild(btn);
    });
  }

  function syncTsInspector() {
    const ts = state.timestamp;
    $("chkTsEnabled").checked = ts.enabled;
    $("tsDate").value = ts.dateStr;
    $("tsTime").value = ts.timeStr;
    $("tsFormat").value = ts.format;
    $("tsPrefix").value = ts.prefixLabel;
    $("tsPosX").value = Math.round(ts.x * 100);
    $("valTsX").textContent = `${Math.round(ts.x * 100)}%`;
    $("tsPosY").value = Math.round(ts.y * 100);
    $("valTsY").textContent = `${Math.round(ts.y * 100)}%`;
    $("tsScale").value = Math.round(ts.scale * 100);
    $("valTsScale").textContent = `${ts.scale.toFixed(2)}×`;
    $("tsOpacity").value = Math.round(ts.opacity * 100);
    $("valTsOpacity").textContent = `${Math.round(ts.opacity * 100)}%`;
    $("tsColor").value = ts.colorHex;
    $("chkTsRecDot").checked = ts.showRecDot;
    $("chkTsBgBox").checked = ts.bgBox;
  }

  function getTsStartEpochSec() {
    const ts = state.timestamp;
    const parts = (ts.dateStr || "2026-12-01").split("-").map((n) => parseInt(n, 10));
    const tparts = (ts.timeStr || "08:14:22").split(":").map((n) => parseInt(n, 10));
    const y = parts[0] || 2026, mo = (parts[1] || 1) - 1, d = parts[2] || 1;
    const h = tparts[0] || 0, m = tparts[1] || 0, s = tparts[2] || 0;
    return Math.floor(Date.UTC(y, mo, d, h, m, s) / 1000);
  }

  function formatTsCanvasText(ts, timeSec) {
    const totalSec = getTsStartEpochSec() + Math.max(0, timeSec);
    const whole = Math.floor(totalSec);
    const ms = Math.floor((totalSec - whole) * 100) % 100;
    const dt = new Date(whole * 1000);
    const pad2 = (n) => String(n).padStart(2, "0");
    const yr = dt.getUTCFullYear(), mo = pad2(dt.getUTCMonth() + 1), dy = pad2(dt.getUTCDate());
    const hr = dt.getUTCHours(), mn = pad2(dt.getUTCMinutes()), sc = pad2(dt.getUTCSeconds());
    const months = ["JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"];
    let txt = "";
    if (ts.format === "dmy12") {
      const h12 = pad2(hr % 12 === 0 ? 12 : hr % 12);
      txt = `${dy}/${mo}/${yr} ${h12}:${mn}:${sc} ${hr < 12 ? "AM" : "PM"}`;
    } else if (ts.format === "vhs") {
      const h12 = pad2(hr % 12 === 0 ? 12 : hr % 12);
      txt = `${months[dt.getUTCMonth()]} ${dy} ${yr}  ${h12}:${mn}:${sc} ${hr < 12 ? "AM" : "PM"}`;
    } else if (ts.format === "time_ms") {
      txt = `${yr}-${mo}-${dy} ${pad2(hr)}:${mn}:${sc}.${pad2(ms)}`;
    } else {
      txt = `${yr}-${mo}-${dy} ${pad2(hr)}:${mn}:${sc}`;
    }
    return ts.prefixLabel ? `${ts.prefixLabel}  ${txt}` : txt;
  }

  function drawTimestampCanvas(c, ts, cw, ch, timeSec) {
    if (!ts.enabled) { ts.lastBox = null; return; }
    const refDim = Math.min(cw, ch);
    const fontPx = Math.max(10, Math.round((refDim / 720) * 22 * ts.scale));
    const fontFam = ts.style === "minimal" ? "Segoe UI, sans-serif" : "Consolas, monospace";
    c.save();
    c.globalAlpha = ts.opacity;
    c.font = `700 ${fontPx}px ${fontFam}`;
    const txt = formatTsCanvasText(ts, timeSec);
    const tw = c.measureText(txt).width;
    const padX = Math.max(7, Math.round(fontPx * 0.55));
    const padY = Math.max(5, Math.round(fontPx * 0.42));
    const recSpace = ts.showRecDot ? Math.round(fontPx * 1.1) : 0;
    const boxW = tw + recSpace + padX * 2;
    const boxH = fontPx + padY * 2;

    const bx = Math.max(2, Math.min(cw - boxW - 2, Math.round(ts.x * cw)));
    const by = Math.max(2, Math.min(ch - boxH - 2, Math.round(ts.y * ch)));
    ts.lastBox = { x: bx, y: by, w: boxW, h: boxH };

    if (ts.bgBox) {
      c.fillStyle = `rgba(12, 12, 14, ${ts.bgOpacity})`;
      c.fillRect(bx, by, boxW, boxH);
      if (ts.style === "cctv" || ts.style === "bodycam" || ts.style === "minimal") {
        c.strokeStyle = "rgba(120, 120, 128, 0.7)";
        c.lineWidth = 1;
        c.strokeRect(bx, by, boxW, boxH);
      }
    }
    if (ts.showRecDot) {
      const dotOn = Math.floor(timeSec * 2) % 2 === 0;
      const rad = Math.max(3, Math.round(fontPx * 0.28));
      c.beginPath();
      c.arc(bx + padX + rad, by + boxH * 0.5, rad, 0, Math.PI * 2);
      if (dotOn) { c.fillStyle = "#ef4444"; c.fill(); }
      else { c.strokeStyle = "#7f1d1d"; c.lineWidth = 1.5; c.stroke(); }
    }
    const tx = bx + padX + recSpace;
    const ty = by + padY + fontPx * 0.85;
    c.fillStyle = "rgba(0,0,0,0.85)";
    c.fillText(txt, tx + 1.5, ty + 1.5);
    c.fillStyle = ts.colorHex;
    c.fillText(txt, tx, ty);
    c.restore();
  }

  // ---------------- Video Loading (Async, Off-Main-Thread) ----------------
  async function pickAndAddVideos() {
    try {
      const res = await fetch("/api/pick-videos", { method: "POST" }).then((r) => r.json());
      if (!res.files || !res.files.length) return;
      await addVideoPaths(res.files);
    } catch (e) {
      toast("Could not open file dialog.");
    }
  }

  async function addVideoPaths(paths) {
    showSpinner("Probing video metadata...");
    try {
      for (const p of paths) {
        if (state.videos.some((v) => v.path === p)) continue;
        const info = await fetch("/api/probe", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ video: p }),
        }).then((r) => r.json());
        if (info.error) {
          toast("Probe failed: " + info.error);
          continue;
        }
        const fps = info.fps > 0 ? info.fps : 30;
        const dur = info.duration_sec > 0 ? info.duration_sec : (info.frame_count_estimate || 30) / fps;
        const frames = Math.max(1, info.frame_count_estimate || Math.round(dur * fps));
        state.videos.push({
          path: p,
          name: basename(p),
          width: info.width || 1280,
          height: info.height || 720,
          fps,
          duration: dur,
          frames,
          url: info.video_url,
        });
      }
      if (state.activeVideoIdx < 0 && state.videos.length > 0) {
        selectVideo(0);
      } else {
        renderVideoList();
      }
      updateSummary();
    } finally {
      hideSpinner();
    }
  }

  function selectVideo(idx) {
    state.activeVideoIdx = idx;
    renderVideoList();
    const v = activeVideo();
    if (!v) {
      $("stageEmpty").style.display = "";
      $("liveStage").style.display = "none";
      $("dualStage").style.display = "none";
      $("compareStage").style.display = "none";
      $("previewMeta").textContent = "No video loaded";
      return;
    }
    $("stageEmpty").style.display = "none";
    setViewMode(state.viewMode);
    videoEl.src = v.url;
    videoEl.load();
    dualOrigEl.src = v.url;
    dualOrigEl.load();
    state.dualSource = "live";
    state.dualExactUrl = "";
    dualFxEl.src = v.url;
    dualFxEl.load();
    syncDualSourceUI();
    state.currentFrame = 0;
    $("timelineScrubber").max = Math.max(1, v.frames - 1);
    $("timelineScrubber").value = 0;
    $("previewMeta").textContent = `${v.width}×${v.height} · ${v.fps.toFixed(1)} fps · ${v.duration.toFixed(1)}s`;
    updateTimecode();
  }

  function renderVideoList() {
    const list = $("videoList");
    $("videoCount").textContent = state.videos.length;
    if (!state.videos.length) {
      list.innerHTML = `<div class="empty-hint">Click <b>+ Add Videos</b> to load MP4 / MKV / MOV / WebM files</div>`;
      return;
    }
    list.innerHTML = "";
    state.videos.forEach((v, i) => {
      const div = document.createElement("div");
      div.className = "video-item" + (i === state.activeVideoIdx ? " active" : "");
      div.innerHTML = `
        <div style="min-width:0;flex:1;">
          <div class="video-name" title="${v.path}">${v.name}</div>
          <div class="video-meta">${v.width}×${v.height} · ${v.fps.toFixed(1)} fps · ${v.duration.toFixed(1)}s</div>
        </div>
        <button class="video-del" title="Remove">✕</button>`;
      div.onclick = (e) => {
        if (e.target.classList.contains("video-del")) return;
        selectVideo(i);
      };
      div.querySelector(".video-del").onclick = () => {
        state.videos.splice(i, 1);
        if (state.activeVideoIdx >= state.videos.length) state.activeVideoIdx = state.videos.length - 1;
        selectVideo(state.activeVideoIdx);
        updateSummary();
      };
      list.appendChild(div);
    });
  }

  // ---------------- Watermark Removals ----------------
  function addRemovalPreset(p) {
    const id = state.nextId++;
    state.removals.push({
      id,
      preset: p.id,
      label: p.label.replace("+ ", ""),
      method: "inpaint",
      enabled: true,
      x1: p.roi[0], y1: p.roi[1], x2: p.roi[2], y2: p.roi[3],
      strength: 1.0,
    });
    state.selectedRemovalId = id;
    renderRemovalsList();
    updateSummary();
    toast(`Added ${p.label} watermark remover`);
  }

  function renderRemovalsList() {
    const el = $("removalList");
    $("removalCount").textContent = state.removals.filter((r) => r.enabled).length;
    el.innerHTML = "";
    if (!state.removals.length) {
      el.innerHTML = `<div class="empty-hint">No watermark removal regions. Click a preset above to add.</div>`;
      return;
    }
    state.removals.forEach((r) => {
      const sel = r.id === state.selectedRemovalId;
      const card = document.createElement("div");
      card.className = "region-card" + (sel ? " selected" : "");
      const px = Math.round(r.x1 * 100);
      const py = Math.round(r.y1 * 100);
      const pw = Math.round((r.x2 - r.x1) * 100);
      const ph = Math.round((r.y2 - r.y1) * 100);
      card.innerHTML = `
        <div class="region-top">
          <label class="region-title">
            <input type="checkbox" ${r.enabled ? "checked" : ""} />
            <span>${r.label}</span>
          </label>
          <div style="display:flex;gap:4px;align-items:center;">
            <button class="btn-link btn-reset-rm" title="Reset to preset default">Reset</button>
            <button class="video-del" title="Delete">✕</button>
          </div>
        </div>
        <div class="region-controls">
          <select class="sel-method">
            <option value="inpaint" ${r.method === "inpaint" ? "selected" : ""}>Smart Inpaint</option>
            <option value="inpaint_bright" ${r.method === "inpaint_bright" ? "selected" : ""}>Bright Mask Inpaint</option>
            <option value="inpaint_box" ${r.method === "inpaint_box" ? "selected" : ""}>Full Box Inpaint</option>
            <option value="delogo" ${r.method === "delogo" ? "selected" : ""}>Fast Delogo</option>
          </select>
        </div>
        ${sel ? `
        <div class="ctrl-grid-2" style="margin-top:4px;">
          <div class="ctrl-row" style="margin-bottom:2px;">
            <label>Pos X <span class="val-rm-x">${px}%</span></label>
            <input type="range" class="rng-rm-x" min="0" max="98" value="${px}" />
          </div>
          <div class="ctrl-row" style="margin-bottom:2px;">
            <label>Pos Y <span class="val-rm-y">${py}%</span></label>
            <input type="range" class="rng-rm-y" min="0" max="98" value="${py}" />
          </div>
          <div class="ctrl-row" style="margin-bottom:0;">
            <label>Width <span class="val-rm-w">${pw}%</span></label>
            <input type="range" class="rng-rm-w" min="2" max="100" value="${pw}" />
          </div>
          <div class="ctrl-row" style="margin-bottom:0;">
            <label>Height <span class="val-rm-h">${ph}%</span></label>
            <input type="range" class="rng-rm-h" min="2" max="100" value="${ph}" />
          </div>
        </div>` : ""}`;
      card.onclick = (e) => {
        if (e.target.tagName === "INPUT" || e.target.tagName === "SELECT" || e.target.tagName === "BUTTON") return;
        if (state.selectedRemovalId !== r.id) {
          state.selectedRemovalId = r.id;
          renderRemovalsList();
        }
      };
      card.querySelector('input[type="checkbox"]').onchange = (e) => {
        r.enabled = e.target.checked;
        $("removalCount").textContent = state.removals.filter((x) => x.enabled).length;
        updateSummary();
      };
      card.querySelector(".sel-method").onchange = (e) => { r.method = e.target.value; };
      card.querySelector(".btn-reset-rm").onclick = (e) => {
        e.stopPropagation();
        const preset = PRESETS.find((p) => p.id === r.preset) || PRESETS[PRESETS.length - 1];
        r.x1 = preset.roi[0]; r.y1 = preset.roi[1]; r.x2 = preset.roi[2]; r.y2 = preset.roi[3];
        renderRemovalsList();
      };
      card.querySelector(".video-del").onclick = (e) => {
        e.stopPropagation();
        state.removals = state.removals.filter((x) => x.id !== r.id);
        renderRemovalsList();
        updateSummary();
      };
      if (sel) {
        const rx = card.querySelector(".rng-rm-x");
        const ry = card.querySelector(".rng-rm-y");
        const rw = card.querySelector(".rng-rm-w");
        const rh = card.querySelector(".rng-rm-h");
        const vx = card.querySelector(".val-rm-x");
        const vy = card.querySelector(".val-rm-y");
        const vw = card.querySelector(".val-rm-w");
        const vh = card.querySelector(".val-rm-h");
        rx.oninput = () => {
          const w = r.x2 - r.x1;
          r.x1 = Math.min(1 - w, parseInt(rx.value, 10) / 100);
          r.x2 = Math.min(1, r.x1 + w);
          vx.textContent = `${Math.round(r.x1 * 100)}%`;
        };
        ry.oninput = () => {
          const h = r.y2 - r.y1;
          r.y1 = Math.min(1 - h, parseInt(ry.value, 10) / 100);
          r.y2 = Math.min(1, r.y1 + h);
          vy.textContent = `${Math.round(r.y1 * 100)}%`;
        };
        rw.oninput = () => {
          const w = Math.max(0.02, parseInt(rw.value, 10) / 100);
          r.x2 = Math.min(1, r.x1 + w);
          if (r.x2 - r.x1 < w) r.x1 = Math.max(0, r.x2 - w);
          vw.textContent = `${Math.round((r.x2 - r.x1) * 100)}%`;
          rx.value = Math.round(r.x1 * 100);
          vx.textContent = `${Math.round(r.x1 * 100)}%`;
        };
        rh.oninput = () => {
          const h = Math.max(0.02, parseInt(rh.value, 10) / 100);
          r.y2 = Math.min(1, r.y1 + h);
          if (r.y2 - r.y1 < h) r.y1 = Math.max(0, r.y2 - h);
          vh.textContent = `${Math.round((r.y2 - r.y1) * 100)}%`;
          ry.value = Math.round(r.y1 * 100);
          vy.textContent = `${Math.round(r.y1 * 100)}%`;
        };
      }
      el.appendChild(card);
    });
  }

  // ---------------- Custom Brand Overlays (PNG/JPG/SVG/ICO -> High-Res RGBA PNG) ----------------
  async function handleLogoFile(file) {
    if (!file) return;
    showSpinner("Preparing watermark image...");
    try {
      const url = URL.createObjectURL(file);
      const img = await new Promise((resolve, reject) => {
        const im = new Image();
        im.onload = () => resolve(im);
        im.onerror = reject;
        im.src = url;
      });
      // Rasterize onto offscreen RGBA canvas (handles SVG, ICO, WebP, JPG, transparent PNG!)
      const maxDim = 1024;
      let w = img.naturalWidth || img.width || 512;
      let h = img.naturalHeight || img.height || 512;
      if (w < 64 || h < 64) {
        const sc = 256 / Math.max(w, h);
        w = Math.round(w * sc);
        h = Math.round(h * sc);
      } else if (Math.max(w, h) > maxDim) {
        const sc = maxDim / Math.max(w, h);
        w = Math.round(w * sc);
        h = Math.round(h * sc);
      }
      const off = document.createElement("canvas");
      off.width = w;
      off.height = h;
      const octx = off.getContext("2d");
      octx.clearRect(0, 0, w, h);
      octx.drawImage(img, 0, 0, w, h);
      URL.revokeObjectURL(url);

      const blob = await new Promise((res) => off.toBlob(res, "image/png"));
      const up = await fetch("/api/upload-overlay", {
        method: "POST",
        headers: { "Content-Type": "image/png" },
        body: blob,
      }).then((r) => r.json());
      if (!up.ok) throw new Error("Upload failed");

      const previewImg = await new Promise((resolve) => {
        const im = new Image();
        im.onload = () => resolve(im);
        im.src = up.url;
      });

      const id = state.nextId++;
      state.overlays.push({
        id,
        name: file.name || `Logo_${id}.png`,
        imagePath: up.path,
        imgEl: previewImg,
        enabled: true,
        opacity: 0.85,
        removeBg: "none",
        bgTolerance: 35,
        blendMode: "normal",
        mode: "2d",
        x: 0.84,
        y: 0.84,
        width: 0.20,
        rotation: 0,
        rotX: 0,
        rotY: 0,
        rotZ: 0,
        perspective: 1.2,
        quad: [0.70, 0.76, 0.94, 0.76, 0.94, 0.92, 0.70, 0.92],
        motion: "static",
        motionSpeed: 1.0,
        driftEndX: 0.16,
        driftEndY: 0.84,
      });
      state.selectedOverlayId = id;
      renderOverlayList();
      syncOverlayInspector();
      updateSummary();
      toast(`Loaded watermark: ${file.name}`);
    } catch (e) {
      toast("Failed to load image: " + e.message);
    } finally {
      hideSpinner();
    }
  }

  function renderOverlayList() {
    const el = $("overlayList");
    el.innerHTML = "";
    state.overlays.forEach((o) => {
      const card = document.createElement("div");
      card.className = "region-card" + (o.id === state.selectedOverlayId ? " selected" : "");
      card.innerHTML = `
        <div class="region-top">
          <label class="region-title">
            <input type="checkbox" ${o.enabled ? "checked" : ""} />
            <span>${o.name}</span>
          </label>
          <button class="video-del" title="Delete">✕</button>
        </div>
        <div class="video-meta">${o.mode.toUpperCase()} · ${Math.round(o.opacity * 100)}% · ${o.motion}</div>`;
      card.onclick = () => {
        state.selectedOverlayId = o.id;
        renderOverlayList();
        syncOverlayInspector();
      };
      card.querySelector('input[type="checkbox"]').onchange = (e) => {
        o.enabled = e.target.checked;
        updateSummary();
      };
      card.querySelector(".video-del").onclick = (e) => {
        e.stopPropagation();
        state.overlays = state.overlays.filter((x) => x.id !== o.id);
        if (state.selectedOverlayId === o.id) {
          state.selectedOverlayId = state.overlays.length ? state.overlays[0].id : null;
        }
        renderOverlayList();
        syncOverlayInspector();
        updateSummary();
      };
      el.appendChild(card);
    });
  }

  function syncOverlayInspector() {
    const o = selectedOverlay();
    $("overlayControls").style.display = o ? "" : "none";
    if (!o) return;
    $("ovOpacity").value = Math.round(o.opacity * 100);
    $("valOpacity").textContent = `${Math.round(o.opacity * 100)}%`;
    $("ovWidth").value = Math.round(o.width * 100);
    $("valOvWidth").textContent = `${Math.round(o.width * 100)}%`;
    $("ovRemoveBg").value = o.removeBg;
    $("rowBgTol").style.display = o.removeBg === "none" ? "none" : "";
    $("ovBgTol").value = o.bgTolerance;
    $("valBgTol").textContent = o.bgTolerance;
    $("ovBlendMode").value = o.blendMode;
    $("ovRotation").value = o.rotation;
    $("valOvRot").textContent = `${o.rotation}°`;
    $("ovRotX").value = o.rotX;
    $("valRotX").textContent = `${o.rotX}°`;
    $("ovRotY").value = o.rotY;
    $("valRotY").textContent = `${o.rotY}°`;
    $("ovRotZ").value = o.rotZ;
    $("valRotZ").textContent = `${o.rotZ}°`;
    $("ovPersp").value = Math.round(o.perspective * 100);
    $("valPersp").textContent = `${o.perspective.toFixed(1)}×`;
    $("ovMotion").value = o.motion;
    $("ovMotionSpeed").value = Math.round(o.motionSpeed * 100);
    $("valMotionSpd").textContent = `${o.motionSpeed.toFixed(1)}×`;

    document.querySelectorAll("#ovModeGroup .seg-btn").forEach((b) => {
      b.classList.toggle("active", b.dataset.mode === o.mode);
    });
    $("grp2d").style.display = o.mode === "2d" ? "" : "none";
    $("grp3dTilt").style.display = o.mode === "3d_tilt" ? "" : "none";
    $("grp3dQuad").style.display = o.mode === "3d_quad" ? "" : "none";
  }

  // ---------------- Exact 3D & Motion Math (Matches C++ Engine 1:1) ----------------
  function computeMotionCenter(o, baseX, baseY, normW, normH, timeSec, dur) {
    const spd = Math.max(0.05, o.motionSpeed);
    if (o.motion === "drift") {
      const u = ((timeSec / Math.max(0.1, dur)) * spd) % 1;
      return [baseX + (o.driftEndX - baseX) * u, baseY + (o.driftEndY - baseY) * u];
    }
    if (o.motion === "bounce") {
      const mx = Math.max(0.04, Math.min(0.45, normW * 0.5 + 0.02));
      const my = Math.max(0.04, Math.min(0.45, normH * 0.5 + 0.02));
      const sx = Math.max(0.02, 1 - 2 * mx);
      const sy = Math.max(0.02, 1 - 2 * my);
      const ping = (v, s) => {
        let m = Math.abs(v) % (2 * s);
        return m > s ? 2 * s - m : m;
      };
      return [mx + ping((baseX - mx) + timeSec * 0.14 * spd, sx), my + ping((baseY - my) + timeSec * 0.105 * spd, sy)];
    }
    if (o.motion === "float") {
      const w = 2 * Math.PI * 0.4 * spd;
      return [baseX, Math.max(0.02, Math.min(0.98, baseY + 0.025 * Math.sin(timeSec * w)))];
    }
    if (o.motion === "corner_cycle") {
      const mx = Math.max(0.06, Math.min(0.4, normW * 0.5 + 0.04));
      const my = Math.max(0.06, Math.min(0.4, normH * 0.5 + 0.05));
      const corners = [[1 - mx, 1 - my], [mx, 1 - my], [mx, my], [1 - mx, my]];
      const period = Math.max(0.5, 4.0 / spd);
      const idx = Math.floor(timeSec / period) % 4;
      return corners[(idx + 4) % 4];
    }
    return [baseX, baseY];
  }

  function computeOverlayQuadCanvas(o, cw, ch, timeSec, dur) {
    const aspect = o.imgEl ? (o.imgEl.naturalHeight / Math.max(1, o.imgEl.naturalWidth)) : 0.5;
    const pxW = Math.max(12, o.width * cw);
    const pxH = Math.max(12, pxW * aspect);
    const normW = pxW / Math.max(1, cw);
    const normH = pxH / Math.max(1, ch);

    if (o.mode === "3d_quad") {
      const cx = (o.quad[0] + o.quad[2] + o.quad[4] + o.quad[6]) * 0.25;
      const cy = (o.quad[1] + o.quad[3] + o.quad[5] + o.quad[7]) * 0.25;
      const [mx, my] = computeMotionCenter(o, cx, cy, normW, normH, timeSec, dur);
      const dx = (mx - cx) * cw;
      const dy = (my - cy) * ch;
      return [
        [o.quad[0] * cw + dx, o.quad[1] * ch + dy],
        [o.quad[2] * cw + dx, o.quad[3] * ch + dy],
        [o.quad[4] * cw + dx, o.quad[5] * ch + dy],
        [o.quad[6] * cw + dx, o.quad[7] * ch + dy],
      ];
    }

    const [mx, my] = computeMotionCenter(o, o.x, o.y, normW, normH, timeSec, dur);
    const cx = mx * cw, cy = my * ch;
    const hw = pxW * 0.5, hh = pxH * 0.5;
    const pts = [[-hw, -hh], [hw, -hh], [hw, hh], [-hw, hh]];
    const rx = o.mode === "3d_tilt" ? (o.rotX * Math.PI) / 180 : 0;
    const ry = o.mode === "3d_tilt" ? (o.rotY * Math.PI) / 180 : 0;
    const rz = ((o.mode === "3d_tilt" ? o.rotZ : o.rotation) * Math.PI) / 180;
    const cxR = Math.cos(rx), sxR = Math.sin(rx);
    const cyR = Math.cos(ry), syR = Math.sin(ry);
    const czR = Math.cos(rz), szR = Math.sin(rz);
    const focal = Math.max(pxW, pxH) * (2.6 / Math.max(0.25, o.perspective));

    return pts.map(([lx, ly]) => {
      const x1 = lx * czR - ly * szR;
      const y1 = lx * szR + ly * czR;
      const x2 = x1;
      const y2 = y1 * cxR;
      const z2 = y1 * sxR;
      const x3 = x2 * cyR + z2 * syR;
      const y3 = y2;
      const z3 = -x2 * syR + z2 * cyR;
      const s = focal / Math.max(focal * 0.25, focal + z3);
      return [cx + x3 * s, cy + y3 * s];
    });
  }

  // Subdivided projective quad renderer on 2D Canvas (smooth live 3D perspective preview!)
  function drawPerspectiveImage(c, img, quad, opacity, blendMode) {
    const N = 6;
    const iw = img.naturalWidth, ih = img.naturalHeight;
    const [p0, p1, p2, p3] = quad;
    const lerp = (a, b, t) => [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t];
    const bilerp = (u, v) => lerp(lerp(p0, p1, u), lerp(p3, p2, u), v);

    c.save();
    c.globalAlpha = opacity;
    if (blendMode === "screen") c.globalCompositeOperation = "screen";
    else if (blendMode === "multiply") c.globalCompositeOperation = "multiply";

    function drawTri(s0, s1, s2, d0, d1, d2) {
      c.save();
      c.beginPath();
      c.moveTo(d0[0], d0[1]);
      c.lineTo(d1[0], d1[1]);
      c.lineTo(d2[0], d2[1]);
      c.closePath();
      c.clip();

      const denom = (s0[0] * (s1[1] - s2[1]) + s1[0] * (s2[1] - s0[1]) + s2[0] * (s0[1] - s1[1]));
      if (Math.abs(denom) > 1e-4) {
        const a = (d0[0] * (s1[1] - s2[1]) + d1[0] * (s2[1] - s0[1]) + d2[0] * (s0[1] - s1[1])) / denom;
        const b = (d0[1] * (s1[1] - s2[1]) + d1[1] * (s2[1] - s0[1]) + d2[1] * (s0[1] - s1[1])) / denom;
        const cc = (d0[0] * (s2[0] - s1[0]) + d1[0] * (s0[0] - s2[0]) + d2[0] * (s1[0] - s0[0])) / denom;
        const d = (d0[1] * (s2[0] - s1[0]) + d1[1] * (s0[0] - s2[0]) + d2[1] * (s1[0] - s0[0])) / denom;
        const e = (d0[0] * (s1[0] * s2[1] - s2[0] * s1[1]) + d1[0] * (s2[0] * s0[1] - s0[0] * s2[1]) + d2[0] * (s0[0] * s1[1] - s1[0] * s0[1])) / denom;
        const f = (d0[1] * (s1[0] * s2[1] - s2[0] * s1[1]) + d1[1] * (s2[0] * s0[1] - s0[0] * s2[1]) + d2[1] * (s0[0] * s1[1] - s1[0] * s0[1])) / denom;
        c.transform(a, b, cc, d, e, f);
        c.drawImage(img, 0, 0);
      }
      c.restore();
    }

    for (let iy = 0; iy < N; iy++) {
      const v0 = iy / N, v1 = (iy + 1) / N;
      for (let ix = 0; ix < N; ix++) {
        const u0 = ix / N, u1 = (ix + 1) / N;
        const d00 = bilerp(u0, v0), d10 = bilerp(u1, v0), d11 = bilerp(u1, v1), d01 = bilerp(u0, v1);
        const s00 = [u0 * iw, v0 * ih], s10 = [u1 * iw, v0 * ih], s11 = [u1 * iw, v1 * ih], s01 = [u0 * iw, v1 * ih];
        drawTri(s00, s10, s11, d00, d10, d11);
        drawTri(s00, s11, s01, d00, d11, d01);
      }
    }
    c.restore();
  }

  // ---------------- Live Canvas Draw Loop ----------------
  function drawLoop() {
    const v = activeVideo();
    if (v && state.viewMode === "live" && videoEl.clientWidth > 0 && videoEl.clientHeight > 0) {
      if (canvas.width !== videoEl.clientWidth || canvas.height !== videoEl.clientHeight) {
        canvas.width = videoEl.clientWidth;
        canvas.height = videoEl.clientHeight;
      }
      const cw = canvas.width, ch = canvas.height;
      ctx.clearRect(0, 0, cw, ch);

      const timeSec = videoEl.currentTime || 0;
      if (!videoEl.paused) {
        state.currentFrame = Math.min(v.frames - 1, Math.round(timeSec * v.fps));
        $("timelineScrubber").value = state.currentFrame;
        updateTimecode();
      }

      // 0. Live 60fps Phone POV Realism FX Preview
      // When editing watermark removal boxes on the Remove tab, keep video steady so boxes align pixel-accurately
      // with original pixels (C++ engine ALWAYS removes watermarks BEFORE applying camera shake!).
      const onRemoveTab = document.querySelector('.tab[data-tab="remove"]').classList.contains("active");
      const suppressShake = onRemoveTab && state.removeEnabled;
      const liveTf = applyLiveRealismPreview(videoEl, ctx, state.realism, cw, ch, timeSec, false, suppressShake);

      // 1. Draw Watermark Removal Boxes (only shown when on Remove tab, or live-removed when on other tabs!)
      if (state.removeEnabled) {
        if (onRemoveTab) {
          state.removals.forEach((r) => {
        if (!r.enabled) return;
        const x1 = r.x1 * cw, y1 = r.y1 * ch, x2 = r.x2 * cw, y2 = r.y2 * ch;
        const mx = (x1 + x2) * 0.5, my = (y1 + y2) * 0.5;
        const sel = r.id === state.selectedRemovalId;
        ctx.save();
        ctx.fillStyle = sel ? "rgba(225, 29, 72, 0.22)" : "rgba(217, 119, 6, 0.14)";
        ctx.strokeStyle = sel ? "#fb7185" : "#d97706";
        ctx.lineWidth = sel ? 2 : 1.5;
        ctx.fillRect(x1, y1, x2 - x1, y2 - y1);
        ctx.strokeRect(x1, y1, x2 - x1, y2 - y1);

        // Draggable label badge (always easy to grab & move even on tiny boxes!)
        ctx.fillStyle = sel ? "#e11d48" : "#b45309";
        ctx.font = "bold 11px Segoe UI";
        const tag = `MOVE · ${r.label}`;
        const tw = ctx.measureText(tag).width + 12;
        const badgeY = y1 >= 22 ? y1 - 20 : y2 + 3;
        ctx.fillRect(x1, badgeY, tw, 18);
        ctx.fillStyle = "#fff";
        ctx.fillText(tag, x1 + 6, badgeY + 13);

        if (sel) {
          // 8 handles: 4 corners + 4 edge midpoints
          const handles = [
            { k: "nw", x: x1, y: y1 }, { k: "n", x: mx, y: y1 }, { k: "ne", x: x2, y: y1 },
            { k: "e",  x: x2, y: my }, { k: "se", x: x2, y: y2 }, { k: "s", x: mx, y: y2 },
            { k: "sw", x: x1, y: y2 }, { k: "w", x: x1, y: my },
          ];
          handles.forEach((h) => {
            const hovered = hoverHit && hoverHit.kind === "rm_resize" && hoverHit.rm.id === r.id && hoverHit.handle === h.k;
            ctx.fillStyle = hovered ? "#fb7185" : "#ffffff";
            ctx.strokeStyle = "#0e0e10";
            ctx.lineWidth = 2;
            ctx.beginPath();
            ctx.arc(h.x, h.y, hovered ? 7 : 5, 0, Math.PI * 2);
            ctx.fill();
            ctx.stroke();
          });
        }
        ctx.restore();
          });
        } else {
          // On other tabs (Realism, Time, Brand, Upscale), show the watermark ALREADY REMOVED locked onto the shaken video!
          drawLiveWatermarkRemovalPatches(videoEl, ctx, cw, ch, liveTf);
        }
      }

      // 2. Draw Custom Brand Overlays (2D / 3D Perspective / Motion)
      if (state.overlayEnabled) state.overlays.forEach((o) => {
        if (!o.enabled || !o.imgEl) return;
        const quad = computeOverlayQuadCanvas(o, cw, ch, timeSec, v.duration);
        drawPerspectiveImage(ctx, o.imgEl, quad, o.opacity, o.blendMode);

        const sel = o.id === state.selectedOverlayId;
        if (sel) {
          ctx.save();
          ctx.strokeStyle = "#f4f4f5";
          ctx.lineWidth = 1.5;
          ctx.setLineDash([5, 4]);
          ctx.beginPath();
          ctx.moveTo(quad[0][0], quad[0][1]);
          for (let i = 1; i < 4; i++) ctx.lineTo(quad[i][0], quad[i][1]);
          ctx.closePath();
          ctx.stroke();
          ctx.setLineDash([]);

          if (o.mode === "3d_quad") {
            const labels = ["TL", "TR", "BR", "BL"];
            quad.forEach(([px, py], idx) => {
              ctx.fillStyle = "#f4f4f5";
              ctx.strokeStyle = "#0e0e10";
              ctx.lineWidth = 2;
              ctx.beginPath();
              ctx.arc(px, py, 7, 0, Math.PI * 2);
              ctx.fill();
              ctx.stroke();
              ctx.fillStyle = "#f4f4f5";
              ctx.font = "bold 9px Segoe UI";
              ctx.fillText(labels[idx], px + 9, py + 3);
            });
          }
          ctx.restore();
        }
      });
      // 3. Draw Live Running Timestamp
      drawTimestampCanvas(ctx, state.timestamp, cw, ch, timeSec);

      // 4. Draw Live Border-Crop / Full-Bleed Aspect Guide
      if (state.borderCrop.enabled) {
        const bc = state.borderCrop;
        const z = (bc.extraZoomPct || 0) * 0.005;
        let gx1 = cw * z, gy1 = ch * z, gx2 = cw * (1 - z), gy2 = ch * (1 - z);
        let gw = gx2 - gx1, gh = gy2 - gy1;
        if (bc.targetAspect !== "original") {
          const map = { "9:16": 9 / 16, "16:9": 16 / 9, "4:5": 4 / 5, "1:1": 1 };
          const tr = map[bc.targetAspect] || (gw / Math.max(1, gh));
          const cr = gw / Math.max(1, gh);
          if (cr > tr) {
            const nw = gh * tr;
            gx1 += (gw - nw) * 0.5;
            gx2 = gx1 + nw;
          } else if (cr < tr) {
            const nh = gw / tr;
            gy1 += (gh - nh) * 0.5;
            gy2 = gy1 + nh;
          }
        }
        ctx.save();
        ctx.fillStyle = "rgba(0, 0, 0, 0.52)";
        ctx.fillRect(0, 0, cw, gy1);
        ctx.fillRect(0, gy2, cw, ch - gy2);
        ctx.fillRect(0, gy1, gx1, gy2 - gy1);
        ctx.fillRect(gx2, gy1, cw - gx2, gy2 - gy1);
        ctx.strokeStyle = "#f4f4f5";
        ctx.lineWidth = 1.5;
        ctx.setLineDash([6, 4]);
        ctx.strokeRect(gx1, gy1, gx2 - gx1, gy2 - gy1);
        ctx.setLineDash([]);
        ctx.fillStyle = "rgba(14, 14, 16, 0.85)";
        const lbl = `CROP: ${bc.targetAspect === "original" ? "TRIM + ZOOM" : bc.targetAspect + " FULL-BLEED"}`;
        ctx.font = "bold 10.5px Segoe UI";
        const lw = ctx.measureText(lbl).width + 12;
        ctx.fillRect(gx1 + 6, gy1 + 6, lw, 18);
        ctx.fillStyle = "#f4f4f5";
        ctx.fillText(lbl, gx1 + 12, gy1 + 18);
        ctx.restore();
      }
    } else if (v && state.viewMode === "dual" && dualFxEl.clientWidth > 0 && dualFxEl.clientHeight > 0) {
      // Side-by-Side Synced Dual Video Player: Left = untouched Original, Right = live 60fps Effects!
      if (dualCanvas.width !== dualFxEl.clientWidth || dualCanvas.height !== dualFxEl.clientHeight) {
        dualCanvas.width = dualFxEl.clientWidth;
        dualCanvas.height = dualFxEl.clientHeight;
      }
      const cw = dualCanvas.width, ch = dualCanvas.height;
      dualCtx.clearRect(0, 0, cw, ch);

      const timeSec = dualOrigEl.currentTime || 0;
      if (!dualOrigEl.paused) {
        if (Math.abs((dualFxEl.currentTime || 0) - timeSec) > 0.08) {
          dualFxEl.currentTime = timeSec;
        }
        state.currentFrame = Math.min(v.frames - 1, Math.round(timeSec * v.fps));
        $("timelineScrubber").value = state.currentFrame;
        updateTimecode();
      }
      if (state.dualSource === "exact" && state.dualExactUrl) {
        // Exact C++ rendered MP4 already has ALL effects baked in pixel-perfectly!
        dualFxEl.style.transform = "";
        dualFxEl.style.filter = "";
      } else {
        // Live All-FX Combined Mode: Watermark Removal (locked in video space BEFORE shake!) + Auto-Crop Zoom + Realism + Color Grade + Brand + Timestamp!
        const dualTf = applyLiveRealismPreview(dualFxEl, dualCtx, state.realism, cw, ch, timeSec, true, false);
        drawLiveWatermarkRemovalPatches(dualFxEl, dualCtx, cw, ch, dualTf);
        if (state.overlayEnabled) {
          state.overlays.forEach((o) => {
            if (!o.enabled || !o.imgEl) return;
            const quad = computeOverlayQuadCanvas(o, cw, ch, timeSec, v.duration);
            drawPerspectiveImage(dualCtx, o.imgEl, quad, o.opacity, o.blendMode);
          });
        }
        drawTimestampCanvas(dualCtx, state.timestamp, cw, ch, timeSec);
        if (state.borderCrop.enabled && state.borderCrop.targetAspect !== "original") {
          const bc = state.borderCrop;
          const map = { "9:16": 9 / 16, "16:9": 16 / 9, "4:5": 4 / 5, "1:1": 1 };
          const tr = map[bc.targetAspect] || (cw / Math.max(1, ch));
          const cr = cw / Math.max(1, ch);
          let gx1 = 0, gy1 = 0, gx2 = cw, gy2 = ch;
          if (cr > tr) { const nw = ch * tr; gx1 = (cw - nw) * 0.5; gx2 = gx1 + nw; }
          else if (cr < tr) { const nh = cw / tr; gy1 = (ch - nh) * 0.5; gy2 = gy1 + nh; }
          dualCtx.save();
          dualCtx.fillStyle = "rgba(0,0,0,0.62)";
          dualCtx.fillRect(0, 0, cw, gy1); dualCtx.fillRect(0, gy2, cw, ch - gy2);
          dualCtx.fillRect(0, gy1, gx1, gy2 - gy1); dualCtx.fillRect(gx2, gy1, cw - gx2, gy2 - gy1);
          dualCtx.strokeStyle = "rgba(244,244,245,0.85)"; dualCtx.lineWidth = 1.5; dualCtx.setLineDash([5, 4]);
          dualCtx.strokeRect(gx1, gy1, gx2 - gx1, gy2 - gy1);
          dualCtx.restore();
        }
      }
    }
    requestAnimationFrame(drawLoop);
  }

  // ---------------- Interactive Canvas Drag & Resize ----------------
  let drag = null;
  let hoverHit = null;

  const HANDLE_CURSORS = {
    nw: "nwse-resize", se: "nwse-resize",
    ne: "nesw-resize", sw: "nesw-resize",
    n: "ns-resize", s: "ns-resize",
    e: "ew-resize", w: "ew-resize",
  };

  function pointInQuad(px, py, q) {
    let inside = false;
    for (let i = 0, j = 3; i < 4; j = i++) {
      const xi = q[i][0], yi = q[i][1], xj = q[j][0], yj = q[j][1];
      if ((yi > py) !== (yj > py) && px < ((xj - xi) * (py - yi)) / (yj - yi + 1e-6) + xi) inside = !inside;
    }
    return inside;
  }

  function hitTestCanvas(mx, my) {
    const v = activeVideo();
    if (!v) return null;
    const cw = canvas.width, ch = canvas.height;
    const timeSec = videoEl.currentTime || 0;

    // 0. Timestamp box (drag to move anywhere)
    if (state.timestamp.enabled && state.timestamp.lastBox) {
      const b = state.timestamp.lastBox;
      if (mx >= b.x && mx <= b.x + b.w && my >= b.y && my <= b.y + b.h) {
        return { kind: "ts_move", cursor: "move" };
      }
    }

    // 1. Selected overlay 3D corner pins
    const selOv = selectedOverlay();
    if (selOv && selOv.enabled && selOv.mode === "3d_quad") {
      const quad = computeOverlayQuadCanvas(selOv, cw, ch, timeSec, v.duration);
      for (let i = 0; i < 4; i++) {
        if (Math.hypot(mx - quad[i][0], my - quad[i][1]) < 14) {
          return { kind: "ov_pin", ov: selOv, pinIdx: i, cursor: "grab" };
        }
      }
    }

    // 2. Removal box handles (8 handles) + draggable title badge + box body
    // Check selected removal box first so it's effortless to edit
    const orderedRemovals = [...state.removals].sort((a, b) =>
      (a.id === state.selectedRemovalId ? 1 : 0) - (b.id === state.selectedRemovalId ? 1 : 0)
    );
    for (let i = orderedRemovals.length - 1; i >= 0; i--) {
      const r = orderedRemovals[i];
      if (!r.enabled) continue;
      const x1 = r.x1 * cw, y1 = r.y1 * ch, x2 = r.x2 * cw, y2 = r.y2 * ch;
      const bw = x2 - x1, bh = y2 - y1;
      const midX = (x1 + x2) * 0.5, midY = (y1 + y2) * 0.5;

      // Draggable title badge (always grabs move!)
      const badgeY = y1 >= 22 ? y1 - 20 : y2 + 3;
      if (mx >= x1 && mx <= x1 + 110 && my >= badgeY && my <= badgeY + 19) {
        return { kind: "rm_move", rm: r, cursor: "grab" };
      }

      // Adaptive handle radius so tiny boxes still have a clear inner Move zone
      const hitR = Math.max(6, Math.min(11, Math.min(bw, bh) * 0.28));
      const handles = [
        { k: "nw", x: x1, y: y1 }, { k: "ne", x: x2, y: y1 },
        { k: "se", x: x2, y: y2 }, { k: "sw", x: x1, y: y2 },
        { k: "n", x: midX, y: y1 }, { k: "s", x: midX, y: y2 },
        { k: "w", x: x1, y: midY }, { k: "e", x: x2, y: midY },
      ];
      for (const h of handles) {
        if (Math.hypot(mx - h.x, my - h.y) <= hitR) {
          return { kind: "rm_resize", rm: r, handle: h.k, cursor: HANDLE_CURSORS[h.k] };
        }
      }
      if (mx >= x1 && mx <= x2 && my >= y1 && my <= y2) {
        return { kind: "rm_move", rm: r, cursor: "move" };
      }
    }

    // 3. Custom overlays (move)
    for (let i = state.overlays.length - 1; i >= 0; i--) {
      const o = state.overlays[i];
      if (!o.enabled || !o.imgEl) continue;
      const quad = computeOverlayQuadCanvas(o, cw, ch, timeSec, v.duration);
      if (pointInQuad(mx, my, quad)) {
        return { kind: "ov_move", ov: o, cursor: "move" };
      }
    }
    return null;
  }

  canvas.addEventListener("mousemove", (e) => {
    if (drag) return;
    const rect = canvas.getBoundingClientRect();
    const hit = hitTestCanvas(e.clientX - rect.left, e.clientY - rect.top);
    hoverHit = hit;
    canvas.style.cursor = hit ? hit.cursor : "default";
  });

  canvas.addEventListener("mousedown", (e) => {
    const v = activeVideo();
    if (!v) return;
    const rect = canvas.getBoundingClientRect();
    const mx = e.clientX - rect.left;
    const my = e.clientY - rect.top;
    const cw = canvas.width, ch = canvas.height;
    const hit = hitTestCanvas(mx, my);
    if (!hit) return;

    if (hit.kind === "ts_move") {
      drag = { kind: "ts_move", startX: mx / cw, startY: my / ch, origX: state.timestamp.x, origY: state.timestamp.y };
    } else if (hit.kind === "ov_pin") {
      drag = { kind: "ov_pin", ov: hit.ov, pinIdx: hit.pinIdx };
    } else if (hit.kind === "ov_move") {
      state.selectedOverlayId = hit.ov.id;
      renderOverlayList();
      syncOverlayInspector();
      drag = {
        kind: "ov_move", ov: hit.ov,
        startX: mx / cw, startY: my / ch,
        origX: hit.ov.x, origY: hit.ov.y,
        origQuad: [...hit.ov.quad],
      };
    } else if (hit.kind === "rm_resize") {
      state.selectedRemovalId = hit.rm.id;
      renderRemovalsList();
      drag = { kind: "rm_resize", rm: hit.rm, handle: hit.handle };
    } else if (hit.kind === "rm_move") {
      state.selectedRemovalId = hit.rm.id;
      renderRemovalsList();
      drag = {
        kind: "rm_move", rm: hit.rm,
        startX: mx / cw, startY: my / ch,
        ox1: hit.rm.x1, oy1: hit.rm.y1, ox2: hit.rm.x2, oy2: hit.rm.y2,
      };
    }
  });

  window.addEventListener("mousemove", (e) => {
    if (!drag) return;
    const rect = canvas.getBoundingClientRect();
    const nx = Math.max(0, Math.min(1, (e.clientX - rect.left) / Math.max(1, rect.width)));
    const ny = Math.max(0, Math.min(1, (e.clientY - rect.top) / Math.max(1, rect.height)));

    if (drag.kind === "ts_move") {
      state.timestamp.x = Math.max(0, Math.min(0.96, drag.origX + (nx - drag.startX)));
      state.timestamp.y = Math.max(0, Math.min(0.96, drag.origY + (ny - drag.startY)));
      $("tsPosX").value = Math.round(state.timestamp.x * 100);
      $("valTsX").textContent = `${Math.round(state.timestamp.x * 100)}%`;
      $("tsPosY").value = Math.round(state.timestamp.y * 100);
      $("valTsY").textContent = `${Math.round(state.timestamp.y * 100)}%`;
    } else if (drag.kind === "ov_pin") {
      drag.ov.quad[drag.pinIdx * 2] = nx;
      drag.ov.quad[drag.pinIdx * 2 + 1] = ny;
    } else if (drag.kind === "ov_move") {
      const dx = nx - drag.startX;
      const dy = ny - drag.startY;
      if (drag.ov.mode === "3d_quad") {
        for (let i = 0; i < 4; i++) {
          drag.ov.quad[i * 2] = Math.max(0, Math.min(1, drag.origQuad[i * 2] + dx));
          drag.ov.quad[i * 2 + 1] = Math.max(0, Math.min(1, drag.origQuad[i * 2 + 1] + dy));
        }
      } else {
        drag.ov.x = Math.max(0.02, Math.min(0.98, drag.origX + dx));
        drag.ov.y = Math.max(0.02, Math.min(0.98, drag.origY + dy));
      }
    } else if (drag.kind === "rm_move") {
      const dx = nx - drag.startX;
      const dy = ny - drag.startY;
      const w = drag.ox2 - drag.ox1;
      const h = drag.oy2 - drag.oy1;
      const x1 = Math.max(0, Math.min(1 - w, drag.ox1 + dx));
      const y1 = Math.max(0, Math.min(1 - h, drag.oy1 + dy));
      drag.rm.x1 = x1; drag.rm.y1 = y1; drag.rm.x2 = x1 + w; drag.rm.y2 = y1 + h;
    } else if (drag.kind === "rm_resize") {
      const r = drag.rm;
      if (drag.handle.includes("w")) r.x1 = Math.min(r.x2 - 0.02, nx);
      if (drag.handle.includes("e")) r.x2 = Math.max(r.x1 + 0.02, nx);
      if (drag.handle.includes("n")) r.y1 = Math.min(r.y2 - 0.02, ny);
      if (drag.handle.includes("s")) r.y2 = Math.max(r.y1 + 0.02, ny);
    }
  });

  window.addEventListener("mouseup", () => {
    if (drag && (drag.kind === "rm_move" || drag.kind === "rm_resize")) {
      renderRemovalsList();
    }
    drag = null;
  });

  // Keyboard arrow-key fine nudging for selected removal box
  window.addEventListener("keydown", (e) => {
    if (e.target.tagName === "INPUT" || e.target.tagName === "SELECT" || e.target.tagName === "TEXTAREA") return;
    if (!["ArrowUp", "ArrowDown", "ArrowLeft", "ArrowRight"].includes(e.key)) return;
    const r = state.removals.find((x) => x.id === state.selectedRemovalId && x.enabled);
    if (!r) return;
    e.preventDefault();
    const step = e.shiftKey ? 0.02 : 0.005;
    if (e.ctrlKey) {
      if (e.key === "ArrowRight") r.x2 = Math.min(1, r.x2 + step);
      if (e.key === "ArrowLeft")  r.x2 = Math.max(r.x1 + 0.02, r.x2 - step);
      if (e.key === "ArrowDown")  r.y2 = Math.min(1, r.y2 + step);
      if (e.key === "ArrowUp")    r.y2 = Math.max(r.y1 + 0.02, r.y2 - step);
    } else {
      const w = r.x2 - r.x1, h = r.y2 - r.y1;
      if (e.key === "ArrowRight") { r.x1 = Math.min(1 - w, r.x1 + step); r.x2 = r.x1 + w; }
      if (e.key === "ArrowLeft")  { r.x1 = Math.max(0, r.x1 - step); r.x2 = r.x1 + w; }
      if (e.key === "ArrowDown")  { r.y1 = Math.min(1 - h, r.y1 + step); r.y2 = r.y1 + h; }
      if (e.key === "ArrowUp")    { r.y1 = Math.max(0, r.y1 - step); r.y2 = r.y1 + h; }
    }
    renderRemovalsList();
  });

  // ---------------- Build Watermark Config Payload ----------------
  function buildWatermarkConfig() {
    return {
      removals: state.removeEnabled ? state.removals.filter((r) => r.enabled).map((r) => ({
        preset: r.preset,
        method: r.method,
        enabled: true,
        x1: r.x1, y1: r.y1, x2: r.x2, y2: r.y2,
        strength: r.strength,
      })) : [],
      overlays: state.overlayEnabled ? state.overlays.filter((o) => o.enabled && o.imagePath).map((o) => ({
        enabled: true,
        image_path: o.imagePath,
        opacity: o.opacity,
        remove_bg: o.removeBg,
        bg_tolerance: o.bgTolerance,
        blend_mode: o.blendMode,
        mode: o.mode,
        x: o.x, y: o.y, width: o.width,
        rotation: o.rotation,
        rot_x: o.rotX, rot_y: o.rotY, rot_z: o.rotZ, perspective: o.perspective,
        quad: o.quad,
        motion: o.motion,
        motion_speed: o.motionSpeed,
        drift_end_x: o.driftEndX, drift_end_y: o.driftEndY,
      })) : [],
      timestamp: {
        enabled: state.timestamp.enabled,
        style: state.timestamp.style,
        start_epoch_sec: getTsStartEpochSec(),
        format: state.timestamp.format,
        prefix_label: state.timestamp.prefixLabel,
        show_rec_dot: state.timestamp.showRecDot,
        x: state.timestamp.x,
        y: state.timestamp.y,
        scale: state.timestamp.scale,
        opacity: state.timestamp.opacity,
        color_hex: state.timestamp.colorHex,
        bg_box: state.timestamp.bgBox,
        bg_opacity: state.timestamp.bgOpacity,
      },
      realism: {
        enabled: state.realism.enabled,
        preset: state.realism.preset,
        shake: state.realism.shake,
        shake_freq: state.realism.shakeFreq,
        grain: state.realism.grain,
        vignette: state.realism.vignette,
        chroma_ab: state.realism.chromaAb,
        exposure_breath: state.realism.exposureBreath,
        warmth: state.realism.warmth,
      },
      border_crop: {
        enabled: state.borderCrop.enabled,
        auto_trim_bars: state.borderCrop.autoTrimBars,
        target_aspect: state.borderCrop.targetAspect,
        extra_zoom_pct: state.borderCrop.extraZoomPct,
        flip_horizontal: state.borderCrop.flipHorizontal,
        clean_metadata: state.borderCrop.cleanMetadata,
      },
      color_grade: {
        enabled: state.colorGrade.enabled,
        preset: state.colorGrade.preset,
        brightness: state.colorGrade.brightness,
        contrast: state.colorGrade.contrast,
        saturation: state.colorGrade.saturation,
        shadows: state.colorGrade.shadows,
      },
    };
  }

  function getSelectedScales() {
    return Array.from(document.querySelectorAll("#scaleChips input:checked")).map((el) => parseInt(el.value, 10));
  }
  function getSelectedAlgos() {
    return Array.from(document.querySelectorAll("#algoList input:checked")).map((el) => el.value);
  }

  // ---------------- Async Off-Thread Rendered Before/After Preview ----------------
  async function renderPreviewFrame() {
    const v = activeVideo();
    if (!v) { toast("Load a video first!"); return; }
    videoEl.pause();
    dualOrigEl.pause();
    dualFxEl.pause();
    $("btnPlayPause").innerHTML = SVG_PLAY;
    setViewMode("compare");
    showSpinner("Rendering exact C++ Before/After preview...");

    const scales = getSelectedScales();
    const algos = getSelectedAlgos();
    const payload = {
      video: v.path,
      frame: state.currentFrame,
      scale: state.upscaleEnabled ? (scales[0] || 2) : 1,
      upscaler: algos[0] || "mfsr",
      progressive: $("chkProgressive").checked,
      denoise: $("selDenoise").value,
      deblock: $("selDeblock").value,
      sharpen: parseInt($("rngSharpen").value, 10) / 100,
      halo: $("chkHalo").checked,
      watermark_config: buildWatermarkConfig(),
    };

    try {
      const res = await fetch("/api/preview", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload),
      }).then((r) => r.json());
      if (res.superseded) return;
      if (!res.ok) {
        toast("Preview error: " + (res.error || "failed"));
        return;
      }
      $("imgBefore").src = res.before_url + "&t=" + Date.now();
      $("imgAfter").src = res.after_url + "&t=" + Date.now();
      $("previewMeta").textContent = `Preview F${res.frame} (${payload.scale}× ${state.upscaleEnabled ? payload.upscaler : "1× FX"}) · ${res.elapsed_ms} ms`;
    } catch (e) {
      toast("Preview request failed.");
    } finally {
      hideSpinner();
    }
  }

  function syncDualSourceUI() {
    document.querySelectorAll("#dualSrcGroup .seg-btn").forEach((b) => {
      b.classList.toggle("active", b.dataset.dualsrc === state.dualSource);
    });
    const tag = $("dualRightTag");
    if (tag) {
      tag.textContent = (state.dualSource === "exact" && state.dualExactUrl)
        ? "ALL EFFECTS (EXACT C++)"
        : "ALL EFFECTS (LIVE)";
    }
  }

  async function renderDualExactClip() {
    const v = activeVideo();
    if (!v) { toast("Load a video first!"); return; }
    videoEl.pause(); dualOrigEl.pause(); dualFxEl.pause();
    $("btnPlayPause").innerHTML = SVG_PLAY;
    setViewMode("dual");
    showSpinner("Rendering exact C++ All-Effects preview video...");

    const scales = getSelectedScales();
    const algos = getSelectedAlgos();
    const payload = {
      video: v.path,
      scale: state.upscaleEnabled ? (scales[0] || 2) : 1,
      upscaler: algos[0] || "mfsr",
      progressive: $("chkProgressive").checked,
      denoise: $("selDenoise").value,
      deblock: $("selDeblock").value,
      sharpen: parseInt($("rngSharpen").value, 10) / 100,
      halo: $("chkHalo").checked,
      max_frames: Math.min(v.frames, 240),
      ram_gb: parseInt($("selRamGb").value, 10) || 8,
      watermark_config: buildWatermarkConfig(),
    };

    try {
      const res = await fetch("/api/preview-clip", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(payload),
      }).then((r) => r.json());
      if (res.superseded) return;
      if (!res.ok) {
        toast("Preview clip error: " + (res.error || "failed"));
        return;
      }
      state.dualExactUrl = res.clip_url + "&t=" + Date.now();
      state.dualSource = "exact";
      dualFxEl.src = state.dualExactUrl;
      dualFxEl.load();
      dualOrigEl.currentTime = 0;
      dualFxEl.currentTime = 0;
      state.currentFrame = 0;
      $("timelineScrubber").value = 0;
      updateTimecode();
      syncDualSourceUI();
      $("previewMeta").textContent = `Exact All-FX Clip ready (${(res.elapsed_ms / 1000).toFixed(1)}s) — hit Play!`;
      toast("Exact C++ All-Effects clip ready! Playing side-by-side...");
      dualFxEl.onloadeddata = () => {
        dualOrigEl.play();
        dualFxEl.play();
        $("btnPlayPause").innerHTML = SVG_PAUSE;
        dualFxEl.onloadeddata = null;
      };
    } catch (e) {
      toast("Preview clip request failed.");
    } finally {
      hideSpinner();
    }
  }

  function setViewMode(mode) {
    state.viewMode = mode;
    document.querySelectorAll("#viewModeGroup .seg-btn").forEach((b) => b.classList.toggle("active", b.dataset.view === mode));
    const hasVid = !!activeVideo();
    $("liveStage").style.display = hasVid && mode === "live" ? "flex" : "none";
    $("dualStage").style.display = hasVid && mode === "dual" ? "flex" : "none";
    $("dualModeTools").style.display = hasVid && mode === "dual" ? "flex" : "none";
    $("compareStage").style.display = hasVid && mode === "compare" ? "flex" : "none";
    $("zoomGroup").style.display = hasVid && mode === "compare" ? "flex" : "none";
    $("btnRenderPreview").style.display = mode === "dual" ? "none" : "";
    if (mode === "dual" && hasVid) {
      videoEl.pause();
      const t = state.currentFrame / Math.max(1, activeVideo().fps);
      dualOrigEl.currentTime = t;
      dualFxEl.currentTime = t;
      $("btnPlayPause").innerHTML = SVG_PLAY;
      syncDualSourceUI();
    } else if (mode === "live" && hasVid) {
      dualOrigEl.pause();
      dualFxEl.pause();
      videoEl.currentTime = state.currentFrame / Math.max(1, activeVideo().fps);
      $("btnPlayPause").innerHTML = SVG_PLAY;
    }
  }

  // ---------------- Batch Export & Polling ----------------
  async function startBatch() {
    if (!state.videos.length) { toast("Please add at least one video."); return; }
    const scales = getSelectedScales();
    const algos = getSelectedAlgos();
    if (state.upscaleEnabled && (!scales.length || !algos.length)) {
      toast("Select at least one Scale and one Algorithm in the Upscale tab.");
      return;
    }

    const payload = {
      inputs: state.videos.map((v) => v.path),
      output_dir: $("outputDirInput").value,
      watermark_only: !state.upscaleEnabled,
      save_clean: state.saveClean,
      scales,
      algorithms: algos,
      progressive: $("chkProgressive").checked,
      preview_24: $("chkPreview24").checked,
      preset: $("selPreset").value,
      denoise: $("selDenoise").value,
      deblock: $("selDeblock").value,
      sharpen: parseInt($("rngSharpen").value, 10) / 100,
      halo: $("chkHalo").checked,
      codec: $("selCodec").value,
      crf: parseInt($("rngCrf").value, 10),
      enc_preset: $("selEncPreset").value,
      copy_audio: $("chkCopyAudio").checked,
      backend: $("selBackend").value,
      ram_gb: parseInt($("selRamGb").value, 10) || 8,
      overwrite: $("chkOverwrite").checked,
      watermark_config: buildWatermarkConfig(),
    };

    const res = await fetch("/api/jobs/start", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify(payload),
    }).then((r) => r.json());
    if (!res.ok) {
      toast(res.error || "Failed to start batch.");
      return;
    }
    state.running = true;
    $("btnStart").style.display = "none";
    $("btnCancel").style.display = "";
    pollStatus();
  }

  function pollStatus() {
    clearTimeout(state.pollTimer);
    fetch("/api/jobs/status")
      .then((r) => r.json())
      .then((st) => {
        $("overallBar").style.width = `${Math.min(100, st.overall_pct || 0).toFixed(1)}%`;
        const fpsTxt = st.fps > 0 ? ` · ${st.fps.toFixed(1)} fps` : "";
        $("statusText").textContent = `${st.status_text}${fpsTxt}`;
        if (st.logs && st.logs.length) {
          const logEl = $("logOutput");
          logEl.textContent = st.logs.join("\n");
          logEl.scrollTop = logEl.scrollHeight;
        }
        if (st.running) {
          state.pollTimer = setTimeout(pollStatus, 350);
        } else {
          state.running = false;
          $("btnStart").style.display = "";
          $("btnCancel").style.display = "none";
          if (st.error) toast("Error: " + st.error);
          else if (st.cancelled) toast("Processing cancelled.");
          else toast("All jobs finished! Click Open to view outputs.");
        }
      })
      .catch(() => {
        if (state.running) state.pollTimer = setTimeout(pollStatus, 800);
      });
  }

  // ---------------- UI Helpers & Event Bindings ----------------
  function showSpinner(msg) {
    $("previewSpinnerText").textContent = msg || "Processing...";
    $("previewSpinner").style.display = "flex";
  }
  function hideSpinner() {
    $("previewSpinner").style.display = "none";
  }

  function updateTimecode() {
    const v = activeVideo();
    if (!v) return;
    const sec = state.currentFrame / Math.max(1, v.fps);
    const m = Math.floor(sec / 60);
    const s = (sec - m * 60).toFixed(2).padStart(5, "0");
    $("timecodeLabel").textContent = `${String(m).padStart(2, "0")}:${s} · F${state.currentFrame}`;
  }

  function updateSummary() {
    const nv = state.videos.length;
    const nRm = state.removeEnabled ? state.removals.filter((r) => r.enabled).length : 0;
    const nOv = state.overlayEnabled ? state.overlays.filter((o) => o.enabled).length : 0;
    const scales = getSelectedScales();
    const algos = getSelectedAlgos();

    // Update live green active dots on each tab button
    const setDot = (id, on) => { const el = $(id); if (el) el.classList.toggle("on", !!on); };
    setDot("dot-remove", nRm > 0 || state.borderCrop.enabled || state.borderCrop.flipHorizontal);
    setDot("dot-overlay", nOv > 0);
    setDot("dot-timestamp", state.timestamp.enabled);
    setDot("dot-realism", state.realism.enabled || state.colorGrade.enabled);
    setDot("dot-upscale", state.upscaleEnabled);

    const parts = [`${nv} video(s)`];
    if (nRm) parts.push(`${nRm} WM remover(s)`);
    if (nOv) parts.push(`${nOv} brand overlay(s)`);
    if (state.timestamp.enabled) parts.push(`Timestamp (${state.timestamp.style.toUpperCase()})`);
    if (state.realism.enabled) parts.push(`Phone POV (${state.realism.preset})`);
    if (state.colorGrade.enabled) parts.push(`Color (${state.colorGrade.preset})`);
    if (state.borderCrop.enabled) parts.push(`Auto-Crop (${state.borderCrop.targetAspect})`);
    if (!state.upscaleEnabled) parts.push("1× Original Res");
    else parts.push(`${scales.map((s) => s + "×").join("/") || "none"} × ${algos.length} algo(s)`);
    const totalOut = nv * (!state.upscaleEnabled ? 1 : (scales.length * algos.length + (state.saveClean ? 1 : 0)));
    parts.push(`-> ${totalOut} output(s)`);
    $("jobSummary").textContent = parts.join(" · ");
  }

  function bindUI() {
    // Tabs
    document.querySelectorAll(".tab").forEach((btn) => {
      btn.onclick = () => {
        document.querySelectorAll(".tab").forEach((b) => b.classList.remove("active"));
        document.querySelectorAll(".tab-pane").forEach((p) => p.classList.remove("active"));
        btn.classList.add("active");
        $("tab-" + btn.dataset.tab).classList.add("active");
      };
    });

    // Video actions
    $("btnAddVideosTop").onclick = pickAndAddVideos;
    $("btnAddVideos").onclick = pickAndAddVideos;
    $("btnAddVideosCenter").onclick = pickAndAddVideos;
    $("btnClearVideos").onclick = () => {
      state.videos = [];
      selectVideo(-1);
      updateSummary();
    };

    // Output folder
    $("btnPickOutDir").onclick = async () => {
      const r = await fetch("/api/pick-folder", { method: "POST" }).then((x) => x.json());
      if (r.folder) {
        state.outputDir = r.folder;
        $("outputDirInput").value = r.folder;
      }
    };
    $("btnOpenOutDir").onclick = () => {
      fetch("/api/open-folder", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ folder: $("outputDirInput").value }),
      });
    };

    // Per-tab master enable toggles
    $("chkRemoveMaster").onchange = (e) => { state.removeEnabled = e.target.checked; updateSummary(); };
    $("chkOverlayMaster").onchange = (e) => { state.overlayEnabled = e.target.checked; updateSummary(); };
    $("chkUpscaleEnabled").onchange = (e) => {
      state.upscaleEnabled = e.target.checked;
      $("rowSaveClean").style.display = state.upscaleEnabled ? "" : "none";
      $("upscaleFields").style.opacity = state.upscaleEnabled ? "1" : "0.45";
      updateSummary();
    };
    $("chkSaveClean").onchange = (e) => { state.saveClean = e.target.checked; updateSummary(); };
    $("btnClearRemovals").onclick = () => { state.removals = []; renderRemovalsList(); updateSummary(); };

    // Logo Dropzone (PNG/JPG/SVG/ICO/WebP)
    const dz = $("logoDropzone");
    const fi = $("logoFileInput");
    dz.onclick = () => fi.click();
    fi.onchange = (e) => { if (e.target.files[0]) handleLogoFile(e.target.files[0]); fi.value = ""; };
    dz.ondragover = (e) => { e.preventDefault(); dz.classList.add("dragover"); };
    dz.ondragleave = () => dz.classList.remove("dragover");
    dz.ondrop = (e) => {
      e.preventDefault();
      dz.classList.remove("dragover");
      if (e.dataTransfer.files[0]) handleLogoFile(e.dataTransfer.files[0]);
    };

    // Also allow dropping logo directly onto the video viewport!
    const vw = $("viewportWrap");
    vw.ondragover = (e) => e.preventDefault();
    vw.ondrop = (e) => {
      e.preventDefault();
      const f = e.dataTransfer.files[0];
      if (f && (f.type.startsWith("image/") || /\.(svg|ico|png|jpg|jpeg|webp|bmp)$/i.test(f.name))) {
        handleLogoFile(f);
        document.querySelector('.tab[data-tab="overlay"]').click();
      }
    };

    // Overlay inspector bindings
    $("ovOpacity").oninput = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.opacity = e.target.value / 100;
      $("valOpacity").textContent = `${e.target.value}%`;
    };
    $("ovWidth").oninput = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.width = e.target.value / 100;
      $("valOvWidth").textContent = `${e.target.value}%`;
    };
    $("ovRemoveBg").onchange = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.removeBg = e.target.value;
      $("rowBgTol").style.display = o.removeBg === "none" ? "none" : "";
    };
    $("ovBgTol").oninput = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.bgTolerance = parseInt(e.target.value, 10);
      $("valBgTol").textContent = o.bgTolerance;
    };
    $("ovBlendMode").onchange = (e) => { const o = selectedOverlay(); if (o) o.blendMode = e.target.value; };
    $("ovRotation").oninput = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.rotation = parseInt(e.target.value, 10);
      $("valOvRot").textContent = `${o.rotation}°`;
    };
    $("ovRotX").oninput = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.rotX = parseInt(e.target.value, 10);
      $("valRotX").textContent = `${o.rotX}°`;
    };
    $("ovRotY").oninput = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.rotY = parseInt(e.target.value, 10);
      $("valRotY").textContent = `${o.rotY}°`;
    };
    $("ovRotZ").oninput = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.rotZ = parseInt(e.target.value, 10);
      $("valRotZ").textContent = `${o.rotZ}°`;
    };
    $("ovPersp").oninput = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.perspective = e.target.value / 100;
      $("valPersp").textContent = `${o.perspective.toFixed(1)}×`;
    };
    $("ovMotion").onchange = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.motion = e.target.value;
      renderOverlayList();
    };
    $("ovMotionSpeed").oninput = (e) => {
      const o = selectedOverlay(); if (!o) return;
      o.motionSpeed = e.target.value / 100;
      $("valMotionSpd").textContent = `${o.motionSpeed.toFixed(1)}×`;
    };

    document.querySelectorAll("#ovModeGroup .seg-btn").forEach((btn) => {
      btn.onclick = () => {
        const o = selectedOverlay(); if (!o) return;
        o.mode = btn.dataset.mode;
        syncOverlayInspector();
        renderOverlayList();
      };
    });

    document.querySelectorAll(".pill-btn[data-tilt]").forEach((btn) => {
      btn.onclick = () => {
        const o = selectedOverlay(); if (!o) return;
        const k = btn.dataset.tilt;
        if (k === "table") { o.rotX = 56; o.rotY = 0; o.rotZ = 0; o.perspective = 1.6; }
        else if (k === "wall_l") { o.rotX = 0; o.rotY = 44; o.rotZ = 0; o.perspective = 1.4; }
        else if (k === "wall_r") { o.rotX = 0; o.rotY = -44; o.rotZ = 0; o.perspective = 1.4; }
        else { o.rotX = 0; o.rotY = 0; o.rotZ = 0; o.perspective = 1.2; }
        syncOverlayInspector();
      };
    });

    $("btnResetOverlay").onclick = () => {
      const o = selectedOverlay(); if (!o) return;
      Object.assign(o, {
        opacity: 0.85, width: 0.20, x: 0.84, y: 0.84, rotation: 0,
        rotX: 0, rotY: 0, rotZ: 0, perspective: 1.2, mode: "2d", motion: "static",
        quad: [0.70, 0.76, 0.94, 0.76, 0.94, 0.92, 0.70, 0.92],
      });
      syncOverlayInspector();
      renderOverlayList();
    };

    // Upscale controls
    document.querySelectorAll("#scaleChips input").forEach((el) => el.addEventListener("change", updateSummary));
    $("rngSharpen").oninput = (e) => { $("valSharpen").textContent = (e.target.value / 100).toFixed(2); };
    $("rngCrf").oninput = (e) => { $("valCrf").textContent = e.target.value; };
    $("selPreset").onchange = (e) => {
      const p = e.target.value;
      if (p === "fast") { $("rngCrf").value = 20; $("valCrf").textContent = "20"; $("selEncPreset").value = "veryfast"; }
      else if (p === "balanced") { $("rngCrf").value = 18; $("valCrf").textContent = "18"; $("selEncPreset").value = "medium"; }
      else { $("rngCrf").value = 16; $("valCrf").textContent = "16"; $("selEncPreset").value = "slow"; }
    };

    // View mode & Preview
    document.querySelectorAll("#viewModeGroup .seg-btn").forEach((btn) => {
      btn.onclick = () => {
        setViewMode(btn.dataset.view);
        if (btn.dataset.view === "compare" && activeVideo()) renderPreviewFrame();
      };
    });
    document.querySelectorAll("#dualSrcGroup .seg-btn").forEach((btn) => {
      btn.onclick = () => {
        const v = activeVideo(); if (!v) return;
        const src = btn.dataset.dualsrc;
        if (src === "exact") {
          if (state.dualExactUrl) {
            state.dualSource = "exact";
            dualFxEl.src = state.dualExactUrl;
            dualFxEl.load();
            syncDualSourceUI();
          } else {
            renderDualExactClip();
          }
        } else {
          state.dualSource = "live";
          dualFxEl.src = v.url;
          dualFxEl.load();
          syncDualSourceUI();
        }
      };
    });
    $("btnRenderDualClip").onclick = renderDualExactClip;
    $("btnRenderPreview").onclick = renderPreviewFrame;

    // Zoom
    document.querySelectorAll("#zoomGroup button").forEach((btn) => {
      btn.onclick = () => {
        document.querySelectorAll("#zoomGroup button").forEach((b) => b.classList.remove("active"));
        btn.classList.add("active");
        state.zoom = parseInt(btn.dataset.zoom, 10);
        $("compareInner").style.transform = `scale(${state.zoom})`;
      };
    });

    // Split curtain slider
    let splitting = false;
    $("splitLine").onmousedown = (e) => { splitting = true; e.preventDefault(); };
    window.addEventListener("mousemove", (e) => {
      if (!splitting) return;
      const r = $("compareInner").getBoundingClientRect();
      const pct = Math.max(2, Math.min(98, ((e.clientX - r.left) / Math.max(1, r.width)) * 100));
      state.splitPct = pct;
      $("beforeClip").style.width = pct + "%";
      $("splitLine").style.left = pct + "%";
    });
    window.addEventListener("mouseup", () => { splitting = false; });

    // Transport controls (works seamlessly in both Live Edit and Side-by-Side Dual Play!)
    $("btnPlayPause").onclick = () => {
      const v = activeVideo(); if (!v) return;
      if (state.viewMode === "compare") setViewMode("live");
      if (state.viewMode === "dual") {
        if (dualOrigEl.paused) {
          dualFxEl.currentTime = dualOrigEl.currentTime;
          dualOrigEl.play();
          dualFxEl.play();
          $("btnPlayPause").innerHTML = SVG_PAUSE;
        } else {
          dualOrigEl.pause();
          dualFxEl.pause();
          $("btnPlayPause").innerHTML = SVG_PLAY;
        }
      } else {
        if (videoEl.paused) { videoEl.play(); $("btnPlayPause").innerHTML = SVG_PAUSE; }
        else { videoEl.pause(); $("btnPlayPause").innerHTML = SVG_PLAY; }
      }
    };
    const seekFrame = (f) => {
      const v = activeVideo(); if (!v) return;
      videoEl.pause();
      dualOrigEl.pause();
      dualFxEl.pause();
      $("btnPlayPause").innerHTML = SVG_PLAY;
      state.currentFrame = Math.max(0, Math.min(v.frames - 1, f));
      const t = state.currentFrame / Math.max(1, v.fps);
      videoEl.currentTime = t;
      dualOrigEl.currentTime = t;
      dualFxEl.currentTime = t;
      $("timelineScrubber").value = state.currentFrame;
      updateTimecode();
    };
    $("btnPrevFrame").onclick = () => seekFrame(state.currentFrame - 1);
    $("btnNextFrame").onclick = () => seekFrame(state.currentFrame + 1);
    $("timelineScrubber").oninput = (e) => seekFrame(parseInt(e.target.value, 10));

    // Timestamp controls
    $("chkTsEnabled").onchange = (e) => { state.timestamp.enabled = e.target.checked; updateSummary(); };
    $("tsDate").onchange = (e) => { state.timestamp.dateStr = e.target.value; };
    $("tsTime").onchange = (e) => { state.timestamp.timeStr = e.target.value; };
    $("tsFormat").onchange = (e) => { state.timestamp.format = e.target.value; };
    $("tsPrefix").oninput = (e) => { state.timestamp.prefixLabel = e.target.value; };
    $("tsPosX").oninput = (e) => {
      state.timestamp.x = parseInt(e.target.value, 10) / 100;
      $("valTsX").textContent = `${e.target.value}%`;
    };
    $("tsPosY").oninput = (e) => {
      state.timestamp.y = parseInt(e.target.value, 10) / 100;
      $("valTsY").textContent = `${e.target.value}%`;
    };
    $("tsScale").oninput = (e) => {
      state.timestamp.scale = parseInt(e.target.value, 10) / 100;
      $("valTsScale").textContent = `${state.timestamp.scale.toFixed(2)}×`;
    };
    $("tsOpacity").oninput = (e) => {
      state.timestamp.opacity = parseInt(e.target.value, 10) / 100;
      $("valTsOpacity").textContent = `${e.target.value}%`;
    };
    $("tsColor").oninput = (e) => { state.timestamp.colorHex = e.target.value; };
    $("chkTsRecDot").onchange = (e) => { state.timestamp.showRecDot = e.target.checked; };
    $("chkTsBgBox").onchange = (e) => { state.timestamp.bgBox = e.target.checked; };
    $("btnTsNow").onclick = () => {
      const now = new Date();
      const pad2 = (n) => String(n).padStart(2, "0");
      state.timestamp.dateStr = `${now.getFullYear()}-${pad2(now.getMonth() + 1)}-${pad2(now.getDate())}`;
      state.timestamp.timeStr = `${pad2(now.getHours())}:${pad2(now.getMinutes())}:${pad2(now.getSeconds())}`;
      syncTsInspector();
      toast("Set timestamp to current date & time");
    };
    document.querySelectorAll(".pill-btn[data-ts-pos]").forEach((btn) => {
      btn.onclick = () => {
        const p = btn.dataset.tsPos;
        const ts = state.timestamp;
        // Estimate box normalized width/height for accurate right/bottom snapping on both 9:16 and 16:9!
        const estW = ts.lastBox && canvas.width > 0 ? ts.lastBox.w / canvas.width : 0.36;
        const estH = ts.lastBox && canvas.height > 0 ? ts.lastBox.h / canvas.height : 0.06;
        if (p === "tl") { ts.x = 0.03; ts.y = 0.04; }
        else if (p === "tr") { ts.x = Math.max(0.03, 0.97 - estW); ts.y = 0.04; }
        else if (p === "bl") { ts.x = 0.03; ts.y = Math.max(0.04, 0.96 - estH); }
        else if (p === "br") { ts.x = Math.max(0.03, 0.97 - estW); ts.y = Math.max(0.04, 0.96 - estH); }
        syncTsInspector();
      };
    });

    // Phone POV Realism controls
    $("chkRealEnabled").onchange = (e) => { state.realism.enabled = e.target.checked; updateSummary(); };
    $("realShake").oninput = (e) => { state.realism.shake = parseInt(e.target.value, 10) / 100; $("valRealShake").textContent = `${e.target.value}%`; };
    $("realFreq").oninput = (e) => { state.realism.shakeFreq = parseInt(e.target.value, 10) / 100; $("valRealFreq").textContent = `${state.realism.shakeFreq.toFixed(2)}×`; };
    $("realGrain").oninput = (e) => { state.realism.grain = parseInt(e.target.value, 10) / 100; $("valRealGrain").textContent = `${e.target.value}%`; };
    $("realVig").oninput = (e) => { state.realism.vignette = parseInt(e.target.value, 10) / 100; $("valRealVig").textContent = `${e.target.value}%`; };
    $("realCa").oninput = (e) => { state.realism.chromaAb = parseInt(e.target.value, 10) / 100; $("valRealCa").textContent = `${e.target.value}%`; };
    $("realAe").oninput = (e) => { state.realism.exposureBreath = parseInt(e.target.value, 10) / 100; $("valRealAe").textContent = `${e.target.value}%`; };
    $("realWarm").oninput = (e) => { state.realism.warmth = parseInt(e.target.value, 10) / 100; $("valRealWarm").textContent = `${e.target.value}`; };
    $("btnRealReset").onclick = () => {
      Object.assign(state.realism, { shake: 0.35, shakeFreq: 1.0, grain: 0.22, vignette: 0.25, chromaAb: 0.15, exposureBreath: 0.15, warmth: 0.0 });
      syncRealismInspector();
    };

    // Auto Border & Black-Bar Remover controls
    $("chkBorderCrop").onchange = (e) => {
      state.borderCrop.enabled = e.target.checked;
      $("borderCropFields").style.display = e.target.checked ? "" : "none";
      updateSummary();
    };
    $("chkAutoTrimBars").onchange = (e) => { state.borderCrop.autoTrimBars = e.target.checked; };
    $("selTargetAspect").onchange = (e) => { state.borderCrop.targetAspect = e.target.value; updateSummary(); };
    $("rngBorderZoom").oninput = (e) => {
      state.borderCrop.extraZoomPct = parseInt(e.target.value, 10);
      $("valBorderZoom").textContent = `${e.target.value}%`;
    };
    $("chkFlipH").onchange = (e) => { state.borderCrop.flipHorizontal = e.target.checked; updateSummary(); };
    $("chkCleanMeta").onchange = (e) => { state.borderCrop.cleanMetadata = e.target.checked; };

    // Pro Color Grading controls
    $("chkCgEnabled").onchange = (e) => { state.colorGrade.enabled = e.target.checked; updateSummary(); };
    $("cgBright").oninput = (e) => { state.colorGrade.brightness = parseInt(e.target.value, 10) / 100; $("valCgBright").textContent = e.target.value; };
    $("cgContrast").oninput = (e) => { state.colorGrade.contrast = parseInt(e.target.value, 10) / 100; $("valCgContrast").textContent = `${state.colorGrade.contrast.toFixed(2)}×`; };
    $("cgSat").oninput = (e) => { state.colorGrade.saturation = parseInt(e.target.value, 10) / 100; $("valCgSat").textContent = `${state.colorGrade.saturation.toFixed(2)}×`; };
    $("cgShadows").oninput = (e) => { state.colorGrade.shadows = parseInt(e.target.value, 10) / 100; $("valCgShadows").textContent = e.target.value; };
    $("btnCgReset").onclick = () => {
      Object.assign(state.colorGrade, { enabled: false, preset: "natural", brightness: 0, contrast: 1, saturation: 1, shadows: 0 });
      buildColorTemplates(); syncColorInspector(); updateSummary();
    };

    // Studio Workflow Presets
    $("btnSavePreset").onclick = saveCurrentPreset;
    $("selWorkflowPreset").onchange = (e) => {
      if (e.target.value) applyWorkflowPreset(e.target.value);
    };

    // Keyboard shortcuts: Space = Play/Pause, R = Render Before/After Preview
    window.addEventListener("keydown", (e) => {
      if (e.target.tagName === "INPUT" || e.target.tagName === "SELECT" || e.target.tagName === "TEXTAREA") return;
      if (e.code === "Space" && activeVideo()) {
        e.preventDefault();
        $("btnPlayPause").click();
      } else if ((e.key === "r" || e.key === "R") && !e.ctrlKey && activeVideo()) {
        e.preventDefault();
        renderPreviewFrame();
      }
    });

    // Batch actions & logs
    $("btnStart").onclick = startBatch;
    $("btnCancel").onclick = () => fetch("/api/jobs/cancel", { method: "POST" });
    $("btnToggleLogs").onclick = () => {
      const d = $("logDrawer");
      d.style.display = d.style.display === "none" ? "flex" : "none";
    };
    $("btnCloseLogs").onclick = () => { $("logDrawer").style.display = "none"; };
  }

  init();
})();
