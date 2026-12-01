"""Built-in Dola AI, Gemini Sparkle, and Custom Region watermark removal
(self-contained, no external .py files required)."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Callable

import cv2
import numpy as np


DEFAULT_ROIS: dict[str, tuple[float, float, float, float]] = {
    "dola": (0.80, 0.935, 0.975, 0.985),
    "gemini": (0.77, 0.885, 0.96, 0.975),
    "custom": (0.75, 0.85, 0.98, 0.98),
}

METHODS_BY_KIND: dict[str, tuple[str, ...]] = {
    "dola": ("inpaint", "delogo"),
    "gemini": ("inpaint", "delogo"),
    "custom": ("inpaint", "inpaint_bright", "delogo"),
}


def _app_root() -> Path:
    if getattr(sys, "frozen", False):
        return Path(sys.executable).resolve().parent
    return Path(__file__).resolve().parent.parent


def find_ffmpeg_exe() -> str | None:
    root = _app_root()
    candidates = [
        root / "ffmpeg.exe",
        root / "bin" / "ffmpeg.exe",
        root / "third_party" / "ffmpeg" / "bin" / "ffmpeg.exe",
    ]
    for c in candidates:
        if c.is_file():
            return str(c)
    on_path = shutil.which("ffmpeg")
    if on_path:
        return on_path
    try:
        import imageio_ffmpeg
        bundled = imageio_ffmpeg.get_ffmpeg_exe()
        if bundled and os.path.isfile(bundled):
            return bundled
    except Exception:
        pass
    return None


def find_ffprobe_exe(ffmpeg_bin: str | None = None) -> str | None:
    if ffmpeg_bin:
        p = Path(ffmpeg_bin).with_name("ffprobe.exe" if os.name == "nt" else "ffprobe")
        if p.is_file():
            return str(p)
    root = _app_root()
    for c in (
        root / "ffprobe.exe",
        root / "bin" / "ffprobe.exe",
        root / "third_party" / "ffmpeg" / "bin" / "ffprobe.exe",
    ):
        if c.is_file():
            return str(c)
    return shutil.which("ffprobe")


def _probe_audio_codec(video_path: str, ffmpeg_bin: str | None = None) -> str | None:
    """Return the first audio stream codec name (e.g. 'aac', 'opus', 'pcm_s16le'), or None if no audio."""
    creationflags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    ffprobe = find_ffprobe_exe(ffmpeg_bin)
    if ffprobe:
        try:
            res = subprocess.run(
                [
                    ffprobe,
                    "-v", "error",
                    "-select_streams", "a:0",
                    "-show_entries", "stream=codec_name",
                    "-of", "default=noprint_wrappers=1:nokey=1",
                    video_path,
                ],
                capture_output=True,
                text=True,
                creationflags=creationflags,
                timeout=10,
            )
            codec = res.stdout.strip().splitlines()[0].strip().lower() if res.stdout.strip() else ""
            return codec or None
        except Exception:
            pass
    # Fallback: assume audio may exist and transcode safely to AAC if unknown
    return "unknown"


def _build_audio_args(
    audio_src: str,
    ffmpeg_bin: str,
    copy_audio: bool,
    input_index: int,
) -> list[str]:
    """Build MP4-compatible FFmpeg audio mapping & codec arguments.

    Stream-copies AAC/MP3 losslessly; transcodes non-MP4-native codecs (Opus, Vorbis, PCM, FLAC, AC3, etc.)
    to 192 kbps AAC so exported MP4 files always have playable audio on Windows & mobile players.
    """
    if not copy_audio:
        return ["-an"]
    audio_codec = _probe_audio_codec(audio_src, ffmpeg_bin)
    if audio_codec is None:
        return ["-an"]
    if audio_codec in ("aac", "mp3"):
        return ["-map", f"{input_index}:a:0?", "-c:a", "copy"]
    return ["-map", f"{input_index}:a:0?", "-c:a", "aac", "-b:a", "192k"]


def default_roi_for_kind(kind: str) -> tuple[float, float, float, float]:
    if kind not in DEFAULT_ROIS:
        raise ValueError(f"Unknown watermark remover: {kind}")
    return DEFAULT_ROIS[kind]


def parse_roi_text(text: str) -> tuple[float, float, float, float] | None:
    s = text.strip()
    if not s:
        return None
    parts = [p.strip() for p in s.replace(",", " ").split() if p.strip()]
    if len(parts) != 4:
        raise ValueError("ROI must be 4 numbers: x1 y1 x2 y2 (either 0..1 ratios or pixels)")
    return tuple(float(p) for p in parts)  # type: ignore[return-value]


def format_roi_normalized(
    x1: int, y1: int, x2: int, y2: int, width: int, height: int
) -> str:
    w = max(1, width)
    h = max(1, height)
    rx1 = max(0.0, min(1.0, x1 / w))
    ry1 = max(0.0, min(1.0, y1 / h))
    rx2 = max(0.0, min(1.0, x2 / w))
    ry2 = max(0.0, min(1.0, y2 / h))
    return f"{rx1:.4f} {ry1:.4f} {rx2:.4f} {ry2:.4f}"


def _compute_roi(
    width: int,
    height: int,
    defaults: tuple[float, float, float, float],
    roi_override: tuple[float, float, float, float] | None,
) -> tuple[int, int, int, int]:
    if roi_override is None:
        rx1, ry1, rx2, ry2 = defaults
        x1, y1, x2, y2 = int(width * rx1), int(height * ry1), int(width * rx2), int(height * ry2)
    elif all(0.0 <= v <= 1.0 for v in roi_override):
        rx1, ry1, rx2, ry2 = roi_override
        x1, y1, x2, y2 = int(width * rx1), int(height * ry1), int(width * rx2), int(height * ry2)
    else:
        x1, y1, x2, y2 = (int(round(v)) for v in roi_override)

    if x2 < x1:
        x1, x2 = x2, x1
    if y2 < y1:
        y1, y2 = y2, y1

    x1 = max(0, min(x1, width - 2))
    y1 = max(0, min(y1, height - 2))
    x2 = max(x1 + 2, min(x2, width))
    y2 = max(y1 + 2, min(y2, height))
    return x1, y1, x2, y2


def compute_roi(
    width: int,
    height: int,
    kind: str,
    roi_override: tuple[float, float, float, float] | None = None,
) -> tuple[int, int, int, int]:
    return _compute_roi(width, height, default_roi_for_kind(kind), roi_override)


def read_video_info(video_path: str) -> dict:
    cap = cv2.VideoCapture(video_path)
    if not cap.isOpened():
        raise RuntimeError(f"Could not open video: {video_path}")
    try:
        width = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH))
        height = int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT))
        fps = float(cap.get(cv2.CAP_PROP_FPS) or 30.0)
        total_frames = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
        if total_frames <= 0:
            total_frames = 1
        return {
            "width": width,
            "height": height,
            "fps": fps,
            "total_frames": total_frames,
        }
    finally:
        cap.release()


def read_video_frame(video_path: str, frame_idx: int = 0) -> np.ndarray:
    cap = cv2.VideoCapture(video_path)
    if not cap.isOpened():
        raise RuntimeError(f"Could not open video: {video_path}")
    try:
        total_frames = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
        if total_frames > 0:
            target = max(0, min(int(frame_idx), total_frames - 1))
        else:
            target = max(0, int(frame_idx))
        if target > 0:
            cap.set(cv2.CAP_PROP_POS_FRAMES, target)
        ret, frame = cap.read()
        if not ret and target > 0:
            cap.set(cv2.CAP_PROP_POS_FRAMES, 0)
            ret, frame = cap.read()
        if not ret or frame is None:
            raise RuntimeError(f"Could not read frame {target} from {video_path}")
        return frame
    finally:
        cap.release()


# ---------------- Dola AI Watermark Removal ----------------
def _inpaint_dola_frame(frame: np.ndarray, roi: tuple[int, int, int, int]) -> np.ndarray:
    x1, y1, x2, y2 = roi
    patch = frame[y1:y2, x1:x2]
    gray = cv2.cvtColor(patch, cv2.COLOR_BGR2GRAY)

    kernel_bg = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (15, 15))
    local_bg = cv2.morphologyEx(gray, cv2.MORPH_OPEN, kernel_bg)
    diff = cv2.subtract(gray, local_bg)

    _, mask_diff = cv2.threshold(diff, 18, 255, cv2.THRESH_BINARY)
    _, mask_bright = cv2.threshold(gray, 215, 255, cv2.THRESH_BINARY)
    if np.count_nonzero(mask_bright) < mask_bright.size * 0.5:
        roi_mask = cv2.bitwise_or(mask_diff, mask_bright)
    else:
        roi_mask = mask_diff

    kernel_dilate = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (5, 5))
    roi_mask = cv2.dilate(roi_mask, kernel_dilate, iterations=2)
    if not np.any(roi_mask):
        return frame

    pad = 16
    py1, py2 = max(0, y1 - pad), min(frame.shape[0], y2 + pad)
    px1, px2 = max(0, x1 - pad), min(frame.shape[1], x2 + pad)
    crop_mask = np.zeros((py2 - py1, px2 - px1), dtype=np.uint8)
    crop_mask[(y1 - py1):(y2 - py1), (x1 - px1):(x2 - px1)] = roi_mask

    inpainted = cv2.inpaint(frame[py1:py2, px1:px2], crop_mask, inpaintRadius=5, flags=cv2.INPAINT_TELEA)
    out = frame.copy()
    out[py1:py2, px1:px2] = inpainted
    return out


# ---------------- Custom Region Watermark Removal ----------------
def _inpaint_custom_box_frame(frame: np.ndarray, roi: tuple[int, int, int, int]) -> np.ndarray:
    """Inpaint the entire custom ROI rectangle using surrounding pixels."""
    x1, y1, x2, y2 = roi
    pad = max(16, min(48, max(x2 - x1, y2 - y1) // 2))
    py1, py2 = max(0, y1 - pad), min(frame.shape[0], y2 + pad)
    px1, px2 = max(0, x1 - pad), min(frame.shape[1], x2 + pad)

    crop_mask = np.zeros((py2 - py1, px2 - px1), dtype=np.uint8)
    crop_mask[(y1 - py1):(y2 - py1), (x1 - px1):(x2 - px1)] = 255

    radius = max(5, min(12, min(x2 - x1, y2 - y1) // 4))
    inpainted = cv2.inpaint(frame[py1:py2, px1:px2], crop_mask, inpaintRadius=radius, flags=cv2.INPAINT_TELEA)
    out = frame.copy()
    out[py1:py2, px1:px2] = inpainted
    return out


# ---------------- Gemini Sparkle Watermark Removal ----------------
def _gemini_bg_diff(gray: np.ndarray) -> np.ndarray:
    roi_h, roi_w = gray.shape[:2]
    ksize = max(25, int(min(roi_w, roi_h) * 0.65) | 1)
    kernel_bg = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (ksize, ksize))
    local_bg = cv2.morphologyEx(gray, cv2.MORPH_OPEN, kernel_bg)
    return cv2.subtract(gray, local_bg)


def _build_gemini_static_mask(
    cap: cv2.VideoCapture, roi: tuple[int, int, int, int], sample_count: int = 15
) -> np.ndarray | None:
    x1, y1, x2, y2 = roi
    total_frames = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
    diffs: list[np.ndarray] = []

    if total_frames > 0:
        count = min(sample_count, total_frames)
        for idx in np.linspace(0, total_frames - 1, count, dtype=int):
            cap.set(cv2.CAP_PROP_POS_FRAMES, int(idx))
            ret, frame = cap.read()
            if ret:
                diffs.append(_gemini_bg_diff(cv2.cvtColor(frame[y1:y2, x1:x2], cv2.COLOR_BGR2GRAY)))
    else:
        for _ in range(sample_count):
            ret, frame = cap.read()
            if not ret:
                break
            diffs.append(_gemini_bg_diff(cv2.cvtColor(frame[y1:y2, x1:x2], cv2.COLOR_BGR2GRAY)))

    cap.set(cv2.CAP_PROP_POS_FRAMES, 0)
    if not diffs:
        return None

    median_diff = np.median(np.stack(diffs, axis=0), axis=0).astype(np.uint8)
    _, static_mask = cv2.threshold(median_diff, 5, 255, cv2.THRESH_BINARY)
    static_mask = cv2.dilate(static_mask, cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (5, 5)), iterations=1)
    return static_mask if np.any(static_mask) else None


def build_gemini_static_mask_for_video(
    video_path: str,
    roi_override: tuple[float, float, float, float] | None = None,
    sample_count: int = 8,
) -> np.ndarray | None:
    cap = cv2.VideoCapture(video_path)
    if not cap.isOpened():
        return None
    try:
        width = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH))
        height = int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT))
        roi = compute_roi(width, height, "gemini", roi_override)
        return _build_gemini_static_mask(cap, roi, sample_count=sample_count)
    finally:
        cap.release()


def _inpaint_gemini_frame(
    frame: np.ndarray, roi: tuple[int, int, int, int], static_mask: np.ndarray | None
) -> np.ndarray:
    x1, y1, x2, y2 = roi
    patch = frame[y1:y2, x1:x2]
    gray = cv2.cvtColor(patch, cv2.COLOR_BGR2GRAY)
    diff = _gemini_bg_diff(gray)

    _, mask_diff = cv2.threshold(diff, 6, 255, cv2.THRESH_BINARY)
    _, mask_bright = cv2.threshold(gray, 200, 255, cv2.THRESH_BINARY)
    if np.count_nonzero(mask_bright) < mask_bright.size * 0.5:
        roi_mask = cv2.bitwise_or(mask_diff, mask_bright)
    else:
        roi_mask = mask_diff

    if static_mask is not None and static_mask.shape == roi_mask.shape:
        roi_mask = cv2.bitwise_or(roi_mask, static_mask)

    kernel_dilate = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (7, 7))
    roi_mask = cv2.dilate(roi_mask, kernel_dilate, iterations=2)
    if not np.any(roi_mask):
        return frame

    pad = 16
    py1, py2 = max(0, y1 - pad), min(frame.shape[0], y2 + pad)
    px1, px2 = max(0, x1 - pad), min(frame.shape[1], x2 + pad)
    crop_mask = np.zeros((py2 - py1, px2 - px1), dtype=np.uint8)
    crop_mask[(y1 - py1):(y2 - py1), (x1 - px1):(x2 - px1)] = roi_mask

    inpainted = cv2.inpaint(frame[py1:py2, px1:px2], crop_mask, inpaintRadius=6, flags=cv2.INPAINT_TELEA)
    out = frame.copy()
    out[py1:py2, px1:px2] = inpainted
    return out


def _clamp_delogo_box(
    dx: int, dy: int, dw: int, dh: int, width: int, height: int
) -> tuple[int, int, int, int]:
    dx = max(1, min(dx, width - 5))
    dy = max(1, min(dy, height - 5))
    dw = max(4, min(dw, width - dx - 1))
    dh = max(4, min(dh, height - dy - 1))
    return dx, dy, dw, dh


def _gemini_delogo_box(
    width: int,
    height: int,
    roi: tuple[int, int, int, int],
    static_mask: np.ndarray | None,
    roi_override: tuple[float, float, float, float] | None,
) -> tuple[int, int, int, int]:
    x1, y1, x2, y2 = roi
    if roi_override is None and static_mask is not None and np.any(static_mask):
        bx, by, bw, bh = cv2.boundingRect(static_mask)
        pad = 6
        dx, dy, dw, dh = x1 + bx - pad, y1 + by - pad, bw + 2 * pad, bh + 2 * pad
    elif roi_override is None:
        dx, dy = int(width * 0.79), int(height * 0.895)
        dw, dh = int(width * 0.88) - dx, int(height * 0.96) - dy
    else:
        dx, dy, dw, dh = x1, y1, x2 - x1, y2 - y1

    return _clamp_delogo_box(dx, dy, dw, dh, width, height)


def _delogo_frame_fallback(frame: np.ndarray, dx: int, dy: int, dw: int, dh: int) -> np.ndarray:
    """Fast bilinear border-interpolation approximation of FFmpeg delogo."""
    out = frame.copy()
    h, w = out.shape[:2]
    x1 = max(1, min(dx, w - 2))
    y1 = max(1, min(dy, h - 2))
    x2 = max(x1 + 1, min(dx + dw, w - 1))
    y2 = max(y1 + 1, min(dy + dh, h - 1))

    top = out[y1 - 1, x1:x2].astype(np.float32)       # (rw, 3)
    bottom = out[y2, x1:x2].astype(np.float32)        # (rw, 3)
    left = out[y1:y2, x1 - 1].astype(np.float32)      # (rh, 3)
    right = out[y1:y2, x2].astype(np.float32)         # (rh, 3)

    rh = y2 - y1
    rw = x2 - x1
    wy = np.linspace(0.0, 1.0, rh, dtype=np.float32)[:, None, None]
    wx = np.linspace(0.0, 1.0, rw, dtype=np.float32)[None, :, None]

    vert = (1.0 - wy) * top[None, :, :] + wy * bottom[None, :, :]
    horiz = (1.0 - wx) * left[:, None, :] + wx * right[:, None, :]

    # Weight by inverse distance to nearest edge (mirrors FFmpeg delogo behavior)
    dist_y = np.minimum(np.arange(1, rh + 1, dtype=np.float32), np.arange(rh, 0, -1, dtype=np.float32))[:, None, None]
    dist_x = np.minimum(np.arange(1, rw + 1, dtype=np.float32), np.arange(rw, 0, -1, dtype=np.float32))[None, :, None]
    w_v = 1.0 / np.maximum(dist_y, 1.0)
    w_h = 1.0 / np.maximum(dist_x, 1.0)
    blended = (w_v * vert + w_h * horiz) / (w_v + w_h)
    out[y1:y2, x1:x2] = np.clip(blended, 0, 255).astype(np.uint8)
    return out


def _delogo_single_frame(frame: np.ndarray, dx: int, dy: int, dw: int, dh: int) -> np.ndarray:
    """Run exact FFmpeg delogo on a single frame, falling back to border interpolation if unavailable."""
    ffmpeg_bin = find_ffmpeg_exe()
    if not ffmpeg_bin:
        return _delogo_frame_fallback(frame, dx, dy, dw, dh)

    h, w = frame.shape[:2]
    creationflags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    cmd = [
        ffmpeg_bin,
        "-hide_banner", "-loglevel", "error",
        "-f", "rawvideo", "-pix_fmt", "bgr24", "-s", f"{w}x{h}", "-i", "pipe:0",
        "-vf", f"delogo=x={dx}:y={dy}:w={dw}:h={dh}",
        "-frames:v", "1",
        "-f", "rawvideo", "-pix_fmt", "bgr24", "pipe:1",
    ]
    try:
        proc = subprocess.run(
            cmd,
            input=frame.tobytes(),
            capture_output=True,
            check=True,
            creationflags=creationflags,
            timeout=10,
        )
        expected = h * w * 3
        if len(proc.stdout) == expected:
            return np.frombuffer(proc.stdout, dtype=np.uint8).reshape((h, w, 3)).copy()
    except Exception:
        pass
    return _delogo_frame_fallback(frame, dx, dy, dw, dh)


def preview_watermark_frame(
    frame: np.ndarray,
    kind: str,
    method: str = "inpaint",
    roi_override: tuple[float, float, float, float] | None = None,
    static_mask: np.ndarray | None = None,
) -> tuple[np.ndarray, tuple[int, int, int, int]]:
    """Apply watermark removal to a single BGR frame for live UI preview.

    Returns (cleaned_frame, (x1, y1, x2, y2)).
    """
    if kind not in DEFAULT_ROIS:
        raise ValueError(f"Unknown watermark remover: {kind}")

    height, width = frame.shape[:2]
    roi = compute_roi(width, height, kind, roi_override)

    if method == "delogo":
        if kind == "gemini":
            dx, dy, dw, dh = _gemini_delogo_box(width, height, roi, static_mask, roi_override)
        else:
            x1, y1, x2, y2 = roi
            dx, dy, dw, dh = _clamp_delogo_box(x1, y1, x2 - x1, y2 - y1, width, height)
        return _delogo_single_frame(frame, dx, dy, dw, dh), roi

    if kind == "gemini":
        return _inpaint_gemini_frame(frame, roi, static_mask), roi
    if kind == "dola":
        return _inpaint_dola_frame(frame, roi), roi
    # kind == "custom"
    if method == "inpaint_bright":
        return _inpaint_dola_frame(frame, roi), roi
    return _inpaint_custom_box_frame(frame, roi), roi


def _clean_frame_inpaint(
    frame: np.ndarray,
    kind: str,
    method: str,
    roi: tuple[int, int, int, int],
    static_mask: np.ndarray | None,
) -> np.ndarray:
    if kind == "gemini":
        return _inpaint_gemini_frame(frame, roi, static_mask)
    if kind == "dola":
        return _inpaint_dola_frame(frame, roi)
    if method == "inpaint_bright":
        return _inpaint_dola_frame(frame, roi)
    return _inpaint_custom_box_frame(frame, roi)


def run_watermark_removal(
    input_path: str,
    output_path: str,
    kind: str,  # "dola" | "gemini" | "custom"
    method: str = "inpaint",  # "inpaint" | "inpaint_bright" | "delogo"
    roi_override: tuple[float, float, float, float] | None = None,
    progress_cb: Callable[[int, int, str], None] | None = None,
    cancel_check: Callable[[], bool] | None = None,
    codec: str = "libx264",
    crf: int = 16,
    enc_preset: str = "fast",
    copy_audio: bool = True,
    max_frames: int | None = None,
    audio_source_path: str | None = None,
) -> None:
    """Run built-in Dola, Gemini, or Custom Region watermark removal with progress & cancellation.

    Preserves original resolution, frame rate, audio, and pixels outside the watermark ROI.
    """
    if kind not in DEFAULT_ROIS:
        raise ValueError(f"Unknown watermark remover: {kind}")

    ffmpeg_bin = find_ffmpeg_exe()
    audio_src = audio_source_path or input_path
    cap = cv2.VideoCapture(input_path)
    if not cap.isOpened():
        raise RuntimeError(f"Could not open video for watermark removal: {input_path}")

    width = int(cap.get(cv2.CAP_PROP_FRAME_WIDTH))
    height = int(cap.get(cv2.CAP_PROP_FRAME_HEIGHT))
    fps = float(cap.get(cv2.CAP_PROP_FPS) or 30.0)
    total_frames = int(cap.get(cv2.CAP_PROP_FRAME_COUNT))
    if max_frames is not None and max_frames > 0:
        effective_total = min(total_frames, max_frames) if total_frames > 0 else max_frames
    else:
        effective_total = total_frames

    roi = compute_roi(width, height, kind, roi_override)

    static_mask = None
    if kind == "gemini":
        if progress_cb:
            progress_cb(0, max(1, effective_total), "Analyzing Gemini watermark mask...")
        static_mask = _build_gemini_static_mask(cap, roi)

    creationflags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    vcodec = codec if codec in ("libx264", "libx265") else "libx264"

    if method == "delogo":
        cap.release()
        if not ffmpeg_bin:
            raise RuntimeError("FFmpeg is required for the 'delogo' watermark removal method.")
        if kind == "gemini":
            dx, dy, dw, dh = _gemini_delogo_box(width, height, roi, static_mask, roi_override)
        else:
            x1, y1, x2, y2 = roi
            dx, dy, dw, dh = _clamp_delogo_box(x1, y1, x2 - x1, y2 - y1, width, height)
        if progress_cb:
            progress_cb(1, 2, f"Running FFmpeg delogo ({kind})...")

        same_audio_src = os.path.abspath(audio_src) == os.path.abspath(input_path)
        cmd = [ffmpeg_bin, "-y", "-hide_banner", "-loglevel", "error", "-i", input_path]
        if not same_audio_src and copy_audio:
            cmd += ["-i", audio_src]
            audio_idx = 1
        else:
            audio_idx = 0

        cmd += [
            "-map", "0:v:0",
            "-vf", f"delogo=x={dx}:y={dy}:w={dw}:h={dh}",
        ]
        if max_frames is not None and max_frames > 0:
            cmd += ["-frames:v", str(max_frames)]
        cmd += [
            "-c:v", vcodec, "-crf", str(crf), "-preset", enc_preset, "-pix_fmt", "yuv420p",
            *_build_audio_args(audio_src, ffmpeg_bin, copy_audio, audio_idx),
            "-movflags", "+faststart",
        ]
        if max_frames is not None and max_frames > 0:
            cmd.append("-shortest")
        cmd.append(output_path)
        proc = subprocess.Popen(
            cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=creationflags
        )
        while proc.poll() is None:
            if cancel_check and cancel_check():
                proc.terminate()
                proc.wait(timeout=5)
                raise InterruptedError("Cancelled during watermark removal")
            try:
                proc.wait(timeout=0.1)
            except subprocess.TimeoutExpired:
                pass
        if proc.returncode != 0:
            raise RuntimeError(f"FFmpeg delogo failed with exit code {proc.returncode}")
        if progress_cb:
            progress_cb(2, 2, f"{kind} delogo complete")
        return

    # Direct rawvideo pipe to FFmpeg avoids lossy intermediate mp4v recompression
    if ffmpeg_bin:
        audio_args = _build_audio_args(audio_src, ffmpeg_bin, copy_audio, 1)
        cmd = [
            ffmpeg_bin, "-y",
            "-hide_banner", "-loglevel", "error",
            "-f", "rawvideo", "-pix_fmt", "bgr24",
            "-s", f"{width}x{height}", "-r", f"{fps:.6f}",
            "-i", "pipe:0",
        ]
        if audio_args != ["-an"]:
            cmd += ["-fflags", "+genpts", "-i", audio_src]
        cmd += [
            "-map", "0:v:0",
            *audio_args,
            "-c:v", vcodec, "-crf", str(crf), "-preset", enc_preset, "-pix_fmt", "yuv420p",
            "-avoid_negative_ts", "make_zero",
            "-movflags", "+faststart",
        ]
        if max_frames is not None and max_frames > 0:
            cmd.append("-shortest")
        cmd.append(output_path)
        err_fd, err_path = tempfile.mkstemp(suffix=".ffmpeg.log")
        os.close(err_fd)
        try:
            with open(err_path, "wb") as err_file:
                proc = subprocess.Popen(
                    cmd,
                    stdin=subprocess.PIPE,
                    stdout=subprocess.DEVNULL,
                    stderr=err_file,
                    creationflags=creationflags,
                )
                assert proc.stdin is not None
                frame_idx = 0
                try:
                    while True:
                        if cancel_check and cancel_check():
                            proc.terminate()
                            raise InterruptedError("Cancelled during watermark removal")
                        if max_frames is not None and max_frames > 0 and frame_idx >= max_frames:
                            break
                        ret, frame = cap.read()
                        if not ret:
                            break
                        cleaned = _clean_frame_inpaint(frame, kind, method, roi, static_mask)
                        proc.stdin.write(cleaned.tobytes())
                        frame_idx += 1
                        if progress_cb and (frame_idx % 5 == 0 or frame_idx == effective_total):
                            progress_cb(
                                frame_idx,
                                max(1, effective_total),
                                f"Removing {kind} watermark: {frame_idx}/{max(frame_idx, effective_total)}",
                            )
                finally:
                    cap.release()
                    try:
                        proc.stdin.close()
                    except Exception:
                        pass
                    rc = proc.wait()

            if cancel_check and cancel_check():
                raise InterruptedError("Cancelled during watermark removal")
            if rc != 0:
                err_tail = Path(err_path).read_text(encoding="utf-8", errors="replace").strip()[-400:]
                raise RuntimeError(f"FFmpeg encode failed (code {rc}): {err_tail}")
        finally:
            if os.path.exists(err_path):
                os.remove(err_path)
        return

    # Fallback when FFmpeg is unavailable
    tmp_fd, tmp_video = tempfile.mkstemp(suffix=".mp4")
    os.close(tmp_fd)
    try:
        writer = cv2.VideoWriter(tmp_video, cv2.VideoWriter_fourcc(*"mp4v"), fps, (width, height))
        if not writer.isOpened():
            cap.release()
            raise RuntimeError(f"Could not open temporary VideoWriter: {tmp_video}")

        frame_idx = 0
        while True:
            if cancel_check and cancel_check():
                cap.release()
                writer.release()
                raise InterruptedError("Cancelled during watermark removal")
            if max_frames is not None and max_frames > 0 and frame_idx >= max_frames:
                break
            ret, frame = cap.read()
            if not ret:
                break
            cleaned = _clean_frame_inpaint(frame, kind, method, roi, static_mask)
            writer.write(cleaned)
            frame_idx += 1
            if progress_cb and (frame_idx % 5 == 0 or frame_idx == effective_total):
                progress_cb(
                    frame_idx,
                    max(1, effective_total),
                    f"Removing {kind} watermark: {frame_idx}/{max(frame_idx, effective_total)}",
                )

        cap.release()
        writer.release()
        shutil.move(tmp_video, output_path)
    finally:
        if os.path.exists(tmp_video):
            os.remove(tmp_video)
