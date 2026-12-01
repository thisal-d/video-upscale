#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "local_server.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <regex>
#include <sstream>
#include <unordered_map>

#include <nlohmann/json.hpp>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace vu_ui {

namespace {

std::wstring utf8ToWide(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring out(static_cast<size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
  return out;
}

std::string wideToUtf8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
  return out;
}

std::string urlDecode(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size()) {
      int v = 0;
      if (std::sscanf(s.substr(i + 1, 2).c_str(), "%x", &v) == 1) {
        out.push_back(static_cast<char>(v));
        i += 2;
        continue;
      }
    } else if (s[i] == '+') {
      out.push_back(' ');
      continue;
    }
    out.push_back(s[i]);
  }
  return out;
}

std::string urlEncode(const std::string& s) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  out.reserve(s.size() * 2);
  for (unsigned char c : s) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(hex[(c >> 4) & 0xF]);
      out.push_back(hex[c & 0xF]);
    }
  }
  return out;
}

std::string getQueryParam(const std::string& query, const std::string& key) {
  size_t pos = 0;
  while (pos < query.size()) {
    size_t amp = query.find('&', pos);
    if (amp == std::string::npos) amp = query.size();
    std::string pair = query.substr(pos, amp - pos);
    size_t eq = pair.find('=');
    if (eq != std::string::npos && pair.substr(0, eq) == key) {
      return urlDecode(pair.substr(eq + 1));
    }
    pos = amp + 1;
  }
  return {};
}

std::string mimeForExt(const std::string& extLower) {
  if (extLower == ".html" || extLower == ".htm") return "text/html; charset=utf-8";
  if (extLower == ".css") return "text/css; charset=utf-8";
  if (extLower == ".js") return "application/javascript; charset=utf-8";
  if (extLower == ".json") return "application/json; charset=utf-8";
  if (extLower == ".svg") return "image/svg+xml";
  if (extLower == ".png") return "image/png";
  if (extLower == ".jpg" || extLower == ".jpeg") return "image/jpeg";
  if (extLower == ".webp") return "image/webp";
  if (extLower == ".ico") return "image/x-icon";
  if (extLower == ".mp4" || extLower == ".m4v") return "video/mp4";
  if (extLower == ".webm") return "video/webm";
  if (extLower == ".mov") return "video/quicktime";
  if (extLower == ".mkv") return "video/x-matroska";
  if (extLower == ".avi") return "video/x-msvideo";
  return "application/octet-stream";
}

bool sendAll(SOCKET s, const char* data, size_t len) {
  size_t sent = 0;
  while (sent < len) {
    int n = send(s, data + sent, static_cast<int>(std::min<size_t>(len - sent, 65536)), 0);
    if (n <= 0) return false;
    sent += static_cast<size_t>(n);
  }
  return true;
}

void sendResponse(SOCKET s, int code, const std::string& status, const std::string& contentType,
                  const std::string& body) {
  std::ostringstream hdr;
  hdr << "HTTP/1.1 " << code << " " << status << "\r\n"
      << "Content-Type: " << contentType << "\r\n"
      << "Content-Length: " << body.size() << "\r\n"
      << "Cache-Control: no-store\r\n"
      << "Access-Control-Allow-Origin: *\r\n"
      << "Connection: close\r\n\r\n";
  const std::string h = hdr.str();
  sendAll(s, h.data(), h.size());
  if (!body.empty()) sendAll(s, body.data(), body.size());
}

void sendJson(SOCKET s, int code, const json& j) {
  sendResponse(s, code, code == 200 ? "OK" : "Error", "application/json; charset=utf-8", j.dump());
}

