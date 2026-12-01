#include "watermark/watermark.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/photo.hpp>

#include "core/error.hpp"

namespace vu {

namespace {

constexpr double kPi = 3.14159265358979323846;

cv::Rect resolveRoi(int w, int h, const RemoveRegion& r) {
  std::array<float, 4> coords = {r.x1, r.y1, r.x2, r.y2};
  const bool allZero = (r.x1 == 0.0f && r.y1 == 0.0f && r.x2 == 0.0f && r.y2 == 0.0f);
  if (allZero) {
    coords = defaultPresetRoi(r.preset);
  }
  const bool normalized = (coords[0] >= 0.0f && coords[0] <= 1.0f && coords[1] >= 0.0f && coords[1] <= 1.0f &&
                           coords[2] >= 0.0f && coords[2] <= 1.0f && coords[3] >= 0.0f && coords[3] <= 1.0f);
  int x1 = normalized ? static_cast<int>(std::round(coords[0] * w)) : static_cast<int>(std::round(coords[0]));
  int y1 = normalized ? static_cast<int>(std::round(coords[1] * h)) : static_cast<int>(std::round(coords[1]));
  int x2 = normalized ? static_cast<int>(std::round(coords[2] * w)) : static_cast<int>(std::round(coords[2]));
  int y2 = normalized ? static_cast<int>(std::round(coords[3] * h)) : static_cast<int>(std::round(coords[3]));

  if (x2 < x1) std::swap(x1, x2);
  if (y2 < y1) std::swap(y1, y2);
  x1 = std::clamp(x1, 0, std::max(0, w - 2));
  y1 = std::clamp(y1, 0, std::max(0, h - 2));
  x2 = std::clamp(x2, x1 + 2, w);
  y2 = std::clamp(y2, y1 + 2, h);
  return cv::Rect(x1, y1, x2 - x1, y2 - y1);
}

cv::Mat computeLocalBgDiff(const cv::Mat& gray, int ksize) {
  ksize = std::max(11, ksize | 1);
  cv::Mat kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(ksize, ksize));
  cv::Mat localBg;
  cv::morphologyEx(gray, localBg, cv::MORPH_OPEN, kernel);
  cv::Mat diff;
  cv::subtract(gray, localBg, diff);
  return diff;
}

void delogoRect(cv::Mat& bgr, const cv::Rect& roi) {
  const int h = bgr.rows;
  const int w = bgr.cols;
  const int x1 = std::clamp(roi.x, 1, std::max(1, w - 2));
  const int y1 = std::clamp(roi.y, 1, std::max(1, h - 2));
  const int x2 = std::clamp(roi.x + roi.width, x1 + 1, std::max(x1 + 1, w - 1));
  const int y2 = std::clamp(roi.y + roi.height, y1 + 1, std::max(y1 + 1, h - 1));
  const int rw = x2 - x1;
  const int rh = y2 - y1;
  if (rw <= 0 || rh <= 0) return;

  for (int dy = 0; dy < rh; ++dy) {
    const float wy = (rh > 1) ? static_cast<float>(dy) / static_cast<float>(rh - 1) : 0.5f;
    const float distY = static_cast<float>(std::min(dy + 1, rh - dy));
    const float wv = 1.0f / std::max(distY, 1.0f);
    cv::Vec3b* rowPtr = bgr.ptr<cv::Vec3b>(y1 + dy);
    const cv::Vec3b* topRow = bgr.ptr<cv::Vec3b>(y1 - 1);
    const cv::Vec3b* botRow = bgr.ptr<cv::Vec3b>(y2);
    const cv::Vec3b leftPx = rowPtr[x1 - 1];
    const cv::Vec3b rightPx = rowPtr[x2];

    for (int dx = 0; dx < rw; ++dx) {
      const float wx = (rw > 1) ? static_cast<float>(dx) / static_cast<float>(rw - 1) : 0.5f;
      const float distX = static_cast<float>(std::min(dx + 1, rw - dx));
      const float wh = 1.0f / std::max(distX, 1.0f);
      const float invSum = 1.0f / (wv + wh);
      const cv::Vec3b& topPx = topRow[x1 + dx];
      const cv::Vec3b& botPx = botRow[x1 + dx];
      cv::Vec3b out;
      for (int c = 0; c < 3; ++c) {
        const float vert = (1.0f - wy) * topPx[c] + wy * botPx[c];
        const float horiz = (1.0f - wx) * leftPx[c] + wx * rightPx[c];
        out[c] = static_cast<uint8_t>(std::clamp(std::round((wv * vert + wh * horiz) * invSum), 0.0f, 255.0f));
      }
      rowPtr[x1 + dx] = out;
    }
  }
}

void inpaintRegion(cv::Mat& bgr, const cv::Rect& roi, const RemoveRegion& r, const cv::Mat& staticMask) {
  const int x1 = roi.x, y1 = roi.y, x2 = roi.x + roi.width, y2 = roi.y + roi.height;
  cv::Mat roiMask;

  if (r.method == "inpaint_box") {
    roiMask = cv::Mat(roi.height, roi.width, CV_8UC1, cv::Scalar(255));
  } else {
    cv::Mat patch = bgr(roi);
    cv::Mat gray;
    cv::cvtColor(patch, gray, cv::COLOR_BGR2GRAY);

    const bool subtleLogo = (r.preset == "gemini" || r.preset == "veo" || r.preset == "kling");
    const int ksize = subtleLogo ? std::max(21, static_cast<int>(std::min(roi.width, roi.height) * 0.6) | 1) : 15;
    cv::Mat diff = computeLocalBgDiff(gray, ksize);

    const double diffThresh = subtleLogo ? 8.0 : 16.0;
    const double brightThresh = (r.method == "inpaint_bright") ? 195.0 : (subtleLogo ? 200.0 : 215.0);

    cv::Mat maskDiff, maskBright;
    cv::threshold(diff, maskDiff, diffThresh, 255, cv::THRESH_BINARY);
    cv::threshold(gray, maskBright, brightThresh, 255, cv::THRESH_BINARY);

    if (cv::countNonZero(maskBright) < static_cast<int>(maskBright.total() * 0.55)) {
      cv::bitwise_or(maskDiff, maskBright, roiMask);
    } else {
      roiMask = maskDiff;
    }

    // Also catch dark logos on bright backgrounds (inverted diff)
    if (r.preset == "kling" || r.preset == "runway" || r.preset == "luma" || r.preset == "custom") {
      cv::Mat invGray = 255 - gray;
      cv::Mat invDiff = computeLocalBgDiff(invGray, ksize);
      cv::Mat maskDark;
      cv::threshold(invDiff, maskDark, 26.0, 255, cv::THRESH_BINARY);
      if (cv::countNonZero(maskDark) < static_cast<int>(maskDark.total() * 0.35)) {
        cv::bitwise_or(roiMask, maskDark, roiMask);
      }
    }

    if (!staticMask.empty() && staticMask.size() == roiMask.size()) {
      cv::bitwise_or(roiMask, staticMask, roiMask);
    }

    const int dilateK = std::clamp(static_cast<int>(std::round((subtleLogo ? 7.0f : 5.0f) * r.strength)), 3, 13) | 1;
    cv::Mat kd = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(dilateK, dilateK));
    cv::dilate(roiMask, roiMask, kd, cv::Point(-1, -1), 2);
  }

  if (cv::countNonZero(roiMask) == 0) return;

  const int pad = (r.method == "inpaint_box")
                      ? std::clamp(std::max(roi.width, roi.height) / 2, 16, 48)
                      : 18;
  const int py1 = std::max(0, y1 - pad);
  const int py2 = std::min(bgr.rows, y2 + pad);
  const int px1 = std::max(0, x1 - pad);
  const int px2 = std::min(bgr.cols, x2 + pad);
  cv::Rect cropRect(px1, py1, px2 - px1, py2 - py1);

  cv::Mat cropMask = cv::Mat::zeros(cropRect.size(), CV_8UC1);
  roiMask.copyTo(cropMask(cv::Rect(x1 - px1, y1 - py1, roi.width, roi.height)));

