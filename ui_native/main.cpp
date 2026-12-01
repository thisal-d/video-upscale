#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "local_server.hpp"
#include "webview2_min.hpp"

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace fs = std::filesystem;

namespace {

ICoreWebView2Controller* g_controller = nullptr;
ICoreWebView2* g_webview = nullptr;
std::wstring g_startUrl;

template <typename Interface, typename ArgT, typename Fn>
class ComCallback final : public Interface {
 public:
  explicit ComCallback(Fn fn) : fn_(std::move(fn)) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown) {
      *ppv = static_cast<IUnknown*>(this);
      AddRef();
      return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
  ULONG STDMETHODCALLTYPE Release() override {
    ULONG r = --ref_;
    if (r == 0) delete this;
    return r;
  }
  HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ArgT* arg) override { return fn_(hr, arg); }

 private:
  std::atomic<ULONG> ref_{1};
  Fn fn_;
};

fs::path getExeDir() {
  wchar_t buf[MAX_PATH];
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  return fs::path(buf).parent_path();
}

fs::path locateFirst(const std::vector<fs::path>& candidates) {
  for (const auto& p : candidates) {
    std::error_code ec;
    if (fs::exists(p, ec)) return p;
  }
  return candidates.empty() ? fs::path{} : candidates.front();
}

void resizeWebView(HWND hwnd) {
  if (!g_controller) return;
  RECT rc{};
  GetClientRect(hwnd, &rc);
  g_controller->put_Bounds(rc);
}

void initWebView2(HWND hwnd, const fs::path& appDir) {
  fs::path loaderPath = locateFirst({
      appDir / L"WebView2Loader.dll",
      appDir.parent_path() / L"third_party" / L"webview2" / L"WebView2Loader.dll",
      appDir.parent_path().parent_path() / L"third_party" / L"webview2" / L"WebView2Loader.dll",
  });

  HMODULE hLoader = LoadLibraryW(loaderPath.wstring().c_str());
  if (!hLoader) hLoader = LoadLibraryW(L"WebView2Loader.dll");
  auto fnCreate = hLoader
                      ? reinterpret_cast<PFN_CreateCoreWebView2EnvironmentWithOptions>(
                            GetProcAddress(hLoader, "CreateCoreWebView2EnvironmentWithOptions"))
                      : nullptr;

  if (!fnCreate) {
    ShellExecuteW(hwnd, L"open", g_startUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return;
  }

  std::wstring userDataDir;
  PWSTR localAppData = nullptr;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localAppData))) {
    userDataDir = (fs::path(localAppData) / L"VideoUpscaleStudio" / L"WebView2Data").wstring();
    CoTaskMemFree(localAppData);
  }

  auto* envHandler = new ComCallback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
                                     ICoreWebView2Environment,
                                     std::function<HRESULT(HRESULT, ICoreWebView2Environment*)>>(
      [hwnd](HRESULT hr, ICoreWebView2Environment* env) -> HRESULT {
        if (FAILED(hr) || !env) {
          ShellExecuteW(hwnd, L"open", g_startUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
          return hr;
        }
        auto* ctrlHandler = new ComCallback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
                                            ICoreWebView2Controller,
                                            std::function<HRESULT(HRESULT, ICoreWebView2Controller*)>>(
            [hwnd](HRESULT hr2, ICoreWebView2Controller* ctrl) -> HRESULT {
              if (FAILED(hr2) || !ctrl) {
                ShellExecuteW(hwnd, L"open", g_startUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                return hr2;
              }
              g_controller = ctrl;
              g_controller->AddRef();
              g_controller->get_CoreWebView2(&g_webview);
              if (g_webview) {
                ICoreWebView2Settings* settings = nullptr;
                if (SUCCEEDED(g_webview->get_Settings(&settings)) && settings) {
                  settings->put_IsStatusBarEnabled(FALSE);
                  settings->put_AreDefaultContextMenusEnabled(FALSE);
                  settings->put_IsZoomControlEnabled(FALSE);
                  settings->Release();
                }
                g_webview->Navigate(g_startUrl.c_str());
              }
              resizeWebView(hwnd);
              g_controller->put_IsVisible(TRUE);
              return S_OK;
            });
        HRESULT r = env->CreateCoreWebView2Controller(hwnd, ctrlHandler);
        ctrlHandler->Release();
        return r;
      });

  HRESULT hr = fnCreate(nullptr, userDataDir.empty() ? nullptr : userDataDir.c_str(), nullptr, envHandler);
  envHandler->Release();
  if (FAILED(hr)) {
    ShellExecuteW(hwnd, L"open", g_startUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
  }
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  switch (msg) {
    case WM_SIZE:
      resizeWebView(hwnd);
      return 0;
    case WM_MOVE:
      if (g_controller) g_controller->NotifyParentWindowPositionChanged();
      return 0;
    case WM_GETMINMAXINFO: {
      auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
      mmi->ptMinTrackSize.x = 1040;
      mmi->ptMinTrackSize.y = 680;
      return 0;
    }
    case WM_DESTROY:
      if (g_webview) { g_webview->Release(); g_webview = nullptr; }
      if (g_controller) { g_controller->Close(); g_controller->Release(); g_controller = nullptr; }
      PostQuitMessage(0);
      return 0;
    default:
      return DefWindowProcW(hwnd, msg, wParam, lParam);
  }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int nCmdShow) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  const fs::path appDir = getExeDir();
  const fs::path webRoot = locateFirst({
      appDir / L"ui_web",
      appDir.parent_path() / L"ui_web",
      appDir.parent_path().parent_path() / L"ui_web",
  });
  const fs::path cliExe = locateFirst({
      appDir / L"videoupscale.exe",
      appDir / L"bin" / L"videoupscale.exe",
      appDir.parent_path() / L"src" / L"videoupscale.exe",
      appDir.parent_path().parent_path() / L"build" / L"src" / L"videoupscale.exe",
  });

  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.style = CS_HREDRAW | CS_VREDRAW;
  wc.lpfnWndProc = WndProc;
  wc.hInstance = hInstance;
  wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
  wc.hIconSm = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = CreateSolidBrush(RGB(14, 14, 16));
  wc.lpszClassName = L"VideoUpscaleStudioWnd";
  RegisterClassExW(&wc);

  HWND hwnd = CreateWindowExW(
      0, wc.lpszClassName, L"VideoUpscale Studio v0.2.0",
      WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1400, 880,
      nullptr, nullptr, hInstance, nullptr);

  // Enable Windows 10/11 dark title bar
  BOOL dark = TRUE;
  DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));

  vu_ui::LocalServer server;
  const uint16_t port = server.start(appDir, webRoot, cliExe, hwnd);
  if (port == 0) {
    MessageBoxW(hwnd, L"Failed to start local studio server.", L"VideoUpscale Studio", MB_ICONERROR);
    CoUninitialize();
    return 1;
  }
  g_startUrl = L"http://127.0.0.1:" + std::to_wstring(port) + L"/";

  ShowWindow(hwnd, nCmdShow);
  UpdateWindow(hwnd);
  initWebView2(hwnd, appDir);

  MSG msg{};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }

  server.stop();
  CoUninitialize();
  return 0;
}