void streamFile(SOCKET s, const fs::path& filePath, const std::string& rangeHeader) {
  std::error_code ec;
  if (!fs::is_regular_file(filePath, ec)) {
    sendResponse(s, 404, "Not Found", "text/plain", "File not found");
    return;
  }
  const uint64_t totalSize = fs::file_size(filePath, ec);
  std::string ext = filePath.extension().string();
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  const std::string mime = mimeForExt(ext);

  uint64_t start = 0;
  uint64_t end = totalSize > 0 ? totalSize - 1 : 0;
  bool isPartial = false;

  if (!rangeHeader.empty() && rangeHeader.rfind("bytes=", 0) == 0 && totalSize > 0) {
    std::string spec = rangeHeader.substr(6);
    size_t dash = spec.find('-');
    if (dash != std::string::npos) {
      std::string a = spec.substr(0, dash);
      std::string b = spec.substr(dash + 1);
      try {
        if (!a.empty()) start = std::stoull(a);
        if (!b.empty()) end = std::stoull(b);
        if (end >= totalSize) end = totalSize - 1;
        if (start <= end) isPartial = true;
      } catch (...) {}
    }
  }

  std::ifstream f(filePath, std::ios::binary);
  if (!f) {
    sendResponse(s, 500, "Internal Server Error", "text/plain", "Cannot open file");
    return;
  }

  const uint64_t contentLen = (totalSize == 0) ? 0 : (end - start + 1);
  std::ostringstream hdr;
  if (isPartial) {
    hdr << "HTTP/1.1 206 Partial Content\r\n"
        << "Content-Range: bytes " << start << "-" << end << "/" << totalSize << "\r\n";
  } else {
    hdr << "HTTP/1.1 200 OK\r\n";
  }
  hdr << "Content-Type: " << mime << "\r\n"
      << "Content-Length: " << contentLen << "\r\n"
      << "Accept-Ranges: bytes\r\n"
      << "Access-Control-Allow-Origin: *\r\n"
      << "Connection: close\r\n\r\n";
  const std::string h = hdr.str();
  if (!sendAll(s, h.data(), h.size())) return;

  if (contentLen == 0) return;
  f.seekg(static_cast<std::streamoff>(start));
  std::vector<char> buf(65536);
  uint64_t remaining = contentLen;
  while (remaining > 0 && f) {
    const size_t chunk = static_cast<size_t>(std::min<uint64_t>(remaining, buf.size()));
    f.read(buf.data(), static_cast<std::streamsize>(chunk));
    const auto got = static_cast<size_t>(f.gcount());
    if (got == 0) break;
    if (!sendAll(s, buf.data(), got)) break;
    remaining -= got;
  }
}

std::wstring quoteArg(const std::wstring& arg) {
  if (arg.empty()) return L"\"\"";
  if (arg.find_first_of(L" \t\"") == std::wstring::npos) return arg;
  std::wstring out = L"\"";
  for (wchar_t c : arg) {
    if (c == L'"') out += L"\\\"";
    else out += c;
  }
  out += L"\"";
  return out;
}

std::wstring buildCmdLine(const fs::path& exe, const std::vector<std::string>& args) {
  std::wstring cmd = quoteArg(exe.wstring());
  for (const auto& a : args) {
    cmd += L" ";
    cmd += quoteArg(utf8ToWide(a));
  }
  return cmd;
}