  const double radius = (r.method == "inpaint_box")
                            ? static_cast<double>(std::clamp(std::min(roi.width, roi.height) / 4, 5, 12))
                            : std::clamp(5.0 * r.strength, 3.0, 10.0);
  cv::Mat inpainted;
  cv::inpaint(bgr(cropRect), cropMask, inpainted, radius, cv::INPAINT_TELEA);
  inpainted.copyTo(bgr(cropRect));
}

cv::Mat loadAndPrepareOverlayImage(const OverlayItem& item) {
  cv::Mat img = cv::imread(item.imagePath, cv::IMREAD_UNCHANGED);
  if (img.empty()) {
    fail(ErrorCode::InputError, "cannot load watermark overlay image: '" + item.imagePath + "'");
  }
  cv::Mat bgra;
  if (img.channels() == 4) {
    bgra = img.clone();
  } else if (img.channels() == 3) {
    cv::cvtColor(img, bgra, cv::COLOR_BGR2BGRA);
  } else if (img.channels() == 1) {
    cv::cvtColor(img, bgra, cv::COLOR_GRAY2BGRA);
  } else {
    fail(ErrorCode::InputError, "unsupported channel count in overlay image: '" + item.imagePath + "'");
  }

  if (item.removeBg != "none" && !item.removeBg.empty()) {
    cv::Vec3f keyColor(255.0f, 255.0f, 255.0f);
    if (item.removeBg == "black") {
      keyColor = cv::Vec3f(0.0f, 0.0f, 0.0f);
    } else if (item.removeBg == "auto") {
      // Average the 4 corner pixels to detect solid background color
      const cv::Vec4b c0 = bgra.at<cv::Vec4b>(0, 0);
      const cv::Vec4b c1 = bgra.at<cv::Vec4b>(0, bgra.cols - 1);
      const cv::Vec4b c2 = bgra.at<cv::Vec4b>(bgra.rows - 1, 0);
      const cv::Vec4b c3 = bgra.at<cv::Vec4b>(bgra.rows - 1, bgra.cols - 1);
      keyColor = cv::Vec3f(
          (c0[0] + c1[0] + c2[0] + c3[0]) * 0.25f,
          (c0[1] + c1[1] + c2[1] + c3[1]) * 0.25f,
          (c0[2] + c1[2] + c2[2] + c3[2]) * 0.25f);
    }
    const float tol = std::max(5.0f, item.bgTolerance);
    const float feather = tol * 0.45f;
    for (int r = 0; r < bgra.rows; ++r) {
      cv::Vec4b* row = bgra.ptr<cv::Vec4b>(r);
      for (int c = 0; c < bgra.cols; ++c) {
        const float db = row[c][0] - keyColor[0];
        const float dg = row[c][1] - keyColor[1];
        const float dr = row[c][2] - keyColor[2];
        const float dist = std::sqrt(db * db + dg * dg + dr * dr);
        if (dist <= tol) {
          row[c][3] = 0;
        } else if (dist < tol + feather) {
          const float factor = (dist - tol) / feather;
          row[c][3] = static_cast<uint8_t>(std::round(row[c][3] * factor));
        }
      }
    }
  }
  return bgra;
}

// Compute motion-adjusted normalized offset (dx, dy) from base center
cv::Point2f computeMotionCenter(const OverlayItem& item, float baseX, float baseY, float normW, float normH,
                                double timeSec, double durationSec) {
  const float spd = std::max(0.05f, item.motionSpeed);
  if (item.motion == "drift") {
    const double dur = std::max(0.1, durationSec);
    double u = std::fmod((timeSec / dur) * spd, 1.0);
    if (u < 0.0) u += 1.0;
    const float t = static_cast<float>(u);
    return {baseX + (item.driftEndX - baseX) * t, baseY + (item.driftEndY - baseY) * t};
  }
  if (item.motion == "bounce") {
    const float marginX = std::clamp(normW * 0.5f + 0.02f, 0.04f, 0.45f);
    const float marginY = std::clamp(normH * 0.5f + 0.02f, 0.04f, 0.45f);
    const float spanX = std::max(0.02f, 1.0f - 2.0f * marginX);
    const float spanY = std::max(0.02f, 1.0f - 2.0f * marginY);
    auto pingPong = [](double v, double span) -> float {
      double m = std::fmod(std::abs(v), 2.0 * span);
      if (m > span) m = 2.0 * span - m;
      return static_cast<float>(m);
    };
    const double vx = 0.14 * spd;
    const double vy = 0.105 * spd;
    const float px = marginX + pingPong((baseX - marginX) + timeSec * vx, spanX);
    const float py = marginY + pingPong((baseY - marginY) + timeSec * vy, spanY);
    return {px, py};
  }
  if (item.motion == "float") {
    const double w = 2.0 * kPi * 0.4 * spd;
    const float fx = baseX + item.floatAmpX * static_cast<float>(std::sin(timeSec * w * 0.7));
    const float fy = baseY + item.floatAmpY * static_cast<float>(std::sin(timeSec * w));
    return {std::clamp(fx, 0.02f, 0.98f), std::clamp(fy, 0.02f, 0.98f)};
  }
  if (item.motion == "corner_cycle") {
    const float mx = std::clamp(normW * 0.5f + 0.04f, 0.06f, 0.4f);
    const float my = std::clamp(normH * 0.5f + 0.05f, 0.06f, 0.4f);
    const std::array<cv::Point2f, 4> corners = {
        cv::Point2f(1.0f - mx, 1.0f - my),
        cv::Point2f(mx, 1.0f - my),
        cv::Point2f(mx, my),
        cv::Point2f(1.0f - mx, my),
    };
    const double period = std::max(0.5, static_cast<double>(item.cyclePeriodSec) / spd);
    const int idx = static_cast<int>(std::floor(timeSec / period)) % 4;
    return corners[(idx + 4) % 4];
  }
  return {baseX, baseY};
}

// Compute 4 destination corners in pixel space for 2D, 3D Tilt, or 3D Quad placement
std::array<cv::Point2f, 4> computeOverlayQuadPx(const OverlayItem& item, const cv::Size& logoSz, int outW, int outH,
                                                double timeSec, double durationSec) {
  const float aspect = static_cast<float>(logoSz.height) / std::max(1.0f, static_cast<float>(logoSz.width));
  const float pxW = std::max(8.0f, item.width * outW);
  const float pxH = (item.height > 0.0f) ? std::max(8.0f, item.height * outH) : std::max(8.0f, pxW * aspect);
  const float normW = pxW / std::max(1, outW);
  const float normH = pxH / std::max(1, outH);

  if (item.mode == "3d_quad") {
    const float cx = (item.quad[0] + item.quad[2] + item.quad[4] + item.quad[6]) * 0.25f;
    const float cy = (item.quad[1] + item.quad[3] + item.quad[5] + item.quad[7]) * 0.25f;
    const cv::Point2f moved = computeMotionCenter(item, cx, cy, normW, normH, timeSec, durationSec);
    const float dx = (moved.x - cx) * outW;
    const float dy = (moved.y - cy) * outH;
    return {
        cv::Point2f(item.quad[0] * outW + dx, item.quad[1] * outH + dy),
        cv::Point2f(item.quad[2] * outW + dx, item.quad[3] * outH + dy),
        cv::Point2f(item.quad[4] * outW + dx, item.quad[5] * outH + dy),
        cv::Point2f(item.quad[6] * outW + dx, item.quad[7] * outH + dy),
    };
  }

  const cv::Point2f centerNorm = computeMotionCenter(item, item.x, item.y, normW, normH, timeSec, durationSec);
  const float cx = centerNorm.x * outW;
  const float cy = centerNorm.y * outH;
  const float hw = pxW * 0.5f;
  const float hh = pxH * 0.5f;

  const std::array<cv::Vec3f, 4> localPts = {
      cv::Vec3f(-hw, -hh, 0.0f),
      cv::Vec3f(hw, -hh, 0.0f),
      cv::Vec3f(hw, hh, 0.0f),
      cv::Vec3f(-hw, hh, 0.0f),
  };

  const double rx = (item.mode == "3d_tilt") ? (item.rotX * kPi / 180.0) : 0.0;
  const double ry = (item.mode == "3d_tilt") ? (item.rotY * kPi / 180.0) : 0.0;
  const double rz = ((item.mode == "3d_tilt") ? item.rotZ : item.rotation) * kPi / 180.0;

  const float cxR = static_cast<float>(std::cos(rx)), sxR = static_cast<float>(std::sin(rx));
  const float cyR = static_cast<float>(std::cos(ry)), syR = static_cast<float>(std::sin(ry));
  const float czR = static_cast<float>(std::cos(rz)), szR = static_cast<float>(std::sin(rz));

  // Camera focal distance for natural 3D perspective projection
  const float persp = std::clamp(item.perspective, 0.25f, 4.0f);
  const float focal = std::max(pxW, pxH) * (2.6f / persp);

  std::array<cv::Point2f, 4> dst;
  for (int i = 0; i < 4; ++i) {
    // Roll (Z)
    float x1 = localPts[i][0] * czR - localPts[i][1] * szR;
    float y1 = localPts[i][0] * szR + localPts[i][1] * czR;
    float z1 = 0.0f;
    // Pitch (X) — tilts forward/backward (table surface)
    float x2 = x1;
    float y2 = y1 * cxR - z1 * sxR;
    float z2 = y1 * sxR + z1 * cxR;
    // Yaw (Y) — turns left/right (wall surface)
    float x3 = x2 * cyR + z2 * syR;
    float y3 = y2;
    float z3 = -x2 * syR + z2 * cyR;

    const float denom = std::max(focal * 0.25f, focal + z3);
    const float scale = focal / denom;
    dst[i] = cv::Point2f(cx + x3 * scale, cy + y3 * scale);
  }
  return dst;
}

