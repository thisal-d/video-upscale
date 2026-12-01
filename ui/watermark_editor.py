"""Interactive Watermark Range Selector & Single-Frame Preview Dialog.

Supports:
- Dragging inside the box to move its position (X, Y)
- Dragging any of the 8 corner/edge handles to resize (Width, Height)
- Dragging outside the box to draw a new watermark area
- Direct numeric Position (X, Y) and Size (Width, Height) spinboxes + keyboard nudging
- Live side-by-side Original vs. Watermark-Removed single-frame preview + Zoom ROI mode
"""

from __future__ import annotations

import base64
import time
import tkinter as tk
from pathlib import Path
from tkinter import filedialog, messagebox, ttk
from typing import Callable

import cv2
import numpy as np

from watermark_runner import (
    METHODS_BY_KIND,
    build_gemini_static_mask_for_video,
    compute_roi,
    format_roi_normalized,
    parse_roi_text,
    preview_watermark_frame,
    read_video_frame,
    read_video_info,
)

KIND_LABELS = {
    "dola": "Dola AI",
    "gemini": "Gemini Sparkle",
    "custom": "Custom Region",
}
LABEL_TO_KIND = {v: k for k, v in KIND_LABELS.items()}

HANDLE_CURSORS = {
    "nw": "size_nw_se",
    "se": "size_nw_se",
    "ne": "size_ne_sw",
    "sw": "size_ne_sw",
    "n": "size_ns",
    "s": "size_ns",
    "w": "size_we",
    "e": "size_we",
    "move": "fleur",
    "draw": "crosshair",
}


def _bgr_to_photoimage(bgr: np.ndarray) -> tk.PhotoImage:
    ok, buf = cv2.imencode(".png", bgr)
    if not ok:
        raise RuntimeError("Failed to encode preview frame")
    b64 = base64.b64encode(buf.tobytes()).decode("ascii")
    return tk.PhotoImage(data=b64)