// Runs a child process with CREATE_NO_WINDOW and captures combined stdout+stderr.
int runChildProcess(const fs::path& exe, const std::vector<std::string>& args,
                    std::string* outCombined,
                    std::mutex* procMutex, HANDLE* procHandleSlot,
                    std::function<void(const std::string&)> onLine = nullptr) {
  SECURITY_ATTRIBUTES sa{};
  sa.nLength = sizeof(sa);
  sa.bInheritHandle = TRUE;

  HANDLE hRead = nullptr, hWrite = nullptr;
  if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return -1;
  SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  si.hStdOutput = hWrite;
  si.hStdError = hWrite;
  si.hStdInput = nullptr;

  PROCESS_INFORMATION pi{};
  std::wstring cmdLine = buildCmdLine(exe, args);
  std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
  cmdBuf.push_back(L'\0');

  BOOL ok = CreateProcessW(exe.wstring().c_str(), cmdBuf.data(), nullptr, nullptr, TRUE,
                           CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  CloseHandle(hWrite);
  if (!ok) {
    CloseHandle(hRead);
    return -2;
  }

  if (procMutex && procHandleSlot) {
    std::lock_guard lk(*procMutex);
    *procHandleSlot = pi.hProcess;
  }

  std::string accum;
  std::string lineBuf;
  char buf[4096];
  DWORD bytesRead = 0;
  while (ReadFile(hRead, buf, sizeof(buf), &bytesRead, nullptr) && bytesRead > 0) {
    if (outCombined) outCombined->append(buf, bytesRead);
    if (onLine) {
      for (DWORD i = 0; i < bytesRead; ++i) {
        char ch = buf[i];
        if (ch == '\r' || ch == '\n') {
          if (!lineBuf.empty()) {
            onLine(lineBuf);
            lineBuf.clear();
          }
        } else {
          lineBuf.push_back(ch);
        }
      }
    }
  }
  if (onLine && !lineBuf.empty()) onLine(lineBuf);

  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD exitCode = 1;
  GetExitCodeProcess(pi.hProcess, &exitCode);

  if (procMutex && procHandleSlot) {
    std::lock_guard lk(*procMutex);
    if (*procHandleSlot == pi.hProcess) *procHandleSlot = nullptr;
  }

  CloseHandle(hRead);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return static_cast<int>(exitCode);
}

std::vector<std::string> pickFilesDialog(HWND owner, const wchar_t* filter, bool multiSelect) {
  std::vector<std::string> result;
  std::vector<wchar_t> fileBuf(65536, L'\0');
  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner = owner;
  ofn.lpstrFilter = filter;
  ofn.lpstrFile = fileBuf.data();
  ofn.nMaxFile = static_cast<DWORD>(fileBuf.size());
  ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
  if (multiSelect) ofn.Flags |= OFN_ALLOWMULTISELECT;

  if (GetOpenFileNameW(&ofn)) {
    const wchar_t* p = fileBuf.data();
    std::wstring first = p;
    p += first.size() + 1;
    if (*p == L'\0') {
      result.push_back(wideToUtf8(first));
    } else {
      fs::path dir(first);
      while (*p != L'\0') {
        std::wstring name = p;
        result.push_back(wideToUtf8((dir / name).wstring()));
        p += name.size() + 1;
      }
    }
  }
  return result;
}

std::string pickFolderDialog(HWND owner) {
  std::string result;
  HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  IFileOpenDialog* dlg = nullptr;
  if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg)))) {
    DWORD opts = 0;
    if (SUCCEEDED(dlg->GetOptions(&opts))) {
      dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    }
    if (SUCCEEDED(dlg->Show(owner))) {
      IShellItem* item = nullptr;
      if (SUCCEEDED(dlg->GetResult(&item))) {
        PWSTR pszPath = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &pszPath))) {
          result = wideToUtf8(pszPath);
          CoTaskMemFree(pszPath);
        }
        item->Release();
      }
    }
    dlg->Release();
  }
  if (SUCCEEDED(hr)) CoUninitialize();
  return result;
}

std::string defaultOutputFolder() {
  PWSTR videosPath = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &videosPath))) {
    fs::path p = fs::path(videosPath) / L"VideoUpscale_Output";
    CoTaskMemFree(videosPath);
    return wideToUtf8(p.wstring());
  }
  return "VideoUpscale_Output";
}

}  // namespace

LocalServer::LocalServer() {
  WSADATA wsa{};
  WSAStartup(MAKEWORD(2, 2), &wsa);
}

LocalServer::~LocalServer() {
  stop();
  WSACleanup();
}

uint16_t LocalServer::start(const fs::path& appDir, const fs::path& webRoot, const fs::path& cliExe, HWND mainHwnd) {
  appDir_ = appDir;
  webRoot_ = webRoot;
  cliExe_ = cliExe;
  mainHwnd_ = mainHwnd;

  wchar_t tmpBuf[MAX_PATH];
  GetTempPathW(MAX_PATH, tmpBuf);
  tempDir_ = fs::path(tmpBuf) / L"VideoUpscaleStudio_Session";
  std::error_code ec;
  fs::create_directories(tempDir_, ec);

  SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (s == INVALID_SOCKET) return 0;

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;  // ephemeral

  if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
    closesocket(s);
    return 0;
  }
  int addrLen = sizeof(addr);
  if (getsockname(s, reinterpret_cast<sockaddr*>(&addr), &addrLen) == SOCKET_ERROR) {
    closesocket(s);
    return 0;
  }
  if (listen(s, SOMAXCONN) == SOCKET_ERROR) {
    closesocket(s);
    return 0;
  }

  listenSock_ = static_cast<uintptr_t>(s);
  port_ = ntohs(addr.sin_port);
  running_.store(true);
  acceptThread_ = std::thread(&LocalServer::acceptLoop, this);
  return port_;
}

void LocalServer::stop() {
  running_.store(false);
  jobCancelFlag_.store(true);
  {
    std::lock_guard lk(previewMutex_);
    if (activePreviewProc_) TerminateProcess(activePreviewProc_, 1);
  }
  {
    std::lock_guard lk(jobMutex_);
    if (activeJobProc_) TerminateProcess(activeJobProc_, 1);
  }
  if (listenSock_ != ~static_cast<uintptr_t>(0)) {
    closesocket(static_cast<SOCKET>(listenSock_));
    listenSock_ = ~static_cast<uintptr_t>(0);
  }
  if (acceptThread_.joinable()) acceptThread_.join();
  if (jobThread_.joinable()) jobThread_.join();
}

