# VideoUpscale Studio v0.3.0 — Release Notes

## Highlights
**VideoUpscale Studio v0.3.0** is a major architecture, UI, and creator-feature overhaul. The legacy Python/PyInstaller Tkinter GUI has been completely replaced with a lightweight **native C++20 Win32 + WebView2** desktop application, cutting the Windows installer size by **61%** (`145.9 MB` -> **`56.75 MB`**, 100% offline) while adding full multi-core OpenMP acceleration and a complete creator toolkit for AI video cleanup and social publishing.

---

## Included Production Artifact
- **`VideoUpscale-0.3.0-Setup.exe`** (~56.8 MB) — Standalone Windows x64 Inno Setup installer (installs **VideoUpscale Studio** native WebView2 UI, `videoupscale.exe` C++20 engine, trimmed FFmpeg & OpenCV runtime DLLs, and preset configs; 100% offline, zero Python required).

---

## What's New in v0.3.0

### 1. Native WebView2 Studio UI & 61% Smaller Build Size
- Replaced Python/PyInstaller/Tkinter with a tiny native **C++20 Win32 + WebView2** shell (`VideoUpscaleUI.exe`) and eliminated duplicate FFmpeg/OpenCV binaries.
- **PhotoCraft Dark Pro** neutral matte black, charcoal, and graphite theme with crisp monochrome vector SVG icons and your real app logo.
- **Zero UI Freezes:** Video probing, HTTP Range-request video playback, auto-cancelling Before/After frame rendering, and batch exports all execute on dedicated C++ background threads.
- **One-Click Studio Workflow Presets:** Save and reload your complete studio configuration (removal boxes, crop, realism, color grade, timestamp, RAM/encoder settings) from the top bar.
- **Keyboard Shortcuts:** `Space` (Play/Pause), `R` (Render Before/After Preview), `Arrow Keys` / `Ctrl+Arrow` (fine-nudge/resize removal boxes).

### 2. Kling AI (Default) + 12+ AI Watermark Removers
- Built directly into the C++ engine (`src/watermark/watermark.cpp`) with **Kling AI** enabled by default.
- One-click presets for **Kling AI, Veo / Flow, Gemini Sparkle, Dola AI, Runway, Pika, Luma, Hailuo AI, PixVerse, Vidu AI, Dreamina, Wan AI, and Custom Multi-Region**.
- **Smooth Interactive Controls:** Draggable `MOVE` title bar, 8 resize handles (4 corners + 4 edges) with hover cursors, sidebar `Pos X / Pos Y / Width / Height` sliders, and keyboard nudging.
- Methods: *Smart Inpaint*, *Bright Mask Inpaint*, *Full Box Inpaint*, and *Fast Delogo*.

### 3. Auto Border & Black-Bar Remover (FB Reels / Shorts Safe)
- Automatically detects and trims black/white/solid letterbox & pillarbox bars.
- One-click full-bleed center crop to **9:16 (FB Reels / Shorts / TikTok)**, **4:5 (Feed)**, **16:9 (Landscape)**, **1:1**, or **Trim Only**, with live dashed crop guide on the preview canvas.
- Adjustable **Edge Safety Zoom (0%–15%)**, **Horizontal Mirror Flip**, and **Strip Tool Metadata** for clean social exports.

### 4. Custom Brand Watermark (2D, 3D Surface Perspective & Motion)
- Drag-and-drop **PNG, JPG, SVG, ICO, WebP, BMP, or transparent logos** directly onto the dropzone or video viewport.
- Full **Opacity**, **Size**, **Rotation**, **Blend Mode** (*Normal / Screen / Multiply*), and **Auto / White / Black Background Removal**.
- **3D Surface Placement:** *3D Surface Tilt* presets (*Flat on Table*, *Left Wall*, *Right Wall* + Pitch/Yaw/Roll/Perspective sliders) AND interactive **3D 4-Corner Pin** mode to stick logos flat onto tables, walls, or angled surfaces.
- **Movement Modes:** *Static*, *Gentle Float*, *DVD Bounce*, *Linear Drift*, and *Corner Cycle* with live animation preview.

### 5. Live Running Date & Time Stamp (Vertical 9:16 & Horizontal 16:9)
- Set any custom/fake start date and time — the clock ticks accurately frame-by-frame as the video plays.
- **6 Ready-Made Templates:** *CCTV Security*, *Dashcam DVR*, *90s VHS Cam*, *Bodycam Pro*, *Minimal Cinema*, and *Action / Sport* (blinking REC dot, custom camera label, 4 formats, corner quick-snap, and direct drag on video).

### 6. Phone / Handheld POV Realism FX + Pro Color Grading (60fps Live Preview)
- **6 Phone POV Realism Templates:** *iPhone Handheld*, *Walking / Action*, *Low-Light Night*, *Dash / Bodycam*, *90s Handycam*, and *Subtle De-AI* (multi-octave handheld camera shake with edge-safe zoom, CMOS sensor grain, lens vignette, chromatic aberration, and auto-exposure breathing).
- **6 Pro Color Grading Looks:** *Natural*, *iPhone Vivid*, *Cinematic Teal & Orange*, *Moody Film*, *Crisp Daylight*, and *Golden Hour* + Brightness, Contrast, Saturation, and Shadows sliders.
- Both Realism FX and Color Grading preview live at **60fps** right in the video player.

### 7. Multi-Core Speed Engine & RAM Budget Controller
- Added a **RAM Budget Selector (`2 GB / 4 GB / 8 GB Turbo / 12 GB / 16 GB Max`)** in the bottom dock that scales frame queues, tile sizes, and **multi-core parallel frame batching** across all CPU cores.
- Fused single-pass OpenMP kernels for Realism + Color Grading and ROI-only timestamp blending.
- Default encoder speed set to `veryfast` + `OpenMP (All Cores)` for maximum render throughput.

---

## System Requirements
- **OS:** Windows 10 / 11 (x64) with built-in Microsoft Edge WebView2 Runtime
- **RAM:** 4 GB minimum (8 GB+ recommended for Turbo parallel batching)
- **CPU:** x86-64 (AVX2+FMA & OpenMP auto-detected)