def _format_timecode(frame_idx: int, fps: float) -> str:
    sec = frame_idx / max(fps, 1e-3)
    mins = int(sec // 60)
    rem = sec - mins * 60
    return f"{mins:02d}:{rem:05.2f}"


class WatermarkEditorDialog(tk.Toplevel):
    """Side-by-side Original vs. Watermark-Removed single-frame preview with interactive move & resize."""

    def __init__(
        self,
        parent: tk.Misc,
        video_path: str,
        initial_kind: str = "custom",
        initial_method: str = "inpaint",
        initial_roi_text: str = "",
        on_apply: Callable[[str, str, str], None] | None = None,
    ) -> None:
        super().__init__(parent)
        self.title("Watermark Range Selector & Single-Frame Preview")
        self.geometry("1180x740")
        self.minsize(940, 620)
        self.transient(parent)
        self.grab_set()

        self.video_path = video_path
        self.on_apply = on_apply

        # Video state
        self.vid_width = 1
        self.vid_height = 1
        self.vid_fps = 30.0
        self.total_frames = 1
        self.current_frame_idx = 0
        self.orig_frame: np.ndarray | None = None
        self.preview_frame: np.ndarray | None = None

        # Cached Gemini static mask: ((video_path, roi_tuple), mask)
        self._gemini_mask_cache: tuple[tuple[str, tuple[int, int, int, int]], np.ndarray | None] | None = None

        # Canvas display mapping for left (original) canvas
        self._disp_scale = 1.0
        self._disp_ox = 0
        self._disp_oy = 0
        self._disp_w = 1
        self._disp_h = 1
        self._orig_photo: tk.PhotoImage | None = None
        self._prev_photo: tk.PhotoImage | None = None

        # Interactive drag state (draw | move | nw|n|ne|e|se|s|sw|w)
        self._drag_mode: str | None = None
        self._drag_start_px: tuple[int, int] | None = None
        self._drag_orig_roi: tuple[int, int, int, int] | None = None
        self._resize_after_id: str | None = None
        self._updating_vars = False

        # Tk variables
        kind = initial_kind if initial_kind in KIND_LABELS else "custom"
        self.kind_label_var = tk.StringVar(value=KIND_LABELS[kind])
        valid_methods = METHODS_BY_KIND[kind]
        method = initial_method if initial_method in valid_methods else valid_methods[0]
        self.method_var = tk.StringVar(value=method)
        self.zoom_roi_var = tk.BooleanVar(value=False)
        self.save_norm_var = tk.BooleanVar(value=True)

        # Position (X, Y) and Size (W, H) in video pixels
        self.pos_x_var = tk.IntVar(value=0)
        self.pos_y_var = tk.IntVar(value=0)
        self.size_w_var = tk.IntVar(value=64)
        self.size_h_var = tk.IntVar(value=32)
        self.frame_var = tk.IntVar(value=0)

        self.video_info_var = tk.StringVar(value="")
        self.frame_info_var = tk.StringVar(value="Frame 0 / 0 (00:00.00)")
        self.roi_info_var = tk.StringVar(value="")
        self.preview_status_var = tk.StringVar(
            value="Drag inside box to move, drag corners/edges to resize, or drag outside to draw a new area."
        )

        self._build_ui()
        self._load_video(video_path, initial_roi_text=initial_roi_text)
        self.bind("<Escape>", lambda _e: self.destroy())
        self.bind("<Left>", lambda _e: self._nudge_roi(-1, 0))
        self.bind("<Right>", lambda _e: self._nudge_roi(1, 0))
        self.bind("<Up>", lambda _e: self._nudge_roi(0, -1))
        self.bind("<Down>", lambda _e: self._nudge_roi(0, 1))
        self.bind("<Shift-Left>", lambda _e: self._nudge_roi(-10, 0))
        self.bind("<Shift-Right>", lambda _e: self._nudge_roi(10, 0))
        self.bind("<Shift-Up>", lambda _e: self._nudge_roi(0, -10))
        self.bind("<Shift-Down>", lambda _e: self._nudge_roi(0, 10))

    @property
    def current_kind(self) -> str:
        return LABEL_TO_KIND.get(self.kind_label_var.get(), "custom")

    def _clamp_xywh(self, x: int, y: int, w: int, h: int) -> tuple[int, int, int, int]:
        min_sz = 4
        w = max(min_sz, min(int(w), self.vid_width))
        h = max(min_sz, min(int(h), self.vid_height))
        x = max(0, min(int(x), self.vid_width - w))
        y = max(0, min(int(y), self.vid_height - h))
        return x, y, x + w, y + h

    def _current_roi(self) -> tuple[int, int, int, int]:
        return self._clamp_xywh(
            self.pos_x_var.get(),
            self.pos_y_var.get(),
            self.size_w_var.get(),
            self.size_h_var.get(),
        )

    def _set_roi_vars(self, roi: tuple[int, int, int, int]) -> None:
        self._updating_vars = True
        try:
            x1, y1, x2, y2 = roi
            x1, y1, x2, y2 = self._clamp_xywh(x1, y1, max(4, x2 - x1), max(4, y2 - y1))
            self.pos_x_var.set(x1)
            self.pos_y_var.set(y1)
            self.size_w_var.set(x2 - x1)
            self.size_h_var.set(y2 - y1)
        finally:
            self._updating_vars = False
        self._update_roi_info_label()

    def _build_ui(self) -> None:
        # ---- Top Toolbar ----
        top = ttk.Frame(self, padding=(10, 8, 10, 4))
        top.pack(fill="x")

        ttk.Label(top, text="Target:").pack(side="left")
        self.kind_cb = ttk.Combobox(
            top,
            textvariable=self.kind_label_var,
            values=list(KIND_LABELS.values()),
            state="readonly",
            width=15,
        )
        self.kind_cb.pack(side="left", padx=(4, 12))
        self.kind_cb.bind("<<ComboboxSelected>>", self._on_kind_changed)

        ttk.Label(top, text="Method:").pack(side="left")
        self.method_cb = ttk.Combobox(
            top,
            textvariable=self.method_var,
            values=list(METHODS_BY_KIND[self.current_kind]),
            state="readonly",
            width=14,
        )
        self.method_cb.pack(side="left", padx=(4, 12))
        self.method_cb.bind("<<ComboboxSelected>>", lambda _e: self._refresh_preview())

        ttk.Checkbutton(
            top,
            text="Zoom ROI (Close-Up Comparison)",
            variable=self.zoom_roi_var,
            command=self._render_canvases,
        ).pack(side="left", padx=(4, 12))

        ttk.Button(top, text="Change Video...", command=self._choose_video).pack(side="right")
        ttk.Label(top, textvariable=self.video_info_var, foreground="#444444").pack(side="right", padx=(0, 10))

        # ---- Side-by-Side Frame Canvases ----
        views = ttk.Frame(self, padding=(10, 4, 10, 4))
        views.pack(fill="both", expand=True)
        views.columnconfigure(0, weight=1, uniform="pane")
        views.columnconfigure(1, weight=1, uniform="pane")
        views.rowconfigure(0, weight=1)

        left_lf = ttk.LabelFrame(
            views,
            text="Original Video Frame (Drag Inside to Move • Drag Handles to Resize • Drag Outside to Draw)",
            padding=4,
        )
        left_lf.grid(row=0, column=0, sticky="nsew", padx=(0, 5))
        self.orig_canvas = tk.Canvas(left_lf, bg="#181818", highlightthickness=0, cursor="crosshair")
        self.orig_canvas.pack(fill="both", expand=True)

        right_lf = ttk.LabelFrame(
            views, text="Watermark-Removed Preview (Single-Frame Example)", padding=4
        )
        right_lf.grid(row=0, column=1, sticky="nsew", padx=(5, 0))
        self.prev_canvas = tk.Canvas(right_lf, bg="#181818", highlightthickness=0)
        self.prev_canvas.pack(fill="both", expand=True)

        # Mouse events for interactive move / resize / draw on original frame
        self.orig_canvas.bind("<Motion>", self._on_canvas_motion)
        self.orig_canvas.bind("<ButtonPress-1>", self._on_canvas_down)
        self.orig_canvas.bind("<B1-Motion>", self._on_canvas_drag)
        self.orig_canvas.bind("<ButtonRelease-1>", self._on_canvas_up)
        self.orig_canvas.bind("<Configure>", self._on_canvas_resize)
        self.prev_canvas.bind("<Configure>", self._on_canvas_resize)

        # ---- Frame Scrubber Bar ----
        scrub = ttk.Frame(self, padding=(10, 4, 10, 4))
        scrub.pack(fill="x")

        ttk.Label(scrub, text="Example Frame:").pack(side="left")
        ttk.Button(scrub, text="<< -30", width=7, command=lambda: self._step_frame(-30)).pack(side="left", padx=(6, 2))
        ttk.Button(scrub, text="< -1", width=5, command=lambda: self._step_frame(-1)).pack(side="left", padx=2)
        self.frame_scale = ttk.Scale(
            scrub, from_=0, to=1, variable=self.frame_var, command=self._on_slider_move
        )
        self.frame_scale.pack(side="left", fill="x", expand=True, padx=8)
        self.frame_scale.bind("<ButtonRelease-1>", lambda _e: self._load_frame(int(round(self.frame_var.get()))))
        ttk.Button(scrub, text="+1 >", width=5, command=lambda: self._step_frame(1)).pack(side="left", padx=2)
        ttk.Button(scrub, text="+30 >>", width=7, command=lambda: self._step_frame(30)).pack(side="left", padx=(2, 8))
        ttk.Label(scrub, textvariable=self.frame_info_var, width=26, anchor="e").pack(side="right")

        # ---- Position & Size Fine-Tuning Bar ----
        fine = ttk.LabelFrame(self, text="Watermark Area Position & Size (Pixels)", padding=(8, 6))
        fine.pack(fill="x", padx=10, pady=(2, 4))

        row1 = ttk.Frame(fine)
        row1.pack(fill="x")

        self._spinboxes: list[ttk.Spinbox] = []
        for lbl, var, min_v in (
            ("X (Left):", self.pos_x_var, 0),
            ("Y (Top):", self.pos_y_var, 0),
            ("Width:", self.size_w_var, 4),
            ("Height:", self.size_h_var, 4),
        ):
            ttk.Label(row1, text=lbl).pack(side="left", padx=(0, 3))
            sb = ttk.Spinbox(row1, from_=min_v, to=9999, textvariable=var, width=6, command=self._on_spin_changed)
            sb.pack(side="left", padx=(0, 10))
            sb.bind("<Return>", lambda _e: self._on_spin_changed())
            sb.bind("<FocusOut>", lambda _e: self._on_spin_changed())
            self._spinboxes.append(sb)

        ttk.Button(row1, text="Refresh Preview", command=self._refresh_preview).pack(side="left", padx=(4, 6))
        ttk.Button(row1, text="Reset Default", command=self._reset_default_roi).pack(side="left")
        ttk.Label(row1, textvariable=self.roi_info_var, foreground="#333333").pack(side="right")

        # ---- Bottom Action Bar ----
        bot = ttk.Frame(self, padding=(10, 4, 10, 10))
        bot.pack(fill="x")

        ttk.Label(bot, textvariable=self.preview_status_var, foreground="#444444").pack(side="left")
        ttk.Button(bot, text="Cancel", command=self.destroy).pack(side="right", padx=(6, 0))
        ttk.Button(
            bot, text="Apply Range & Close", style="Accent.TButton", command=self._apply_and_close
        ).pack(side="right", padx=(8, 0))
        ttk.Checkbutton(
            bot, text="Save as normalized ratios (0–1, scales across resolutions)", variable=self.save_norm_var
        ).pack(side="right", padx=(8, 0))

    # ---- Video & Frame Loading ----
    def _choose_video(self) -> None:
        path = filedialog.askopenfilename(
            parent=self,
            title="Select Video for Watermark Range Preview",
            filetypes=[("Video files", "*.mp4 *.mkv *.mov *.avi *.webm"), ("All files", "*.*")],
        )
        if path:
            self._load_video(path)

    def _load_video(self, path: str, initial_roi_text: str | None = None) -> None:
        try:
            info = read_video_info(path)
        except Exception as exc:
            messagebox.showerror("Video Error", str(exc), parent=self)
            return

        self.video_path = path
        self.vid_width = info["width"]
        self.vid_height = info["height"]
        self.vid_fps = info["fps"]
        self.total_frames = max(1, info["total_frames"])
        self._gemini_mask_cache = None

        self.video_info_var.set(
            f"{Path(path).name}  ({self.vid_width}×{self.vid_height}, {self.vid_fps:.2f} fps, {self.total_frames} frames)"
        )
        self.frame_scale.configure(from_=0, to=max(0, self.total_frames - 1))

        # Update spinbox bounds (X, Y, W, H)
        self._spinboxes[0].configure(to=max(0, self.vid_width - 4))
        self._spinboxes[1].configure(to=max(0, self.vid_height - 4))
        self._spinboxes[2].configure(to=self.vid_width)
        self._spinboxes[3].configure(to=self.vid_height)

        # Pick initial ROI
        roi_override = None
        if initial_roi_text:
            try:
                roi_override = parse_roi_text(initial_roi_text)
            except ValueError:
                roi_override = None
        roi = compute_roi(self.vid_width, self.vid_height, self.current_kind, roi_override)
        self._set_roi_vars(roi)

        start_idx = min(self.total_frames - 1, max(0, self.total_frames // 10))
        self._load_frame(start_idx)

    def _load_frame(self, idx: int) -> None:
        idx = max(0, min(int(idx), self.total_frames - 1))
        self.current_frame_idx = idx
        self.frame_var.set(idx)
        tc = _format_timecode(idx, self.vid_fps)
        self.frame_info_var.set(f"Frame {idx} / {self.total_frames - 1} ({tc})")
        try:
            self.orig_frame = read_video_frame(self.video_path, idx)
        except Exception as exc:
            self.preview_status_var.set(f"Error reading frame {idx}: {exc}")
            return
        self._refresh_preview()

    def _step_frame(self, delta: int) -> None:
        self._load_frame(self.current_frame_idx + delta)

    def _on_slider_move(self, val: str) -> None:
        idx = int(round(float(val)))
        tc = _format_timecode(idx, self.vid_fps)
        self.frame_info_var.set(f"Frame {idx} / {self.total_frames - 1} ({tc})")

    # ---- Target / Method / ROI Events ----
    def _on_kind_changed(self, _event=None) -> None:
        kind = self.current_kind
        methods = METHODS_BY_KIND[kind]
        self.method_cb.configure(values=list(methods))
        if self.method_var.get() not in methods:
            self.method_var.set(methods[0])
        self._reset_default_roi()

    def _reset_default_roi(self) -> None:
        roi = compute_roi(self.vid_width, self.vid_height, self.current_kind, None)
        self._set_roi_vars(roi)
        self._refresh_preview()

    def _on_spin_changed(self) -> None:
        if self._updating_vars:
            return
        try:
            roi = self._current_roi()
        except Exception:
            return
        self._set_roi_vars(roi)
        self._refresh_preview()

    def _nudge_roi(self, dx: int, dy: int) -> None:
        if isinstance(self.focus_get(), (ttk.Spinbox, ttk.Entry, tk.Entry)):
            return
        x1, y1, x2, y2 = self._current_roi()
        w, h = x2 - x1, y2 - y1
        nx1, ny1, nx2, ny2 = self._clamp_xywh(x1 + dx, y1 + dy, w, h)
        self._set_roi_vars((nx1, ny1, nx2, ny2))
        self._refresh_preview()

    def _update_roi_info_label(self) -> None:
        x1, y1, x2, y2 = self._current_roi()
        norm = format_roi_normalized(x1, y1, x2, y2, self.vid_width, self.vid_height)
        self.roi_info_var.set(f"Box: ({x1},{y1})→({x2},{y2})  |  Normalized: {norm}")

    # ---- Preview Computation ----
    def _get_gemini_mask(self, roi: tuple[int, int, int, int]) -> np.ndarray | None:
        key = (self.video_path, roi)
        if self._gemini_mask_cache and self._gemini_mask_cache[0] == key:
            return self._gemini_mask_cache[1]
        mask = build_gemini_static_mask_for_video(self.video_path, roi_override=roi, sample_count=8)
        self._gemini_mask_cache = (key, mask)
        return mask

    def _refresh_preview(self) -> None:
        if self.orig_frame is None:
            return
        roi = self._current_roi()
        kind = self.current_kind
        method = self.method_var.get()
        t0 = time.perf_counter()
        try:
            static_mask = self._get_gemini_mask(roi) if kind == "gemini" else None
            cleaned, used_roi = preview_watermark_frame(
                self.orig_frame,
                kind=kind,
                method=method,
                roi_override=roi,
                static_mask=static_mask,
            )
            self.preview_frame = cleaned
            ms = (time.perf_counter() - t0) * 1000.0
            x1, y1, x2, y2 = used_roi
            self.preview_status_var.set(
                f"Preview updated ({ms:.0f} ms) — {KIND_LABELS[kind]} / {method}  |  Pos: ({x1},{y1})  Size: {x2 - x1}×{y2 - y1} px"
            )
        except Exception as exc:
            self.preview_frame = self.orig_frame.copy()
            self.preview_status_var.set(f"Preview error: {exc}")

        self._render_canvases()

    # ---- Canvas Rendering ----
    def _on_canvas_resize(self, _event=None) -> None:
        if self._resize_after_id is not None:
            self.after_cancel(self._resize_after_id)
        self._resize_after_id = self.after(60, self._render_canvases)

    def _fit_image(self, bgr: np.ndarray, cw: int, ch: int) -> tuple[np.ndarray, float, int, int]:
        ih, iw = bgr.shape[:2]
        cw = max(64, cw)
        ch = max(64, ch)
        scale = min(cw / iw, ch / ih)
        nw = max(1, int(round(iw * scale)))
        nh = max(1, int(round(ih * scale)))
        interp = cv2.INTER_AREA if scale < 1.0 else cv2.INTER_LINEAR
        resized = cv2.resize(bgr, (nw, nh), interpolation=interp)
        ox = (cw - nw) // 2
        oy = (ch - nh) // 2
        return resized, scale, ox, oy

    def _render_canvases(self) -> None:
        self._resize_after_id = None
        if self.orig_frame is None:
            return

        cw_l = self.orig_canvas.winfo_width()
        ch_l = self.orig_canvas.winfo_height()
        cw_r = self.prev_canvas.winfo_width()
        ch_r = self.prev_canvas.winfo_height()
        if cw_l < 20 or ch_l < 20:
            return

        x1, y1, x2, y2 = self._current_roi()
        prev_src = self.preview_frame if self.preview_frame is not None else self.orig_frame

        if self.zoom_roi_var.get():
            pad = max(32, int(max(x2 - x1, y2 - y1) * 0.45))
            cy1 = max(0, y1 - pad)
            cy2 = min(self.vid_height, y2 + pad)
            cx1 = max(0, x1 - pad)
            cx2 = min(self.vid_width, x2 + pad)

            orig_crop = self.orig_frame[cy1:cy2, cx1:cx2]
            prev_crop = prev_src[cy1:cy2, cx1:cx2]

            orig_disp, scale_l, ox_l, oy_l = self._fit_image(orig_crop, cw_l, ch_l)
            prev_disp, _, ox_r, oy_r = self._fit_image(prev_crop, cw_r, ch_r)

            self._orig_photo = _bgr_to_photoimage(orig_disp)
            self._prev_photo = _bgr_to_photoimage(prev_disp)

            self.orig_canvas.delete("all")
            self.orig_canvas.create_image(ox_l, oy_l, anchor="nw", image=self._orig_photo)
            rx1 = ox_l + (x1 - cx1) * scale_l
            ry1 = oy_l + (y1 - cy1) * scale_l
            rx2 = ox_l + (x2 - cx1) * scale_l
            ry2 = oy_l + (y2 - cy1) * scale_l
            self.orig_canvas.create_rectangle(rx1, ry1, rx2, ry2, outline="#000000", width=3, dash=(6, 4))
            self.orig_canvas.create_rectangle(rx1, ry1, rx2, ry2, outline="#00FF88", width=1, dash=(6, 4))

            self.prev_canvas.delete("all")
            self.prev_canvas.create_image(ox_r, oy_r, anchor="nw", image=self._prev_photo)
            self.orig_canvas.configure(cursor="arrow")
            return

        orig_disp, scale_l, ox_l, oy_l = self._fit_image(self.orig_frame, cw_l, ch_l)
        prev_disp, _, ox_r, oy_r = self._fit_image(prev_src, cw_r, ch_r)

        self._disp_scale = scale_l
        self._disp_ox = ox_l
        self._disp_oy = oy_l
        self._disp_w = orig_disp.shape[1]
        self._disp_h = orig_disp.shape[0]

        self._orig_photo = _bgr_to_photoimage(orig_disp)
        self._prev_photo = _bgr_to_photoimage(prev_disp)

        self.orig_canvas.delete("all")
        self.orig_canvas.create_image(ox_l, oy_l, anchor="nw", image=self._orig_photo)
        self._draw_roi_overlay(x1, y1, x2, y2)

        self.prev_canvas.delete("all")
        self.prev_canvas.create_image(ox_r, oy_r, anchor="nw", image=self._prev_photo)

    def _roi_canvas_rect(self, x1: int, y1: int, x2: int, y2: int) -> tuple[float, float, float, float]:
        return (
            self._disp_ox + x1 * self._disp_scale,
            self._disp_oy + y1 * self._disp_scale,
            self._disp_ox + x2 * self._disp_scale,
            self._disp_oy + y2 * self._disp_scale,
        )

    def _draw_roi_overlay(self, x1: int, y1: int, x2: int, y2: int) -> None:
        self.orig_canvas.delete("roi_overlay")
        cx1, cy1, cx2, cy2 = self._roi_canvas_rect(x1, y1, x2, y2)
        mx = (cx1 + cx2) / 2.0
        my = (cy1 + cy2) / 2.0

        # High-contrast double outline
        self.orig_canvas.create_rectangle(
            cx1, cy1, cx2, cy2, outline="#000000", width=4, tags="roi_overlay"
        )
        self.orig_canvas.create_rectangle(
            cx1, cy1, cx2, cy2, outline="#00FF88", width=2, tags="roi_overlay"
        )
        # 8 interactive resize handles (4 corners + 4 edge midpoints)
        r = 4
        for px, py in (
            (cx1, cy1), (mx, cy1), (cx2, cy1),
            (cx2, my), (cx2, cy2), (mx, cy2),
            (cx1, cy2), (cx1, my),
        ):
            self.orig_canvas.create_rectangle(
                px - r, py - r, px + r, py + r, fill="#00FF88", outline="#000000", width=1, tags="roi_overlay"
            )

    # ---- Interactive Hit-Testing, Move, Resize, and Draw ----
    def _hit_test(self, cx: float, cy: float) -> str:
        x1, y1, x2, y2 = self._current_roi()
        cx1, cy1, cx2, cy2 = self._roi_canvas_rect(x1, y1, x2, y2)
        mx = (cx1 + cx2) / 2.0
        my = (cy1 + cy2) / 2.0
        tol = 8.0

        # Check corners first
        for name, hx, hy in (
            ("nw", cx1, cy1), ("ne", cx2, cy1), ("sw", cx1, cy2), ("se", cx2, cy2),
        ):
            if abs(cx - hx) <= tol and abs(cy - hy) <= tol:
                return name
        # Check edge midpoints / edges
        if abs(cx - mx) <= tol and abs(cy - cy1) <= tol:
            return "n"
        if abs(cx - mx) <= tol and abs(cy - cy2) <= tol:
            return "s"
        if abs(cy - my) <= tol and abs(cx - cx1) <= tol:
            return "w"
        if abs(cy - my) <= tol and abs(cx - cx2) <= tol:
            return "e"
        if cx1 <= cx <= cx2 and abs(cy - cy1) <= tol:
            return "n"
        if cx1 <= cx <= cx2 and abs(cy - cy2) <= tol:
            return "s"
        if cy1 <= cy <= cy2 and abs(cx - cx1) <= tol:
            return "w"
        if cy1 <= cy <= cy2 and abs(cx - cx2) <= tol:
            return "e"
        # Inside box -> move position
        if cx1 < cx < cx2 and cy1 < cy < cy2:
            return "move"
        return "draw"

    def _canvas_to_video_px(self, cx: float, cy: float) -> tuple[int, int]:
        vx = int(round((cx - self._disp_ox) / max(self._disp_scale, 1e-6)))
        vy = int(round((cy - self._disp_oy) / max(self._disp_scale, 1e-6)))
        vx = max(0, min(vx, self.vid_width))
        vy = max(0, min(vy, self.vid_height))
        return vx, vy

    def _on_canvas_motion(self, event: tk.Event) -> None:
        if self.orig_frame is None or self.zoom_roi_var.get() or self._drag_mode is not None:
            return
        hit = self._hit_test(event.x, event.y)
        self.orig_canvas.configure(cursor=HANDLE_CURSORS.get(hit, "crosshair"))

    def _on_canvas_down(self, event: tk.Event) -> None:
        if self.orig_frame is None:
            return
        if self.zoom_roi_var.get():
            self.preview_status_var.set("Uncheck 'Zoom ROI' to drag/resize on the full frame, or use X/Y/Width/Height below.")
            return
        self._drag_mode = self._hit_test(event.x, event.y)
        self._drag_start_px = self._canvas_to_video_px(event.x, event.y)
        self._drag_orig_roi = self._current_roi()

    def _compute_drag_roi(self, ex: int, ey: int) -> tuple[int, int, int, int] | None:
        assert self._drag_start_px is not None and self._drag_orig_roi is not None
        sx, sy = self._drag_start_px
        ox1, oy1, ox2, oy2 = self._drag_orig_roi
        mode = self._drag_mode
        min_sz = 4

        if mode == "move":
            dx, dy = ex - sx, ey - sy
            return self._clamp_xywh(ox1 + dx, oy1 + dy, ox2 - ox1, oy2 - oy1)

        if mode == "draw":
            x1, x2 = min(sx, ex), max(sx, ex)
            y1, y2 = min(sy, ey), max(sy, ey)
            if x2 - x1 < min_sz or y2 - y1 < min_sz:
                return None
            return self._clamp_xywh(x1, y1, x2 - x1, y2 - y1)

        # Resize by edge/corner handle
        nx1, ny1, nx2, ny2 = ox1, oy1, ox2, oy2
        if mode and "w" in mode:
            nx1 = max(0, min(ex, ox2 - min_sz))
        if mode and "e" in mode:
            nx2 = min(self.vid_width, max(ex, ox1 + min_sz))
        if mode and "n" in mode:
            ny1 = max(0, min(ey, oy2 - min_sz))
        if mode and "s" in mode:
            ny2 = min(self.vid_height, max(ey, oy1 + min_sz))
        return self._clamp_xywh(nx1, ny1, nx2 - nx1, ny2 - ny1)

    def _on_canvas_drag(self, event: tk.Event) -> None:
        if self._drag_mode is None or self.zoom_roi_var.get():
            return
        ex, ey = self._canvas_to_video_px(event.x, event.y)
        new_roi = self._compute_drag_roi(ex, ey)
        if new_roi is not None:
            self._set_roi_vars(new_roi)
            self._draw_roi_overlay(*new_roi)

    def _on_canvas_up(self, event: tk.Event) -> None:
        if self._drag_mode is None or self.zoom_roi_var.get():
            return
        ex, ey = self._canvas_to_video_px(event.x, event.y)
        new_roi = self._compute_drag_roi(ex, ey)
        self._drag_mode = None
        self._drag_start_px = None
        self._drag_orig_roi = None
        if new_roi is None:
            self._render_canvases()
            return
        self._set_roi_vars(new_roi)
        self._refresh_preview()

    # ---- Apply ----
    def _apply_and_close(self) -> None:
        x1, y1, x2, y2 = self._current_roi()
        if self.save_norm_var.get():
            roi_text = format_roi_normalized(x1, y1, x2, y2, self.vid_width, self.vid_height)
        else:
            roi_text = f"{x1} {y1} {x2} {y2}"
        if self.on_apply:
            self.on_apply(self.current_kind, self.method_var.get(), roi_text)
        self.destroy()
