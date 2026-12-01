#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>
#include <opencv2/core.hpp>

#include "core/frame.hpp"

namespace vu {

struct RemoveRegion {
  std::string preset = "kling";    // kling|veo|gemini|dola|runway|pika|luma|hailuo|pixverse|vidu|dreamina|wan|custom
  std::string method = "inpaint";  // inpaint|inpaint_bright|inpaint_box|delogo
  bool enabled = true;
  float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;  // 0..1 normalized (or px if >1); all 0 => preset default
  float strength = 1.0f;
};

struct OverlayItem {
  bool enabled = true;
  std::string imagePath;           // PNG/JPG/BMP/WebP (UI rasterizes SVG/ICO to RGBA PNG)
  float opacity = 0.85f;           // 0..1
  std::string removeBg = "none";   // none|white|black|auto
  float bgTolerance = 35.0f;       // 0..150
  std::string blendMode = "normal";// normal|screen|multiply

  // Placement mode: "2d" | "3d_tilt" | "3d_quad"
  std::string mode = "2d";
  float x = 0.85f;                 // normalized center X (0..1)
  float y = 0.85f;                 // normalized center Y (0..1)
  float width = 0.18f;             // normalized width relative to video width
  float height = 0.0f;             // if <=0, preserve logo aspect ratio
  float rotation = 0.0f;           // 2D roll degrees

  // 3D Tilt (Euler angles in degrees, for mode == "3d_tilt")
  float rotX = 0.0f;               // Pitch (-75..75): tilts backward/forward like lying on a table
  float rotY = 0.0f;               // Yaw (-75..75): turns left/right like on a wall
  float rotZ = 0.0f;               // Roll (-180..180)
  float perspective = 1.2f;        // Perspective depth strength (0.3..3.0)

  // 4-Corner Perspective Quad (normalized 0..1: TL, TR, BR, BL for mode == "3d_quad")
  std::array<float, 8> quad = {0.72f, 0.78f, 0.94f, 0.78f, 0.94f, 0.92f, 0.72f, 0.92f};

  // Motion: "static" | "drift" | "bounce" | "float" | "corner_cycle"
  std::string motion = "static";
  float motionSpeed = 1.0f;
  float driftEndX = 0.15f;
  float driftEndY = 0.85f;
  float floatAmpX = 0.0f;
  float floatAmpY = 0.025f;
  float cyclePeriodSec = 4.0f;
};

struct TimestampConfig {
  bool enabled = false;
  std::string style = "cctv";       // cctv|dashcam|vhs|bodycam|minimal|action
  int64_t startEpochSec = 1764547200; // UTC epoch seconds for frame 0 (e.g. 2025-12-01 00:00:00)
  std::string format = "iso";       // iso|dmy12|vhs|time_ms
  std::string prefixLabel = "CAM 01";
  bool showRecDot = true;
  float x = 0.04f;                  // normalized left anchor (0..1)
  float y = 0.06f;                  // normalized top anchor (0..1)
  float scale = 1.0f;               // relative font scale (0.4..2.5), auto-scaled to video resolution
  float opacity = 0.92f;            // 0..1
  std::string colorHex = "#FFFFFF";
  bool bgBox = true;
  float bgOpacity = 0.55f;
};

struct RealismConfig {
  bool enabled = false;
  std::string preset = "iphone_pov"; // iphone_pov|walking_pov|night_phone|bodycam_raw|handycam_90s|de_ai_subtle
  float shake = 0.35f;               // 0..1 handheld camera shake amplitude
  float shakeFreq = 1.0f;            // 0.4..2.5 shake speed
  float grain = 0.22f;               // 0..1 CMOS sensor grain strength
  float vignette = 0.25f;            // 0..1 natural lens edge darkening
  float chromaAb = 0.15f;            // 0..1 subtle optical chromatic aberration
  float exposureBreath = 0.15f;      // 0..1 subtle auto-exposure luminance drift
  float warmth = 0.0f;               // -1..1 white-balance tint
};

struct BorderCropConfig {
  bool enabled = false;
  bool autoTrimBars = true;           // auto-detect & strip black/white/solid letterbox & pillarbox bars
  std::string targetAspect = "original"; // original|9:16|16:9|4:5|1:1
  float extraZoomPct = 2.0f;          // 0..15% extra edge safety zoom to strip thin dead lines
  bool flipHorizontal = false;        // horizontal mirror flip
  bool cleanMetadata = true;          // omit encoder tool comment tags for clean social export
};

struct ColorGradeConfig {
  bool enabled = false;
  std::string preset = "natural";     // natural|vivid|cinematic|moody|crisp|golden
  float brightness = 0.0f;            // -0.3..0.3
  float contrast = 1.0f;              // 0.6..1.6
  float saturation = 1.0f;            // 0.0..2.0
  float shadows = 0.0f;               // -0.3..0.3 lift/crush darks
};

struct WatermarkConfig {
  std::vector<RemoveRegion> removals;
  std::vector<OverlayItem> overlays;
  TimestampConfig timestamp;
  RealismConfig realism;
  BorderCropConfig borderCrop;
  ColorGradeConfig colorGrade;

