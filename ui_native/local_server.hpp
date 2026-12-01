#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace vu_ui {

class LocalServer {
 public:
  LocalServer();
  ~LocalServer();

  // Starts the localhost HTTP server on an ephemeral port (127.0.0.1:<port>).
  // Returns the assigned port number, or 0 on failure.
  uint16_t start(const std::filesystem::path& appDir, const std::filesystem::path& webRoot,
                 const std::filesystem::path& cliExe, HWND mainHwnd);

  void stop();
  uint16_t port() const { return port_; }

 private:
  void acceptLoop();
  void handleClient(uintptr_t sock);

  std::filesystem::path appDir_;
  std::filesystem::path webRoot_;
  std::filesystem::path cliExe_;
  std::filesystem::path tempDir_;
  HWND mainHwnd_ = nullptr;

  std::atomic<bool> running_{false};
  uintptr_t listenSock_ = ~static_cast<uintptr_t>(0);
  uint16_t port_ = 0;
  std::thread acceptThread_;

  // Auto-cancelling preview child process tracking
  std::mutex previewMutex_;
  HANDLE activePreviewProc_ = nullptr;
  std::atomic<uint64_t> previewSeq_{0};

  // Batch job state (protected by jobMutex_)
  struct JobState {
    bool running = false;
    bool cancelled = false;
    double overallPct = 0.0;
    double jobPct = 0.0;
    int currentJob = 0;
    int totalJobs = 0;
    double fps = 0.0;
    std::string statusText = "Ready.";
    std::string error;
    std::vector<std::string> logs;
    std::vector<std::string> outputs;
  };
  std::mutex jobMutex_;
  JobState jobState_;
  HANDLE activeJobProc_ = nullptr;
  std::atomic<bool> jobCancelFlag_{false};
  std::thread jobThread_;

  void runBatchJobs(std::string payloadJson);
  void appendLog(const std::string& line);
};

}  // namespace vu_ui