void compositeWarpedOverlay(cv::Mat& bgr, const cv::Mat& logoBgra, const std::array<cv::Point2f, 4>& dstQuad,
                            float opacity, const std::string& blendMode) {
  if (opacity <= 0.001f || logoBgra.empty()) return;

  // Compute tight bounding box in destination frame
  float minX = dstQuad[0].x, maxX = dstQuad[0].x;
  float minY = dstQuad[0].y, maxY = dstQuad[0].y;
  for (int i = 1; i < 4; ++i) {
    minX = std::min(minX, dstQuad[i].x);
    maxX = std::max(maxX, dstQuad[i].x);
    minY = std::min(minY, dstQuad[i].y);
    maxY = std::max(maxY, dstQuad[i].y);
  }
  const int bx1 = std::max(0, static_cast<int>(std::floor(minX)) - 1);
  const int by1 = std::max(0, static_cast<int>(std::floor(minY)) - 1);
  const int bx2 = std::min(bgr.cols, static_cast<int>(std::ceil(maxX)) + 1);
  const int by2 = std::min(bgr.rows, static_cast<int>(std::ceil(maxY)) + 1);
  const int bw = bx2 - bx1;
  const int bh = by2 - by1;
  if (bw <= 1 || bh <= 1) return;

  const cv::Point2f srcPts[4] = {
      cv::Point2f(0.0f, 0.0f),
      cv::Point2f(static_cast<float>(logoBgra.cols - 1), 0.0f),
      cv::Point2f(static_cast<float>(logoBgra.cols - 1), static_cast<float>(logoBgra.rows - 1)),
      cv::Point2f(0.0f, static_cast<float>(logoBgra.rows - 1)),
  };
  const cv::Point2f shiftedDst[4] = {
      cv::Point2f(dstQuad[0].x - bx1, dstQuad[0].y - by1),
      cv::Point2f(dstQuad[1].x - bx1, dstQuad[1].y - by1),
      cv::Point2f(dstQuad[2].x - bx1, dstQuad[2].y - by1),
      cv::Point2f(dstQuad[3].x - bx1, dstQuad[3].y - by1),
  };

  cv::Mat H = cv::getPerspectiveTransform(srcPts, shiftedDst);
  cv::Mat warped;
  cv::warpPerspective(logoBgra, warped, H, cv::Size(bw, bh), cv::INTER_LINEAR, cv::BORDER_CONSTANT,
                      cv::Scalar(0, 0, 0, 0));

  const float op = std::clamp(opacity, 0.0f, 1.0f);
  const bool isScreen = (blendMode == "screen");
  const bool isMultiply = (blendMode == "multiply");

#pragma omp parallel for schedule(static) if (bh * bw > 4096)
  for (int r = 0; r < bh; ++r) {
    cv::Vec3b* dstRow = bgr.ptr<cv::Vec3b>(by1 + r) + bx1;
    const cv::Vec4b* srcRow = warped.ptr<cv::Vec4b>(r);
    for (int c = 0; c < bw; ++c) {
      const uint8_t sa = srcRow[c][3];
      if (sa == 0) continue;
      const float alpha = (sa / 255.0f) * op;
      const float invA = 1.0f - alpha;
      cv::Vec3b& d = dstRow[c];
      for (int ch = 0; ch < 3; ++ch) {
        float sc = srcRow[c][ch];
        const float dc = d[ch];
        if (isScreen) {
          sc = 255.0f - ((255.0f - dc) * (255.0f - sc) / 255.0f);
        } else if (isMultiply) {
          sc = (dc * sc) / 255.0f;
        }
        d[ch] = static_cast<uint8_t>(std::clamp(std::round(dc * invA + sc * alpha), 0.0f, 255.0f));
      }
    }
  }
}

cv::Scalar parseHexBgr(const std::string& hex) {
  int r = 255, g = 255, b = 255;
  if (hex.size() == 7 && hex[0] == '#') {
    std::sscanf(hex.c_str() + 1, "%02x%02x%02x", &r, &g, &b);
  }
  return cv::Scalar(b, g, r);
}