  bool hasRemovals() const;
  bool hasOverlays() const;
  bool hasTimestamp() const { return timestamp.enabled; }
  bool hasRealism() const { return realism.enabled; }
  bool hasBorderCrop() const { return borderCrop.enabled || borderCrop.flipHorizontal; }
  bool hasColorGrade() const { return colorGrade.enabled; }
  bool empty() const {
    return !hasRemovals() && !hasOverlays() && !hasTimestamp() && !hasRealism() && !hasBorderCrop() && !hasColorGrade();
  }
};

// Computes even-aligned full-bleed output dimensions for target aspect ratio (zero stretching, zero bars).
cv::Size computeBorderCropOutputSize(int baseW, int baseH, const BorderCropConfig& bc);

// Default normalized ROI (x1, y1, x2, y2) for known AI video watermark presets.
std::array<float, 4> defaultPresetRoi(const std::string& preset);

// Parse WatermarkConfig from JSON object or JSON file path.
WatermarkConfig parseWatermarkConfig(const nlohmann::json& j);
WatermarkConfig loadWatermarkConfigFile(const std::string& path);

// Fast YUV420 VideoFrame <-> BGR cv::Mat conversions.
cv::Mat videoFrameToBgr(const VideoFrame& f);
void bgrToVideoFrame(const cv::Mat& bgr, VideoFrame& f);

// Stateful watermark processor: caches loaded overlay images & optional static masks.
class WatermarkEngine {
 public:
  explicit WatermarkEngine(const WatermarkConfig& cfg);

  // Pre-loads overlay images (throws vu::Error if an enabled overlay image cannot be read).
  void prepare(int inWidth, int inHeight, int outWidth, int outHeight, double fps, double durationSec);

  // Computes ONE rock-solid static border-trim crop rect (never jumps frame-to-frame!).
  void computeStaticBorderCrop(const std::vector<cv::Mat>& sampleFramesBgr);

  // Optional: estimates a temporal static mask for semi-transparent presets (e.g. gemini/kling)
  // from a few sampled BGR frames.
  void estimateStaticMasks(const std::vector<cv::Mat>& sampleFramesBgr);

  // Applies enabled watermark removals on a BGR frame (input resolution).
  void applyRemovalsBgr(cv::Mat& bgr) const;
  void applyRemovalsFrame(VideoFrame& frame) const;

  // Applies enabled custom brand overlays on a BGR frame (output resolution).
  void applyOverlaysBgr(cv::Mat& bgr, int64_t frameIndex, double timeSec) const;
  void applyOverlaysFrame(VideoFrame& frame, int64_t frameIndex, double timeSec) const;

 private:
  struct PreparedOverlay {
    OverlayItem item;
    cv::Mat bgra;  // CV_8UC4 with background removal already applied
  };

  WatermarkConfig cfg_;
  int inW_ = 0, inH_ = 0;
  int outW_ = 0, outH_ = 0;
  double fps_ = 30.0;
  double durationSec_ = 10.0;
  cv::Rect lockedCropRect_;  // Static crop rect locked across all frames (prevents jitter!)
  bool hasLockedCrop_ = false;
  std::vector<cv::Mat> staticMasks_;  // parallel to cfg_.removals (may be empty)
  std::vector<PreparedOverlay> preparedOverlays_;
};

}  // namespace vu