void LocalServer::acceptLoop() {
  while (running_.load()) {
    SOCKET client = accept(static_cast<SOCKET>(listenSock_), nullptr, nullptr);
    if (client == INVALID_SOCKET) {
      if (!running_.load()) break;
      continue;
    }
    std::thread(&LocalServer::handleClient, this, static_cast<uintptr_t>(client)).detach();
  }
}

void LocalServer::appendLog(const std::string& line) {
  std::lock_guard lk(jobMutex_);
  jobState_.logs.push_back(line);
  if (jobState_.logs.size() > 500) {
    jobState_.logs.erase(jobState_.logs.begin(), jobState_.logs.begin() + 100);
  }
}

void LocalServer::handleClient(uintptr_t rawSock) {
  SOCKET s = static_cast<SOCKET>(rawSock);
  DWORD timeoutMs = 15000;
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

  std::string req;
  req.reserve(4096);
  char buf[8192];
  size_t headerEnd = std::string::npos;
  size_t contentLength = 0;

  while (true) {
    int n = recv(s, buf, sizeof(buf), 0);
    if (n <= 0) break;
    req.append(buf, static_cast<size_t>(n));
    if (headerEnd == std::string::npos) {
      headerEnd = req.find("\r\n\r\n");
      if (headerEnd != std::string::npos) {
        std::string hdrs = req.substr(0, headerEnd);
        std::string lower = hdrs;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        size_t clPos = lower.find("content-length:");
        if (clPos != std::string::npos) {
          size_t lineEnd = lower.find("\r\n", clPos);
          try {
            contentLength = std::stoull(lower.substr(clPos + 15, lineEnd - (clPos + 15)));
          } catch (...) {}
        }
      }
    }
    if (headerEnd != std::string::npos && req.size() >= headerEnd + 4 + contentLength) break;
    if (req.size() > 64 * 1024 * 1024) break;  // 64MB cap
  }

  if (headerEnd == std::string::npos) {
    closesocket(s);
    return;
  }

  std::string head = req.substr(0, headerEnd);
  std::string body = req.substr(headerEnd + 4, contentLength);
  std::istringstream hs(head);
  std::string method, target, version;
  hs >> method >> target >> version;

  std::unordered_map<std::string, std::string> headers;
  std::string line;
  std::getline(hs, line);
  while (std::getline(hs, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    size_t col = line.find(':');
    if (col != std::string::npos) {
      std::string k = line.substr(0, col);
      std::string v = line.substr(col + 1);
      std::transform(k.begin(), k.end(), k.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
      while (!v.empty() && v.front() == ' ') v.erase(v.begin());
      headers[k] = v;
    }
  }

  if (method == "OPTIONS") {
    sendResponse(s, 204, "No Content", "text/plain", "");
    closesocket(s);
    return;
  }

  std::string path = target;
  std::string query;
  size_t qpos = target.find('?');
  if (qpos != std::string::npos) {
    path = target.substr(0, qpos);
    query = target.substr(qpos + 1);
  }

  try {
    if (method == "GET" && path == "/api/info") {
      json j = {
          {"version", "0.2.0"},
          {"cli_found", fs::is_regular_file(cliExe_)},
          {"cli_path", wideToUtf8(cliExe_.wstring())},
          {"default_output_dir", defaultOutputFolder()},
      };
      sendJson(s, 200, j);
    } else if (method == "GET" && (path == "/api/video" || path == "/api/file")) {
      std::string fp = getQueryParam(query, "path");
      if (fp.empty()) {
        sendJson(s, 400, {{"error", "missing path"}});
      } else {
        streamFile(s, fs::path(utf8ToWide(fp)), headers["range"]);
      }
    } else if (method == "POST" && path == "/api/pick-videos") {
      auto files = pickFilesDialog(
          mainHwnd_,
          L"Video Files (*.mp4;*.mkv;*.mov;*.avi;*.webm;*.m4v)\0*.mp4;*.mkv;*.mov;*.avi;*.webm;*.m4v\0All Files (*.*)\0*.*\0",
          true);
      sendJson(s, 200, {{"files", files}});
    } else if (method == "POST" && path == "/api/pick-image") {
      auto files = pickFilesDialog(
          mainHwnd_,
          L"Image Files (*.png;*.jpg;*.jpeg;*.svg;*.ico;*.webp;*.bmp)\0*.png;*.jpg;*.jpeg;*.svg;*.ico;*.webp;*.bmp\0All Files (*.*)\0*.*\0",
          false);
      sendJson(s, 200, {{"file", files.empty() ? "" : files[0]}});
    } else if (method == "POST" && path == "/api/pick-folder") {
      std::string folder = pickFolderDialog(mainHwnd_);
      sendJson(s, 200, {{"folder", folder}});
    } else if (method == "POST" && path == "/api/open-folder") {
      auto j = json::parse(body);
      std::string folder = j.value("folder", std::string(""));
      if (!folder.empty()) {
        fs::path p(utf8ToWide(folder));
        std::error_code ec;
        fs::create_directories(p, ec);
        ShellExecuteW(mainHwnd_, L"open", p.wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      }
      sendJson(s, 200, {{"ok", true}});
    } else if (method == "POST" && path == "/api/upload-overlay") {
      static std::atomic<uint64_t> ovCounter{1};
      const uint64_t id = ovCounter.fetch_add(1);
      fs::path outPng = tempDir_ / (L"overlay_" + std::to_wstring(id) + L".png");
      std::ofstream out(outPng, std::ios::binary);
      out.write(body.data(), static_cast<std::streamsize>(body.size()));
      out.close();
      std::string utf8Path = wideToUtf8(outPng.wstring());
      sendJson(s, 200, {{"ok", true}, {"path", utf8Path}, {"url", "/api/file?path=" + urlEncode(utf8Path)}});
    } else if (method == "POST" && path == "/api/probe") {
      auto j = json::parse(body);
      std::string video = j.value("video", std::string(""));
      if (video.empty()) {
        sendJson(s, 400, {{"error", "missing video"}});
      } else {
        std::string out;
        int rc = runChildProcess(cliExe_, {"probe", video, "--json", "-q"}, &out, nullptr, nullptr);
        if (rc != 0) {
          sendJson(s, 500, {{"error", "probe failed: " + out}});
        } else {
          auto parsed = json::parse(out);
          parsed["video_url"] = "/api/video?path=" + urlEncode(video);
          sendJson(s, 200, parsed);
        }
      }
    } else if (method == "POST" && path == "/api/preview") {
      auto t0 = std::chrono::steady_clock::now();
      auto j = json::parse(body);
      const uint64_t seq = previewSeq_.fetch_add(1) + 1;

      // Cancel any older in-flight preview immediately
      {
        std::lock_guard lk(previewMutex_);
        if (activePreviewProc_) {
          TerminateProcess(activePreviewProc_, 1);
        }
      }

      std::string video = j.value("video", std::string(""));
      int frame = j.value("frame", 0);
      int scale = j.value("scale", 1);
      std::string upscaler = j.value("upscaler", std::string("mfsr"));
      bool progressive = j.value("progressive", false);
      std::string denoise = j.value("denoise", std::string("auto"));
      std::string deblock = j.value("deblock", std::string("auto"));
      double sharpen = j.value("sharpen", 0.0);
      bool halo = j.value("halo", true);

      fs::path wmPath = tempDir_ / (L"wm_prev_" + std::to_wstring(seq) + L".json");
      fs::path beforePng = tempDir_ / (L"prev_before_" + std::to_wstring(seq) + L".png");
      fs::path afterPng = tempDir_ / (L"prev_after_" + std::to_wstring(seq) + L".png");

      std::vector<std::string> args = {
          "preview", video,
          "--frame", std::to_string(frame),
          "--output", wideToUtf8(afterPng.wstring()),
          "--orig-output", wideToUtf8(beforePng.wstring()),
          "--scale", std::to_string(scale),
          "--upscaler", upscaler,
          "--denoise", denoise,
          "--deblock", deblock,
          "--sharpen", std::to_string(sharpen),
          "-q",
      };
      if (progressive) args.push_back("--progressive");
      if (!halo) args.push_back("--no-halo");
      if (j.contains("watermark_config")) {
        std::ofstream wf(wmPath);
        wf << j["watermark_config"].dump();
        wf.close();
        args.push_back("--wm-config");
        args.push_back(wideToUtf8(wmPath.wstring()));
      }

      std::string out;
      int rc = runChildProcess(cliExe_, args, &out, &previewMutex_, &activePreviewProc_);
      std::error_code ec;
      fs::remove(wmPath, ec);

      if (seq != previewSeq_.load()) {
        // A newer preview superseded this one
        fs::remove(beforePng, ec);
        fs::remove(afterPng, ec);
        sendJson(s, 200, {{"ok", false}, {"superseded", true}});
      } else if (rc != 0) {
        sendJson(s, 500, {{"ok", false}, {"error", out}});
      } else {
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        std::string bPath = wideToUtf8(beforePng.wstring());
        std::string aPath = wideToUtf8(afterPng.wstring());
        sendJson(s, 200, {
            {"ok", true},
            {"before_url", "/api/file?path=" + urlEncode(bPath)},
            {"after_url", "/api/file?path=" + urlEncode(aPath)},
            {"elapsed_ms", ms},
            {"frame", frame},
        });
      }
    } else if (method == "POST" && path == "/api/preview-clip") {
      auto t0 = std::chrono::steady_clock::now();
      auto j = json::parse(body);
      const uint64_t seq = previewSeq_.fetch_add(1) + 1;
      {
        std::lock_guard lk(previewMutex_);
        if (activePreviewProc_) TerminateProcess(activePreviewProc_, 1);
      }

      std::string video = j.value("video", std::string(""));
      int scale = j.value("scale", 1);
      std::string upscaler = j.value("upscaler", std::string("mfsr"));
      bool progressive = j.value("progressive", false);
      std::string denoise = j.value("denoise", std::string("auto"));
      std::string deblock = j.value("deblock", std::string("auto"));
      double sharpen = j.value("sharpen", 0.0);
      bool halo = j.value("halo", true);
      int maxFrames = j.value("max_frames", 240);
      int ramGb = j.value("ram_gb", 8);

      fs::path wmPath = tempDir_ / (L"wm_clip_" + std::to_wstring(seq) + L".json");
      fs::path clipMp4 = tempDir_ / (L"prev_clip_" + std::to_wstring(seq) + L".mp4");

      std::vector<std::string> args = {
          "upscale", video,
          "--output", wideToUtf8(clipMp4.wstring()),
          "--scale", std::to_string(scale),
          "--codec", "libx264",
          "--crf", "22",
          "--enc-preset", "ultrafast",
          "--ram-gb", std::to_string(ramGb),
          "--max-frames", std::to_string(maxFrames),
          "--no-validate",
          "--overwrite",
          "-q",
      };
      if (scale > 1) {
        args.push_back("--upscaler"); args.push_back(upscaler);
        args.push_back("--denoise"); args.push_back(denoise);
        args.push_back("--deblock"); args.push_back(deblock);
        args.push_back("--sharpen"); args.push_back(std::to_string(sharpen));
        if (progressive) args.push_back("--progressive");
        if (!halo) args.push_back("--no-halo");
      }
      if (j.contains("watermark_config")) {
        std::ofstream wf(wmPath);
        wf << j["watermark_config"].dump();
        wf.close();
        args.push_back("--wm-config");
        args.push_back(wideToUtf8(wmPath.wstring()));
      }

      std::string out;
      int rc = runChildProcess(cliExe_, args, &out, &previewMutex_, &activePreviewProc_);
      std::error_code ec;
      fs::remove(wmPath, ec);

      if (seq != previewSeq_.load()) {
        fs::remove(clipMp4, ec);
        sendJson(s, 200, {{"ok", false}, {"superseded", true}});
      } else if (rc != 0) {
        sendJson(s, 500, {{"ok", false}, {"error", out}});
      } else {
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        std::string cPath = wideToUtf8(clipMp4.wstring());
        sendJson(s, 200, {
            {"ok", true},
            {"clip_url", "/api/video?path=" + urlEncode(cPath)},
            {"elapsed_ms", ms},
        });
      }
    } else if (method == "POST" && path == "/api/jobs/start") {
      bool alreadyRunning = false;
      {
        std::lock_guard lk(jobMutex_);
        alreadyRunning = jobState_.running;
      }
      if (alreadyRunning) {
        sendJson(s, 409, {{"error", "A batch job is already running"}});
      } else {
        if (jobThread_.joinable()) jobThread_.join();
        jobCancelFlag_.store(false);
        {
          std::lock_guard lk(jobMutex_);
          jobState_ = JobState{};
          jobState_.running = true;
          jobState_.statusText = "Starting batch...";
        }
        jobThread_ = std::thread(&LocalServer::runBatchJobs, this, body);
        sendJson(s, 200, {{"ok", true}});
      }
    } else if (method == "GET" && path == "/api/jobs/status") {
      std::lock_guard lk(jobMutex_);
      sendJson(s, 200, {
          {"running", jobState_.running},
          {"cancelled", jobState_.cancelled},
          {"overall_pct", jobState_.overallPct},
          {"job_pct", jobState_.jobPct},
          {"current_job", jobState_.currentJob},
          {"total_jobs", jobState_.totalJobs},
          {"fps", jobState_.fps},
          {"status_text", jobState_.statusText},
          {"error", jobState_.error},
          {"logs", jobState_.logs},
          {"outputs", jobState_.outputs},
      });
    } else if (method == "POST" && path == "/api/jobs/cancel") {
      jobCancelFlag_.store(true);
      std::lock_guard lk(jobMutex_);
      if (activeJobProc_) TerminateProcess(activeJobProc_, 1);
      jobState_.cancelled = true;
      jobState_.statusText = "Cancelling...";
      sendJson(s, 200, {{"ok", true}});
    } else if (method == "GET") {
      // Static web UI files
      std::string rel = (path == "/" || path.empty()) ? "index.html" : path.substr(1);
      if (rel.find("..") != std::string::npos) {
        sendResponse(s, 403, "Forbidden", "text/plain", "Forbidden");
      } else {
        fs::path file = webRoot_ / utf8ToWide(rel);
        streamFile(s, file, headers["range"]);
      }
    } else {
      sendResponse(s, 404, "Not Found", "text/plain", "Not Found");
    }
  } catch (const std::exception& e) {
    sendJson(s, 500, {{"error", e.what()}});
  }

  closesocket(s);
}

void LocalServer::runBatchJobs(std::string payloadJson) {
  try {
    auto req = json::parse(payloadJson);
    auto inputs = req.at("inputs").get<std::vector<std::string>>();
    std::string outDirStr = req.value("output_dir", defaultOutputFolder());
    fs::path outDir(utf8ToWide(outDirStr));
    std::error_code ec;
    fs::create_directories(outDir, ec);

    bool wmOnly = req.value("watermark_only", false);
    bool saveClean = req.value("save_clean", false);
    auto scales = req.value("scales", std::vector<int>{2});
    auto algos = req.value("algorithms", std::vector<std::string>{"mfsr"});
    bool progressive = req.value("progressive", false);
    bool preview24 = req.value("preview_24", false);
    std::string preset = req.value("preset", std::string("quality"));
    std::string denoise = req.value("denoise", std::string("auto"));
    std::string deblock = req.value("deblock", std::string("auto"));
    double sharpen = req.value("sharpen", 0.2);
    bool halo = req.value("halo", true);
    std::string codec = req.value("codec", std::string("libx264"));
    int crf = req.value("crf", 16);
    std::string encPreset = req.value("enc_preset", std::string("slow"));
    bool copyAudio = req.value("copy_audio", true);
    std::string backend = req.value("backend", std::string("auto"));
    int ramGb = req.value("ram_gb", 8);
    bool overwrite = req.value("overwrite", true);
    json wmCfg = req.value("watermark_config", json::object());

    // Build flat job list
    struct Task {
      std::string input;
      fs::path output;
      int scale;
      std::string algo;
      std::string label;
      json wm;
    };
    std::vector<Task> tasks;

    for (const auto& inp : inputs) {
      fs::path ip(utf8ToWide(inp));
      std::string stem = wideToUtf8(ip.stem().wstring());

      if (wmOnly) {
        fs::path outP = outDir / utf8ToWide(stem + "_wm_processed.mp4");
        tasks.push_back({inp, outP, 1, "passthrough", stem + " [1x Watermark]", wmCfg});
      } else {
        if (saveClean) {
          fs::path cleanP = outDir / utf8ToWide(stem + "_cleaned_1x.mp4");
          tasks.push_back({inp, cleanP, 1, "passthrough", stem + " [1x Cleaned]", wmCfg});
        }
        for (int sc : scales) {
          for (const auto& algo : algos) {
            std::string suffix = "_" + std::to_string(sc) + "x_" + algo;
            if (preview24) suffix += "_preview";
            fs::path outP = outDir / utf8ToWide(stem + suffix + ".mp4");
            tasks.push_back({inp, outP, sc, algo, stem + " [" + std::to_string(sc) + "x " + algo + "]", wmCfg});
          }
        }
      }
    }

    const int total = static_cast<int>(tasks.size());
    {
      std::lock_guard lk(jobMutex_);
      jobState_.totalJobs = total;
      jobState_.statusText = "Running " + std::to_string(total) + " job(s)...";
    }
    appendLog("[Batch] Starting " + std::to_string(total) + " job(s) -> " + outDirStr);

    std::regex pctRe(R"(frame\s+(\d+)/(\d+)\s+\(\s*([0-9.]+)%\)\s*\|\s*([0-9.]+)\s*fps)");

    for (int i = 0; i < total; ++i) {
      if (jobCancelFlag_.load()) break;
      const auto& t = tasks[static_cast<size_t>(i)];
      {
        std::lock_guard lk(jobMutex_);
        jobState_.currentJob = i + 1;
        jobState_.jobPct = 0.0;
        jobState_.fps = 0.0;
        jobState_.statusText = "Job " + std::to_string(i + 1) + "/" + std::to_string(total) + ": " + t.label;
      }
      appendLog("[Job " + std::to_string(i + 1) + "/" + std::to_string(total) + "] " + t.label);

      fs::path wmJsonFile = tempDir_ / (L"job_wm_" + std::to_wstring(i) + L".json");
      {
        std::ofstream wf(wmJsonFile);
        wf << t.wm.dump();
      }

      std::vector<std::string> args = {
          "upscale", t.input,
          "--output", wideToUtf8(t.output.wstring()),
          "--scale", std::to_string(t.scale),
          "--codec", codec,
          "--crf", std::to_string(crf),
          "--enc-preset", encPreset,
          "--backend", backend,
          "--ram-gb", std::to_string(ramGb),
          "--wm-config", wideToUtf8(wmJsonFile.wstring()),
      };
      if (t.scale > 1) {
        args.push_back("--preset"); args.push_back(preset);
        args.push_back("--upscaler"); args.push_back(t.algo);
        args.push_back("--denoise"); args.push_back(denoise);
        args.push_back("--deblock"); args.push_back(deblock);
        args.push_back("--sharpen"); args.push_back(std::to_string(sharpen));
        if (progressive) args.push_back("--progressive");
        if (!halo) args.push_back("--no-halo");
      }
      if (!copyAudio) args.push_back("--no-audio");
      if (preview24) { args.push_back("--max-frames"); args.push_back("24"); }
      if (overwrite) args.push_back("--overwrite");

      int rc = runChildProcess(
          cliExe_, args, nullptr, &jobMutex_, &activeJobProc_,
          [&](const std::string& line) {
            std::smatch m;
            if (std::regex_search(line, m, pctRe)) {
              double pct = std::stod(m[3].str());
              double fps = std::stod(m[4].str());
              std::lock_guard lk(jobMutex_);
              jobState_.jobPct = pct;
              jobState_.fps = fps;
              jobState_.overallPct = ((i + pct / 100.0) / std::max(1, total)) * 100.0;
            } else if (!line.empty()) {
              appendLog(line);
            }
          });

      fs::remove(wmJsonFile, ec);

      if (jobCancelFlag_.load()) {
        appendLog("[Cancelled] Stopped by user.");
        break;
      }
      if (rc != 0) {
        std::lock_guard lk(jobMutex_);
        jobState_.error = "Job failed (exit code " + std::to_string(rc) + "): " + t.label;
        jobState_.statusText = jobState_.error;
        jobState_.running = false;
        return;
      }

      {
        std::lock_guard lk(jobMutex_);
        jobState_.jobPct = 100.0;
        jobState_.overallPct = ((i + 1.0) / std::max(1, total)) * 100.0;
        jobState_.outputs.push_back(wideToUtf8(t.output.wstring()));
      }
      appendLog("[Done] Saved -> " + wideToUtf8(t.output.wstring()));
    }

    std::lock_guard lk(jobMutex_);
    jobState_.running = false;
    if (jobCancelFlag_.load()) {
      jobState_.cancelled = true;
      jobState_.statusText = "Cancelled.";
    } else {
      jobState_.overallPct = 100.0;
      jobState_.statusText = "Completed " + std::to_string(jobState_.outputs.size()) + " output(s)!";
    }
  } catch (const std::exception& e) {
    std::lock_guard lk(jobMutex_);
    jobState_.error = e.what();
    jobState_.statusText = std::string("Error: ") + e.what();
    jobState_.running = false;
  }
}

}  // namespace vu_ui