std::string formatTimestampText(const TimestampConfig& ts, double timeSec) {
  const double totalSec = static_cast<double>(ts.startEpochSec) + std::max(0.0, timeSec);
  const int64_t wholeSec = static_cast<int64_t>(std::floor(totalSec));
  const int ms = static_cast<int>(std::floor((totalSec - static_cast<double>(wholeSec)) * 100.0)) % 100;

  std::time_t tt = static_cast<std::time_t>(wholeSec);
  std::tm gmt{};
#ifdef _WIN32
  gmtime_s(&gmt, &tt);
#else
  gmtime_r(&tt, &gmt);
#endif

  static const char* kMonths[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
  char buf[128];
  const int yr = gmt.tm_year + 1900;
  const int mo = gmt.tm_mon + 1;
  const int dy = gmt.tm_mday;
  const int hr = gmt.tm_hour;
  const int mn = gmt.tm_min;
  const int sc = gmt.tm_sec;

  if (ts.format == "dmy12") {
    const int hr12 = (hr % 12 == 0) ? 12 : (hr % 12);
    const char* ap = (hr < 12) ? "AM" : "PM";
    std::snprintf(buf, sizeof(buf), "%02d/%02d/%04d %02d:%02d:%02d %s", dy, mo, yr, hr12, mn, sc, ap);
  } else if (ts.format == "vhs") {
    const int hr12 = (hr % 12 == 0) ? 12 : (hr % 12);
    const char* ap = (hr < 12) ? "AM" : "PM";
    const char* mon = kMonths[std::clamp(gmt.tm_mon, 0, 11)];
    std::snprintf(buf, sizeof(buf), "%s %02d %04d  %02d:%02d:%02d %s", mon, dy, yr, hr12, mn, sc, ap);
  } else if (ts.format == "time_ms") {
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%02d", yr, mo, dy, hr, mn, sc, ms);
  } else {
    // "iso"
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d", yr, mo, dy, hr, mn, sc);
  }

  std::string out(buf);
  if (!ts.prefixLabel.empty()) {
    out = ts.prefixLabel + "  " + out;
  }
  return out;
}

#ifdef _WIN32
// Renders crisp 2x-supersampled TrueType text (Consolas / Segoe UI / Courier New)
// into a grayscale alpha mask (CV_8UC1) — 100% matching the WebView2 Canvas preview!
cv::Mat renderTrueTypeMaskWin32(const std::string& textUtf8, const wchar_t* fontName, int fontPx) {
  const int ss = 2;
  const int hiFont = std::max(16, fontPx * ss);

  int wlen = MultiByteToWideChar(CP_UTF8, 0, textUtf8.data(), static_cast<int>(textUtf8.size()), nullptr, 0);
  std::wstring wtext(static_cast<size_t>(wlen), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, textUtf8.data(), static_cast<int>(textUtf8.size()), wtext.data(), wlen);

  HDC memDc = CreateCompatibleDC(nullptr);
  if (!memDc) return {};

  HFONT hFont = CreateFontW(
      -hiFont, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
      DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
      ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, fontName);
  HGDIOBJ oldFont = SelectObject(memDc, hFont);

  RECT calcRect{0, 0, 0, 0};
  DrawTextW(memDc, wtext.c_str(), static_cast<int>(wtext.size()), &calcRect,
            DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
  const int hiW = std::max(4, static_cast<int>(calcRect.right - calcRect.left) + 8);
  const int hiH = std::max(4, static_cast<int>(calcRect.bottom - calcRect.top) + 4);

  BITMAPINFO bmi{};
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth = hiW;
  bmi.bmiHeader.biHeight = -hiH;  // top-down
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;

  void* bits = nullptr;
  HBITMAP hBmp = CreateDIBSection(memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
  cv::Mat mask;
  if (hBmp && bits) {
    HGDIOBJ oldBmp = SelectObject(memDc, hBmp);
    std::memset(bits, 0, static_cast<size_t>(hiW) * static_cast<size_t>(hiH) * 4);
    SetBkMode(memDc, TRANSPARENT);
    SetTextColor(memDc, RGB(255, 255, 255));
    RECT drawRect{4, 2, hiW, hiH};
    DrawTextW(memDc, wtext.c_str(), static_cast<int>(wtext.size()), &drawRect,
              DT_SINGLELINE | DT_NOPREFIX | DT_LEFT | DT_TOP);
    GdiFlush();

    cv::Mat hiBgra(hiH, hiW, CV_8UC4, bits);
    cv::Mat hiGray;
    cv::extractChannel(hiBgra, hiGray, 1);  // green channel of white text = exact anti-aliased alpha
    const int outW = std::max(2, (hiW + ss - 1) / ss);
    const int outH = std::max(2, (hiH + ss - 1) / ss);
    cv::resize(hiGray, mask, cv::Size(outW, outH), 0, 0, cv::INTER_AREA);

    SelectObject(memDc, oldBmp);
    DeleteObject(hBmp);
  }
  SelectObject(memDc, oldFont);
  DeleteObject(hFont);
  DeleteDC(memDc);
  return mask;
}
#endif

void drawTimestampOnBgr(cv::Mat& bgr, const TimestampConfig& ts, double timeSec) {
  if (!ts.enabled || ts.opacity <= 0.01f) return;

  const int w = bgr.cols;
  const int h = bgr.rows;
  const int refDim = std::min(w, h);  // Works cleanly on BOTH vertical (9:16) and horizontal (16:9)!
  const std::string text = formatTimestampText(ts, timeSec);
  const int fontPx = std::max(10, static_cast<int>(std::round((refDim / 720.0) * 22.0 * std::clamp(ts.scale, 0.35f, 3.0f))));

#ifdef _WIN32
  const wchar_t* fontName = L"Consolas";
  if (ts.style == "minimal") fontName = L"Segoe UI";
  else if (ts.style == "vhs") fontName = L"Courier New";

  cv::Mat textMask = renderTrueTypeMaskWin32(text, fontName, fontPx);
  if (!textMask.empty()) {
    const int tw = textMask.cols;
    const int th = textMask.rows;
    const int padX = std::max(7, static_cast<int>(std::round(fontPx * 0.55)));
    const int padY = std::max(5, static_cast<int>(std::round(fontPx * 0.36)));
    const int recSpace = ts.showRecDot ? static_cast<int>(std::round(fontPx * 1.1)) : 0;

    const int boxW = tw + recSpace + padX * 2;
    const int boxH = th + padY * 2;

    int bx = static_cast<int>(std::round(ts.x * w));
    int by = static_cast<int>(std::round(ts.y * h));
    bx = std::clamp(bx, 2, std::max(2, w - boxW - 2));
    by = std::clamp(by, 2, std::max(2, h - boxH - 2));

    const cv::Rect roiRect(bx, by, std::min(boxW + 4, w - bx), std::min(boxH + 4, h - by));
    if (roiRect.width <= 2 || roiRect.height <= 2) return;
    cv::Mat dstPatch = bgr(roiRect);
    cv::Mat layer = dstPatch.clone();

    if (ts.bgBox) {
      const cv::Rect localBg(0, 0, std::min(boxW, roiRect.width), std::min(boxH, roiRect.height));
      cv::Mat bgPatch = layer(localBg);
      cv::Mat dark(localBg.size(), CV_8UC3, cv::Scalar(12, 12, 14));
      const double bgA = std::clamp(static_cast<double>(ts.bgOpacity), 0.1, 0.92);
      cv::addWeighted(dark, bgA, bgPatch, 1.0 - bgA, 0.0, bgPatch);
      if (ts.style == "cctv" || ts.style == "bodycam" || ts.style == "minimal") {
        cv::rectangle(layer, localBg, cv::Scalar(110, 110, 118), 1, cv::LINE_AA);
      }
    }

    if (ts.showRecDot) {
      const bool dotOn = (static_cast<int>(std::floor(timeSec * 2.0)) % 2) == 0;
      const int rad = std::max(3, static_cast<int>(std::round(fontPx * 0.28)));
      const cv::Point center(padX + rad, boxH / 2);
      if (dotOn) {
        cv::circle(layer, center, rad, cv::Scalar(48, 38, 235), -1, cv::LINE_AA);
      } else {
        cv::circle(layer, center, rad, cv::Scalar(40, 35, 110), 1, cv::LINE_AA);
      }
    }

    const cv::Scalar fgColor = parseHexBgr(ts.colorHex);
    const int tx0 = padX + recSpace;
    const int ty0 = padY;
    const int shOff = std::max(1, static_cast<int>(std::round(fontPx * 0.08)));

    // 1. Soft authentic drop-shadow for crisp readability
    cv::Mat shadowMask;
    cv::GaussianBlur(textMask, shadowMask, cv::Size(3, 3), 0.8);
    for (int y = 0; y < th; ++y) {
      const int dy = ty0 + y + shOff;
      if (dy < 0 || dy >= layer.rows) continue;
      const uint8_t* mRow = shadowMask.ptr<uint8_t>(y);
      cv::Vec3b* dRow = layer.ptr<cv::Vec3b>(dy);
      for (int x = 0; x < tw; ++x) {
        const int dx = tx0 + x + shOff;
        if (dx < 0 || dx >= layer.cols) continue;
        const float a = (mRow[x] / 255.0f) * 0.82f;
        if (a <= 0.002f) continue;
        const float inv = 1.0f - a;
        dRow[dx][0] = static_cast<uint8_t>(dRow[dx][0] * inv);
        dRow[dx][1] = static_cast<uint8_t>(dRow[dx][1] * inv);
        dRow[dx][2] = static_cast<uint8_t>(dRow[dx][2] * inv);
      }
    }

    // 2. Crisp TrueType anti-aliased foreground text
    for (int y = 0; y < th; ++y) {
      const int dy = ty0 + y;
      if (dy < 0 || dy >= layer.rows) continue;
      const uint8_t* mRow = textMask.ptr<uint8_t>(y);
      cv::Vec3b* dRow = layer.ptr<cv::Vec3b>(dy);
      for (int x = 0; x < tw; ++x) {
        const int dx = tx0 + x;
        if (dx < 0 || dx >= layer.cols) continue;
        const float a = mRow[x] / 255.0f;
        if (a <= 0.002f) continue;
        const float inv = 1.0f - a;
        dRow[dx][0] = static_cast<uint8_t>(std::clamp(std::round(dRow[dx][0] * inv + fgColor[0] * a), 0.0, 255.0));
        dRow[dx][1] = static_cast<uint8_t>(std::clamp(std::round(dRow[dx][1] * inv + fgColor[1] * a), 0.0, 255.0));
        dRow[dx][2] = static_cast<uint8_t>(std::clamp(std::round(dRow[dx][2] * inv + fgColor[2] * a), 0.0, 255.0));
      }
    }

    const double op = std::clamp(static_cast<double>(ts.opacity), 0.0, 1.0);
    cv::addWeighted(layer, op, dstPatch, 1.0 - op, 0.0, dstPatch);
    return;
  }
#endif

  // Non-Windows fallback (OpenCV Hershey)
  int fontFace = cv::FONT_HERSHEY_DUPLEX;
  double baseFont = (refDim / 720.0) * 0.72 * std::clamp(ts.scale, 0.35f, 3.0f);
  int thickness = std::max(1, static_cast<int>(std::round(baseFont * 2.1)));
  int baseline = 0;
  const cv::Size textSz = cv::getTextSize(text, fontFace, baseFont, thickness, &baseline);
  const int padX = std::max(8, static_cast<int>(std::round(textSz.height * 0.55)));
  const int padY = std::max(6, static_cast<int>(std::round(textSz.height * 0.42)));
  const int boxW = textSz.width + padX * 2;
  const int boxH = textSz.height + padY * 2;
  int bx = std::clamp(static_cast<int>(std::round(ts.x * w)), 2, std::max(2, w - boxW - 2));
  int by = std::clamp(static_cast<int>(std::round(ts.y * h)), 2, std::max(2, h - boxH - 2));
  cv::putText(bgr, text, cv::Point(bx + padX, by + padY + textSz.height), fontFace, baseFont,
              parseHexBgr(ts.colorHex), thickness, cv::LINE_AA);
}

void applyRealismOnBgr(cv::Mat& bgr, const RealismConfig& r, int64_t frameIndex, double timeSec) {
  if (!r.enabled) return;
  const int w = bgr.cols;
  const int h = bgr.rows;
  if (w < 8 || h < 8) return;

  // 1. Organic Handheld Camera Shake
  const float sh = std::clamp(r.shake, 0.0f, 1.0f);
  if (sh > 0.005f) {
    const double f = std::clamp(static_cast<double>(r.shakeFreq), 0.3, 3.0);
    const double t = timeSec * f;
    const double nx = 0.55 * std::sin(t * 2.13) + 0.30 * std::sin(t * 5.71 + 1.3) + 0.15 * std::sin(t * 13.4 + 0.7);
    const double ny = 0.55 * std::cos(t * 1.87 + 0.5) + 0.30 * std::sin(t * 4.93 + 2.1) + 0.15 * std::cos(t * 11.8 + 1.9);
    const double nr = 0.65 * std::sin(t * 1.41 + 0.9) + 0.35 * std::cos(t * 4.17 + 2.4);

    const double maxShiftPx = std::min(w, h) * 0.024 * sh;
    const double dx = nx * maxShiftPx;
    const double dy = ny * maxShiftPx;
    const double angleDeg = nr * 1.65 * sh;
    const double zoom = 1.0 + 0.068 * sh;

    cv::Mat M = cv::getRotationMatrix2D(cv::Point2f(w * 0.5f, h * 0.5f), angleDeg, zoom);
    M.at<double>(0, 2) += dx;
    M.at<double>(1, 2) += dy;
    cv::Mat warped;
    cv::warpAffine(bgr, warped, M, bgr.size(), cv::INTER_LINEAR, cv::BORDER_REFLECT_101);
    bgr = warped;
  }

  // 2. Fast Fused Single-Pass OpenMP Kernel: Chromatic Aberration + Exposure/Warmth + CMOS Grain + Lens Vignette!
  const float ca = std::clamp(r.chromaAb, 0.0f, 1.0f);
  const int caShift = (ca > 0.02f) ? std::max(1, static_cast<int>(std::round((std::min(w, h) / 720.0f) * 2.2f * ca))) : 0;
  const float ae = std::clamp(r.exposureBreath, 0.0f, 1.0f);
  const float warm = std::clamp(r.warmth, -1.0f, 1.0f);
  const float gr = std::clamp(r.grain, 0.0f, 1.0f);
  const float vig = std::clamp(r.vignette, 0.0f, 1.0f);

  const bool needPixelPass = (caShift > 0 || ae > 0.01f || std::abs(warm) > 0.02f || gr > 0.01f || vig > 0.01f);
  if (!needPixelPass) return;

  const double drift = 1.0 + 0.045 * ae * (0.65 * std::sin(timeSec * 1.15) + 0.35 * std::sin(timeSec * 3.1 + 0.8));
  const float gainB = static_cast<float>(drift * (1.0 - 0.06 * warm));
  const float gainG = static_cast<float>(drift * (1.0 + 0.01 * warm));
  const float gainR = static_cast<float>(drift * (1.0 + 0.07 * warm));
  const float grainAmp = 34.0f * gr;
  const float cx = w * 0.5f;
  const float cy = h * 0.5f;
  const float invRx2 = 1.0f / std::max(1.0f, cx * cx);
  const float invRy2 = 1.0f / std::max(1.0f, cy * cy);
  const float vigStrength = 0.58f * vig;
  const uint32_t frameSeed = static_cast<uint32_t>(frameIndex * 747796405u + 2891336453u);

  cv::Mat srcSnap = (caShift > 0) ? bgr.clone() : bgr;

#pragma omp parallel for schedule(static)
  for (int y = 0; y < h; ++y) {
    const float dy = y - cy;
    const float dy2 = dy * dy * invRy2;
    const cv::Vec3b* srcRow = srcSnap.ptr<cv::Vec3b>(y);
    cv::Vec3b* dstRow = bgr.ptr<cv::Vec3b>(y);
    uint32_t rowSeed = frameSeed ^ static_cast<uint32_t>(y * 277803737u);

    for (int x = 0; x < w; ++x) {
      float b = static_cast<float>(caShift > 0 ? srcRow[std::min(w - 1, x + caShift)][0] : srcRow[x][0]);
      float g = static_cast<float>(srcRow[x][1]);
      float red = static_cast<float>(caShift > 0 ? srcRow[std::max(0, x - caShift)][2] : srcRow[x][2]);

      float atten = 1.0f;
      if (vig > 0.01f) {
        const float dx = x - cx;
        const float r2 = std::min(1.6f, dx * dx * invRx2 + dy2);
        atten = std::max(0.28f, 1.0f - vigStrength * r2 * r2 * 0.45f);
      }

      float n = 0.0f;
      if (gr > 0.01f) {
        // Ultra-fast xorshift/hash triangular-distributed CMOS sensor noise (zero heap alloc!)
        uint32_t h1 = (rowSeed + static_cast<uint32_t>(x * 374761393u));
        h1 = (h1 ^ (h1 >> 13)) * 1274126177u;
        const float u1 = static_cast<float>((h1 & 0xFFFFu)) * (1.0f / 65535.0f);
        const float u2 = static_cast<float>(((h1 >> 16) & 0xFFFFu)) * (1.0f / 65535.0f);
        n = (u1 + u2 - 1.0f) * grainAmp;
      }

      dstRow[x][0] = static_cast<uint8_t>(std::clamp(static_cast<int>(b * gainB * atten + n), 0, 255));
      dstRow[x][1] = static_cast<uint8_t>(std::clamp(static_cast<int>(g * gainG * atten + n), 0, 255));
      dstRow[x][2] = static_cast<uint8_t>(std::clamp(static_cast<int>(red * gainR * atten + n), 0, 255));
    }
  }
}

void applyColorGradeOnBgr(cv::Mat& bgr, const ColorGradeConfig& cg) {
  if (!cg.enabled) return;
  const int w = bgr.cols;
  const int h = bgr.rows;
  const float br = std::clamp(cg.brightness, -0.4f, 0.4f) * 255.0f;
  const float ct = std::clamp(cg.contrast, 0.5f, 1.8f);
  const float sat = std::clamp(cg.saturation, 0.0f, 2.2f);
  const float sh = std::clamp(cg.shadows, -0.35f, 0.35f);
  const bool isCinematic = (cg.preset == "cinematic");
  const bool isMoody = (cg.preset == "moody");
  const bool isGolden = (cg.preset == "golden");

#pragma omp parallel for schedule(static)
  for (int y = 0; y < h; ++y) {
    cv::Vec3b* row = bgr.ptr<cv::Vec3b>(y);
    for (int x = 0; x < w; ++x) {
      float b = static_cast<float>(row[x][0]);
      float g = static_cast<float>(row[x][1]);
      float r = static_cast<float>(row[x][2]);

      // Contrast + Brightness
      b = (b - 127.5f) * ct + 127.5f + br;
      g = (g - 127.5f) * ct + 127.5f + br;
      r = (r - 127.5f) * ct + 127.5f + br;

      // Shadow lift/crush (affects darker pixels smoothly)
      if (std::abs(sh) > 0.005f) {
        const float lum01 = std::clamp((0.114f * b + 0.587f * g + 0.299f * r) / 255.0f, 0.0f, 1.0f);
        const float weight = (1.0f - lum01) * (1.0f - lum01);
        const float lift = sh * 110.0f * weight;
        b += lift; g += lift; r += lift;
      }

      // Saturation
      if (std::abs(sat - 1.0f) > 0.01f) {
        const float lum = 0.114f * b + 0.587f * g + 0.299f * r;
        b = lum + (b - lum) * sat;
        g = lum + (g - lum) * sat;
        r = lum + (r - lum) * sat;
      }

      // Subtle pro split-toning for cinematic / moody / golden looks
      if (isCinematic) {
        const float l01 = std::clamp((0.114f * b + 0.587f * g + 0.299f * r) / 255.0f, 0.0f, 1.0f);
        b += (1.0f - l01) * 10.0f - l01 * 6.0f;  // cool teal shadows
        r += l01 * 11.0f - (1.0f - l01) * 4.0f;  // warm orange highlights
      } else if (isMoody) {
        b += 6.0f; r -= 3.0f;
      } else if (isGolden) {
        r += 10.0f; g += 4.0f; b -= 8.0f;
      }

      row[x][0] = static_cast<uint8_t>(std::clamp(static_cast<int>(b), 0, 255));
      row[x][1] = static_cast<uint8_t>(std::clamp(static_cast<int>(g), 0, 255));
      row[x][2] = static_cast<uint8_t>(std::clamp(static_cast<int>(r), 0, 255));
    }
  }
}

cv::Rect computeStaticCropRectFromBgr(int w, int h, const BorderCropConfig& bc, int targetW, int targetH,
                                      const std::vector<cv::Mat>& samples) {
  int x1 = 0, y1 = 0, x2 = w, y2 = h;

  // 1. Strict pure-black / pure-white bar detection across ALL sampled frames (never mistakes dark night sky for a bar!)
  if (bc.autoTrimBars && !samples.empty()) {
    auto isStrictBarRow = [&](int y) -> bool {
      for (const auto& img : samples) {
        if (img.cols != w || img.rows != h) continue;
        const cv::Vec3b* row = img.ptr<cv::Vec3b>(y);
        const int step = std::max(1, w / 64);
        bool allBlack = true, allWhite = true;
        for (int x = 0; x < w; x += step) {
          const cv::Vec3b& p = row[x];
          if (p[0] > 10 || p[1] > 10 || p[2] > 10) allBlack = false;
          if (p[0] < 246 || p[1] < 246 || p[2] < 246) allWhite = false;
          if (!allBlack && !allWhite) return false;
        }
      }
      return true;
    };
    auto isStrictBarCol = [&](int x) -> bool {
      for (const auto& img : samples) {
        if (img.cols != w || img.rows != h) continue;
        const int step = std::max(1, h / 64);
        bool allBlack = true, allWhite = true;
        for (int y = 0; y < h; y += step) {
          const cv::Vec3b& p = img.at<cv::Vec3b>(y, x);
          if (p[0] > 10 || p[1] > 10 || p[2] > 10) allBlack = false;
          if (p[0] < 246 || p[1] < 246 || p[2] < 246) allWhite = false;
          if (!allBlack && !allWhite) return false;
        }
      }
      return true;
    };

    const int maxTrimY = h / 3;
    const int maxTrimX = w / 3;
    while (y1 < maxTrimY && isStrictBarRow(y1)) ++y1;
    while (y2 > h - maxTrimY && isStrictBarRow(y2 - 1)) --y2;
    while (x1 < maxTrimX && isStrictBarCol(x1)) ++x1;
    while (x2 > w - maxTrimX && isStrictBarCol(x2 - 1)) --x2;
  }

  // 2. Apply extra safety edge zoom
  const float zoomPct = std::clamp(bc.extraZoomPct, 0.0f, 20.0f);
  if (zoomPct > 0.05f) {
    const int cw = x2 - x1;
    const int ch = y2 - y1;
    const int dx = static_cast<int>(std::round(cw * (zoomPct * 0.005f)));
    const int dy = static_cast<int>(std::round(ch * (zoomPct * 0.005f)));
    if (cw - 2 * dx >= 16 && ch - 2 * dy >= 16) {
      x1 += dx; x2 -= dx;
      y1 += dy; y2 -= dy;
    }
  }

  // 3. Center-crop to exact target aspect ratio
  const int cw = std::max(16, x2 - x1);
  const int ch = std::max(16, y2 - y1);
  const double dstAspect = static_cast<double>(targetW) / std::max(1, targetH);
  const double curAspect = static_cast<double>(cw) / std::max(1, ch);

  if (curAspect > dstAspect + 1e-4) {
    const int newW = std::max(16, static_cast<int>(std::round(ch * dstAspect)));
    const int trim = (cw - newW) / 2;
    x1 += trim;
    x2 = x1 + newW;
  } else if (curAspect < dstAspect - 1e-4) {
    const int newH = std::max(16, static_cast<int>(std::round(cw / dstAspect)));
    const int trim = (ch - newH) / 2;
    y1 += trim;
    y2 = y1 + newH;
  }

  x1 = std::clamp(x1, 0, w - 2);
  y1 = std::clamp(y1, 0, h - 2);
  x2 = std::clamp(x2, x1 + 2, w);
  y2 = std::clamp(y2, y1 + 2, h);
  return cv::Rect(x1, y1, x2 - x1, y2 - y1);
}

void applyLockedCropOnBgr(cv::Mat& bgr, const cv::Rect& cropRect, int targetW, int targetH) {
  const int w = bgr.cols;
  const int h = bgr.rows;
  cv::Rect r = cropRect & cv::Rect(0, 0, w, h);
  if (r.width < 16 || r.height < 16) r = cv::Rect(0, 0, w, h);
  if (r.x != 0 || r.y != 0 || r.width != w || r.height != h || w != targetW || h != targetH) {
    cv::Mat cropped = bgr(r);
    cv::Mat resized;
    cv::resize(cropped, resized, cv::Size(targetW, targetH), 0, 0, cv::INTER_LANCZOS4);
    bgr = resized;
  }
}

}  // namespace

cv::Size computeBorderCropOutputSize(int baseW, int baseH, const BorderCropConfig& bc) {
  if (!bc.enabled || bc.targetAspect == "original" || bc.targetAspect.empty()) {
    return cv::Size(baseW, baseH);
  }
  double targetRatio = static_cast<double>(baseW) / std::max(1, baseH);
  if (bc.targetAspect == "9:16") targetRatio = 9.0 / 16.0;
  else if (bc.targetAspect == "16:9") targetRatio = 16.0 / 9.0;
  else if (bc.targetAspect == "4:5") targetRatio = 4.0 / 5.0;
  else if (bc.targetAspect == "1:1") targetRatio = 1.0;
  else return cv::Size(baseW, baseH);

  const double curRatio = static_cast<double>(baseW) / std::max(1, baseH);
  int outW = baseW, outH = baseH;
  if (curRatio > targetRatio) {
    outH = baseH;
    outW = static_cast<int>(std::round(baseH * targetRatio));
  } else {
    outW = baseW;
    outH = static_cast<int>(std::round(baseW / targetRatio));
  }
  // Ensure even dimensions for yuv420p
  outW = std::max(16, outW & ~1);
  outH = std::max(16, outH & ~1);
  return cv::Size(outW, outH);
}

bool WatermarkConfig::hasRemovals() const {
  return std::any_of(removals.begin(), removals.end(), [](const RemoveRegion& r) { return r.enabled; });
}

bool WatermarkConfig::hasOverlays() const {
  return std::any_of(overlays.begin(), overlays.end(),
                     [](const OverlayItem& o) { return o.enabled && !o.imagePath.empty(); });
}

std::array<float, 4> defaultPresetRoi(const std::string& preset) {
  if (preset == "kling")    return {0.79f, 0.90f, 0.985f, 0.985f};
  if (preset == "veo")      return {0.84f, 0.91f, 0.985f, 0.985f};
  if (preset == "gemini")   return {0.77f, 0.885f, 0.96f, 0.975f};
  if (preset == "dola")     return {0.80f, 0.935f, 0.975f, 0.985f};
  if (preset == "runway")   return {0.80f, 0.91f, 0.985f, 0.985f};
  if (preset == "pika")     return {0.82f, 0.90f, 0.985f, 0.985f};
  if (preset == "luma")     return {0.80f, 0.02f, 0.985f, 0.10f};
  if (preset == "hailuo")   return {0.78f, 0.91f, 0.985f, 0.985f};
  if (preset == "pixverse") return {0.79f, 0.90f, 0.985f, 0.985f};
  if (preset == "vidu")     return {0.82f, 0.91f, 0.985f, 0.985f};
  if (preset == "dreamina") return {0.78f, 0.91f, 0.985f, 0.985f};
  if (preset == "wan")      return {0.80f, 0.91f, 0.985f, 0.985f};
  return {0.75f, 0.85f, 0.98f, 0.98f};  // custom
}

WatermarkConfig parseWatermarkConfig(const nlohmann::json& j) {
  WatermarkConfig cfg;
  if (j.contains("removals") && j["removals"].is_array()) {
    for (const auto& rj : j["removals"]) {
      RemoveRegion r;
      r.preset = rj.value("preset", std::string("kling"));
      r.method = rj.value("method", std::string("inpaint"));
      r.enabled = rj.value("enabled", true);
      r.x1 = rj.value("x1", 0.0f);
      r.y1 = rj.value("y1", 0.0f);
      r.x2 = rj.value("x2", 0.0f);
      r.y2 = rj.value("y2", 0.0f);
      r.strength = rj.value("strength", 1.0f);
      cfg.removals.push_back(r);
    }
  }
  if (j.contains("overlays") && j["overlays"].is_array()) {
    for (const auto& oj : j["overlays"]) {
      OverlayItem o;
      o.enabled = oj.value("enabled", true);
      o.imagePath = oj.value("image_path", std::string(""));
      o.opacity = oj.value("opacity", 0.85f);
      o.removeBg = oj.value("remove_bg", std::string("none"));
      o.bgTolerance = oj.value("bg_tolerance", 35.0f);
      o.blendMode = oj.value("blend_mode", std::string("normal"));
      o.mode = oj.value("mode", std::string("2d"));
      o.x = oj.value("x", 0.85f);
      o.y = oj.value("y", 0.85f);
      o.width = oj.value("width", 0.18f);
      o.height = oj.value("height", 0.0f);
      o.rotation = oj.value("rotation", 0.0f);
      o.rotX = oj.value("rot_x", 0.0f);
      o.rotY = oj.value("rot_y", 0.0f);
      o.rotZ = oj.value("rot_z", 0.0f);
      o.perspective = oj.value("perspective", 1.2f);
      if (oj.contains("quad") && oj["quad"].is_array() && oj["quad"].size() == 8) {
        for (size_t i = 0; i < 8; ++i) o.quad[i] = oj["quad"][i].get<float>();
      }
      o.motion = oj.value("motion", std::string("static"));
      o.motionSpeed = oj.value("motion_speed", 1.0f);
      o.driftEndX = oj.value("drift_end_x", 0.15f);
      o.driftEndY = oj.value("drift_end_y", 0.85f);
      o.floatAmpX = oj.value("float_amp_x", 0.0f);
      o.floatAmpY = oj.value("float_amp_y", 0.025f);
      o.cyclePeriodSec = oj.value("cycle_period_sec", 4.0f);
      cfg.overlays.push_back(o);
    }
  }
  if (j.contains("timestamp") && j["timestamp"].is_object()) {
    const auto& tj = j["timestamp"];
    cfg.timestamp.enabled = tj.value("enabled", false);
    cfg.timestamp.style = tj.value("style", std::string("cctv"));
    cfg.timestamp.startEpochSec = tj.value("start_epoch_sec", int64_t{1764547200});
    cfg.timestamp.format = tj.value("format", std::string("iso"));
    cfg.timestamp.prefixLabel = tj.value("prefix_label", std::string("CAM 01"));
    cfg.timestamp.showRecDot = tj.value("show_rec_dot", true);
    cfg.timestamp.x = tj.value("x", 0.04f);
    cfg.timestamp.y = tj.value("y", 0.06f);
    cfg.timestamp.scale = tj.value("scale", 1.0f);
    cfg.timestamp.opacity = tj.value("opacity", 0.92f);
    cfg.timestamp.colorHex = tj.value("color_hex", std::string("#FFFFFF"));
    cfg.timestamp.bgBox = tj.value("bg_box", true);
    cfg.timestamp.bgOpacity = tj.value("bg_opacity", 0.55f);
  }
  if (j.contains("realism") && j["realism"].is_object()) {
    const auto& rj = j["realism"];
    cfg.realism.enabled = rj.value("enabled", false);
    cfg.realism.preset = rj.value("preset", std::string("iphone_pov"));
    cfg.realism.shake = rj.value("shake", 0.35f);
    cfg.realism.shakeFreq = rj.value("shake_freq", 1.0f);
    cfg.realism.grain = rj.value("grain", 0.22f);
    cfg.realism.vignette = rj.value("vignette", 0.25f);
    cfg.realism.chromaAb = rj.value("chroma_ab", 0.15f);
    cfg.realism.exposureBreath = rj.value("exposure_breath", 0.15f);
    cfg.realism.warmth = rj.value("warmth", 0.0f);
  }
  if (j.contains("border_crop") && j["border_crop"].is_object()) {
    const auto& bj = j["border_crop"];
    cfg.borderCrop.enabled = bj.value("enabled", false);
    cfg.borderCrop.autoTrimBars = bj.value("auto_trim_bars", true);
    cfg.borderCrop.targetAspect = bj.value("target_aspect", std::string("original"));
    cfg.borderCrop.extraZoomPct = bj.value("extra_zoom_pct", 2.0f);
    cfg.borderCrop.flipHorizontal = bj.value("flip_horizontal", false);
    cfg.borderCrop.cleanMetadata = bj.value("clean_metadata", true);
  }
  if (j.contains("color_grade") && j["color_grade"].is_object()) {
    const auto& cj = j["color_grade"];
    cfg.colorGrade.enabled = cj.value("enabled", false);
    cfg.colorGrade.preset = cj.value("preset", std::string("natural"));
    cfg.colorGrade.brightness = cj.value("brightness", 0.0f);
    cfg.colorGrade.contrast = cj.value("contrast", 1.0f);
    cfg.colorGrade.saturation = cj.value("saturation", 1.0f);
    cfg.colorGrade.shadows = cj.value("shadows", 0.0f);
  }
  return cfg;
}

WatermarkConfig loadWatermarkConfigFile(const std::string& path) {
  std::ifstream f(path);
  if (!f) fail(ErrorCode::InputError, "cannot open watermark config file: '" + path + "'");
  nlohmann::json j;
  try {
    f >> j;
  } catch (const std::exception& e) {
    fail(ErrorCode::InvalidArgument, std::string("invalid watermark JSON: ") + e.what());
  }
  return parseWatermarkConfig(j);
}

cv::Mat videoFrameToBgr(const VideoFrame& f) {
  const int w = f.width();
  const int h = f.height();
  const int cw = (w + 1) / 2;
  const int ch = (h + 1) / 2;

  cv::Mat yuv(h + ch, w, CV_8UC1);
  f.y.copyTo(yuv(cv::Rect(0, 0, w, h)));
  // Pack U and V into I420 layout
  uint8_t* uvBase = yuv.ptr<uint8_t>(h);
  const size_t uBytes = static_cast<size_t>(cw) * static_cast<size_t>(ch);
  for (int r = 0; r < ch; ++r) {
    std::memcpy(uvBase + static_cast<size_t>(r) * cw, f.u.ptr<uint8_t>(r), static_cast<size_t>(cw));
  }
  uint8_t* vBase = uvBase + uBytes;
  for (int r = 0; r < ch; ++r) {
    std::memcpy(vBase + static_cast<size_t>(r) * cw, f.v.ptr<uint8_t>(r), static_cast<size_t>(cw));
  }
  cv::Mat bgr;
  cv::cvtColor(yuv, bgr, cv::COLOR_YUV2BGR_I420);
  return bgr;
}

void bgrToVideoFrame(const cv::Mat& bgr, VideoFrame& f) {
  const int w = bgr.cols;
  const int h = bgr.rows;
  f.allocate(w, h);
  cv::Mat yuv;
  cv::cvtColor(bgr, yuv, cv::COLOR_BGR2YUV_I420);
  yuv(cv::Rect(0, 0, w, h)).copyTo(f.y);

  const int cw = (w + 1) / 2;
  const int ch = (h + 1) / 2;
  const uint8_t* uvBase = yuv.ptr<uint8_t>(h);
  const size_t uBytes = static_cast<size_t>(cw) * static_cast<size_t>(ch);
  for (int r = 0; r < ch; ++r) {
    std::memcpy(f.u.ptr<uint8_t>(r), uvBase + static_cast<size_t>(r) * cw, static_cast<size_t>(cw));
  }
  const uint8_t* vBase = uvBase + uBytes;
  for (int r = 0; r < ch; ++r) {
    std::memcpy(f.v.ptr<uint8_t>(r), vBase + static_cast<size_t>(r) * cw, static_cast<size_t>(cw));
  }
}

WatermarkEngine::WatermarkEngine(const WatermarkConfig& cfg) : cfg_(cfg) {}

void WatermarkEngine::prepare(int inWidth, int inHeight, int outWidth, int outHeight, double fps, double durationSec) {
  inW_ = inWidth;
  inH_ = inHeight;
  outW_ = outWidth;
  outH_ = outHeight;
  fps_ = (fps > 0.1) ? fps : 30.0;
  durationSec_ = (durationSec > 0.05) ? durationSec : 10.0;
  staticMasks_.assign(cfg_.removals.size(), cv::Mat());
  preparedOverlays_.clear();

  for (const auto& item : cfg_.overlays) {
    if (!item.enabled || item.imagePath.empty()) continue;
    PreparedOverlay po;
    po.item = item;
    po.bgra = loadAndPrepareOverlayImage(item);
    preparedOverlays_.push_back(std::move(po));
  }
}

void WatermarkEngine::estimateStaticMasks(const std::vector<cv::Mat>& sampleFramesBgr) {
  if (sampleFramesBgr.empty()) return;
  for (size_t i = 0; i < cfg_.removals.size(); ++i) {
    const auto& r = cfg_.removals[i];
    if (!r.enabled || r.method == "delogo" || r.method == "inpaint_box") continue;
    if (r.preset != "gemini" && r.preset != "veo" && r.preset != "kling") continue;

    const cv::Rect roi = resolveRoi(inW_, inH_, r);
    const int ksize = std::max(21, static_cast<int>(std::min(roi.width, roi.height) * 0.6) | 1);

    std::vector<cv::Mat> diffs;
    diffs.reserve(sampleFramesBgr.size());
    for (const auto& frame : sampleFramesBgr) {
      if (frame.cols != inW_ || frame.rows != inH_) continue;
      cv::Mat gray;
      cv::cvtColor(frame(roi), gray, cv::COLOR_BGR2GRAY);
      diffs.push_back(computeLocalBgDiff(gray, ksize));
    }
    if (diffs.empty()) continue;

    // Pixel-wise median across sampled frames isolates static watermark logo
    cv::Mat medianDiff(roi.height, roi.width, CV_8UC1);
    std::vector<uint8_t> vals(diffs.size());
    const size_t mid = diffs.size() / 2;
    for (int y = 0; y < roi.height; ++y) {
      uint8_t* outRow = medianDiff.ptr<uint8_t>(y);
      for (int x = 0; x < roi.width; ++x) {
        for (size_t k = 0; k < diffs.size(); ++k) {
          vals[k] = diffs[k].at<uint8_t>(y, x);
        }
        std::nth_element(vals.begin(), vals.begin() + static_cast<ptrdiff_t>(mid), vals.end());
        outRow[x] = vals[mid];
      }
    }
    cv::Mat mask;
    cv::threshold(medianDiff, mask, 6.0, 255, cv::THRESH_BINARY);
    cv::Mat kd = cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(5, 5));
    cv::dilate(mask, mask, kd, cv::Point(-1, -1), 1);
    if (cv::countNonZero(mask) > 0) {
      staticMasks_[i] = mask;
    }
  }
}

void WatermarkEngine::applyRemovalsBgr(cv::Mat& bgr) const {
  for (size_t i = 0; i < cfg_.removals.size(); ++i) {
    const auto& r = cfg_.removals[i];
    if (!r.enabled) continue;
    const cv::Rect roi = resolveRoi(bgr.cols, bgr.rows, r);
    if (r.method == "delogo") {
      delogoRect(bgr, roi);
    } else {
      const cv::Mat empty;
      inpaintRegion(bgr, roi, r, i < staticMasks_.size() ? staticMasks_[i] : empty);
    }
  }
}

void WatermarkEngine::applyRemovalsFrame(VideoFrame& frame) const {
  if (!cfg_.hasRemovals()) return;
  cv::Mat bgr = videoFrameToBgr(frame);
  applyRemovalsBgr(bgr);
  bgrToVideoFrame(bgr, frame);
}

void WatermarkEngine::computeStaticBorderCrop(const std::vector<cv::Mat>& sampleFramesBgr) {
  if (!cfg_.borderCrop.enabled) {
    hasLockedCrop_ = false;
    return;
  }
  const int baseW = sampleFramesBgr.empty() ? outW_ : sampleFramesBgr.front().cols;
  const int baseH = sampleFramesBgr.empty() ? outH_ : sampleFramesBgr.front().rows;
  lockedCropRect_ = computeStaticCropRectFromBgr(baseW, baseH, cfg_.borderCrop, outW_, outH_, sampleFramesBgr);
  hasLockedCrop_ = true;
}

void WatermarkEngine::applyOverlaysBgr(cv::Mat& bgr, int64_t frameIndex, double timeSec) const {
  if (cfg_.borderCrop.flipHorizontal) {
    cv::flip(bgr, bgr, 1);
  }
  if (cfg_.borderCrop.enabled) {
    const cv::Rect cropR = hasLockedCrop_
                               ? lockedCropRect_
                               : computeStaticCropRectFromBgr(bgr.cols, bgr.rows, cfg_.borderCrop, outW_, outH_, {});
    applyLockedCropOnBgr(bgr, cropR, outW_, outH_);
  }
  if (cfg_.colorGrade.enabled) {
    applyColorGradeOnBgr(bgr, cfg_.colorGrade);
  }
  if (cfg_.realism.enabled) {
    applyRealismOnBgr(bgr, cfg_.realism, frameIndex, timeSec);
  }
  for (const auto& po : preparedOverlays_) {
    const auto quad = computeOverlayQuadPx(po.item, po.bgra.size(), bgr.cols, bgr.rows, timeSec, durationSec_);
    compositeWarpedOverlay(bgr, po.bgra, quad, po.item.opacity, po.item.blendMode);
  }
  if (cfg_.timestamp.enabled) {
    drawTimestampOnBgr(bgr, cfg_.timestamp, timeSec);
  }
}

void WatermarkEngine::applyOverlaysFrame(VideoFrame& frame, int64_t frameIndex, double timeSec) const {
  if (preparedOverlays_.empty() && !cfg_.timestamp.enabled && !cfg_.realism.enabled && !cfg_.borderCrop.enabled &&
      !cfg_.borderCrop.flipHorizontal && !cfg_.colorGrade.enabled) return;
  cv::Mat bgr = videoFrameToBgr(frame);
  applyOverlaysBgr(bgr, frameIndex, timeSec);
  bgrToVideoFrame(bgr, frame);
}

}  // namespace vu
