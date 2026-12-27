// Copyright (c) 2026 liucl
// slic3rw is licensed under Mulan PSL v2.
// You may obtain a copy of Mulan PSL v2 at: http://license.coscl.org.cn/MulanPSL2
// See the LICENSE file in src/slic3rw for the full text.

// The studio shell.
//
// A window, a WebView2, and the service it talks to. That is the whole program: the workbench is the
// web bundle, the slicing is another process, and everything that crosses between them is HTTP.
//
// Why Win32 rather than the wx app the slicer uses: this program must not link libslic3r (AGPL) or
// wx. The WebView2 runtime is already a dependency of the repository, so the shell costs one window
// class and a COM lifetime, and the licence line between the two processes stays intact.

#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>

#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>
#include <wrl.h>

#include <cstdio>
#include <fstream>
#include <random>
#include <string>

#include "webview2_runtime.h"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kClassName[] = L"slic3rw.Studio.Window";
constexpr wchar_t kTitle[] = L"slic3rw Studio";
constexpr int kDefaultWidth = 1440;
constexpr int kDefaultHeight = 920;
constexpr int kMinWidth = 960;
constexpr int kMinHeight = 640;

HWND g_window = nullptr;
ComPtr<ICoreWebView2Environment> g_environment;
ComPtr<ICoreWebView2Controller> g_controller;
ComPtr<ICoreWebView2> g_webview;
/** The service this shell started, if any: its handle is what lets closing the window stop it. */
PROCESS_INFORMATION g_service{};
bool g_service_owned = false;
/** Shown once the page has something to paint, so start-up is a window appearing rather than a white
 *  rectangle that fills in. */
bool g_revealed = false;
/** Set by --capture=<file>: write the page to a PNG, then close. */
std::wstring g_capture_path;

/** Set by --capture-stage=<prepare|preview|device>: click that tab before the capture, so each
 *  screen can be photographed on its own without a human at the keyboard. */
std::wstring g_capture_stage;
constexpr UINT_PTR kCaptureTimer = 1;
/** Fires while a capture waits for the page to finish its first connect. A timer rather than a fixed
 *  delay because the first answer on a cold service is seconds away and a warm one is milliseconds:
 *  a fixed wait either photographs the loading state or wastes the difference. */
constexpr UINT_PTR kReadyPollTimer = 2;
constexpr int kReadyPollIntervalMs = 400;
constexpr int kReadyPollAttempts = 60; // 24 s, then capture whatever is there
/** True when the page has connected and its settings rows are drawn. Everything the capture wants to
 *  show — preset names, the plate, the option tree — arrives before that text changes. */
constexpr wchar_t kReadyProbe[] = L"(() => document.body && document.body.innerText.indexOf('\u5df2\u8fde\u63a5') >= 0 && document.body.innerText.indexOf('\u6b63\u5728\u8bfb\u53d6') < 0 ? 'ready' : 'wait')()";
int g_ready_polls = 0;
/** Set by --remote-debugging-port=<n>: lets a debugger drive the page through the DevTools protocol
 *  inside this WebView2, which is the only runtime the page ever meets in production. A separate
 *  browser is a different engine with different bugs. */
int g_debug_port = 0;

std::wstring ExeDirectory() {
  wchar_t path[MAX_PATH]{};
  const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring full(path, length);
  const size_t slash = full.find_last_of(L"\\/");
  return slash == std::wstring::npos ? full : full.substr(0, slash);
}

std::wstring ParentDirectory(const std::wstring &path) {
  const size_t slash = path.find_last_of(L"\\/");
  return slash == std::wstring::npos ? path : path.substr(0, slash);
}

/** CMake bakes paths with forward slashes; CreateProcess wants the Windows form. */
std::wstring Backslashes(std::wstring path) {
  for (wchar_t &c : path)
    if (c == L'/') c = L'\\';
  return path;
}

std::wstring EnvironmentVariable(const wchar_t *name) {
  const DWORD size = GetEnvironmentVariableW(name, nullptr, 0);
  if (size == 0) return {};
  std::wstring value(size, L'\0');
  value.resize(GetEnvironmentVariableW(name, value.data(), size));
  return value;
}

void Message(const std::wstring &text, const wchar_t *title = kTitle, UINT icon = MB_ICONERROR) {
  MessageBoxW(nullptr, text.c_str(), title, MB_OK | icon);
}

std::wstring RandomToken() {
  std::random_device device;
  std::mt19937_64 engine(device());
  std::wstring token;
  wchar_t chunk[17];
  for (int i = 0; i < 4; ++i) {
    swprintf_s(chunk, L"%016llx", static_cast<unsigned long long>(engine()));
    token += chunk;
  }
  return token;
}

/** Pulls "port" and "token" out of the service's ready line. The line is the service's own contract
 *  (`{"ready":true,"port":62821,"token":"…"}`), fixed by docs/slicer-api.md, so a small search is
 *  enough and a JSON dependency would be noise. */
bool ParseReady(const std::string &line, int *port, std::string *token) {
  const size_t ready = line.find("\"ready\":true");
  if (ready == std::string::npos) return false;
  const size_t port_at = line.find("\"port\":");
  if (port_at == std::string::npos) return false;
  *port = std::atoi(line.c_str() + port_at + 7);
  const size_t token_at = line.find("\"token\":\"");
  if (token_at == std::string::npos) return false;
  const size_t begin = token_at + 9;
  const size_t end = line.find('"', begin);
  if (end == std::string::npos) return false;
  *token = line.substr(begin, end - begin);
  return *port > 0 && !token->empty();
}

/** Start the slicing service next to this executable and wait for it to report where it listens.
 *  Returns the URL the page should open, or empty with a reason. */
std::wstring StartService(std::string *error) {
  // The service keeps its runtime DLLs beside it, so it is never moved: packaged, it sits in slicer\
  // next to the shell; in a build tree each target owns its output directory, so CMake bakes in the
  // path it was linked from.
  const std::wstring base = ExeDirectory();
  std::wstring exe = base + L"\\" SLIC3RW_SLICER_NAME;
  if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES)
    exe = base + L"\\slicer\\" SLIC3RW_SLICER_NAME;
  if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES)
    exe = base + L"\\..\\slicer\\" SLIC3RW_SLICER_NAME;
#ifdef SLIC3RW_BUILD_SLICER
  if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
    // Baked in at configure time as a narrow ASCII path; widening it here keeps the definition free
    // of the quoting a wide literal would need on the compiler command line.
    const std::string baked = SLIC3RW_BUILD_SLICER;
    exe.assign(baked.begin(), baked.end());
  }
#endif
  const std::wstring log_path = ExeDirectory() + L"\\slic3rw_studio_service.log";
  const auto report = [&log_path](const std::string &text) {
    std::ofstream log(log_path.c_str(), std::ios::binary | std::ios::trunc);
    log << text;
  };

  if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
    *error = "next to the studio there is no " + std::string(SLIC3RW_SLICER_NAME) +
             "; start the service yourself and pass --url=<address>";
    report(*error + ", looked for " + std::string(exe.begin(), exe.end()));
    return {};
  }

  SECURITY_ATTRIBUTES attributes{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
  HANDLE read_end = nullptr;
  HANDLE write_end = nullptr;
  if (!CreatePipe(&read_end, &write_end, &attributes, 0)) {
    *error = "cannot create the pipe that reads the service's start-up line";
    report(*error);
    return {};
  }
  SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);

  // The service mints its own token and reports it on the ready line, so the shell inherits its own
  // environment unchanged rather than hand-assembling a block for the child.
  std::wstring command = L"\"" + Backslashes(exe) + L"\"";

  STARTUPINFOW startup{sizeof(STARTUPINFOW)};
  startup.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
  startup.wShowWindow = SW_HIDE;
  startup.hStdOutput = write_end;
  startup.hStdError = write_end;
  // STARTF_USESTDHANDLES takes all three handles, and this program has no console, so stdin comes
  // from the null device rather than from GetStdHandle (which yields NULL here and fails the call).
  HANDLE null_input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  &attributes, OPEN_EXISTING, 0, nullptr);
  startup.hStdInput = null_input;

  const std::wstring service_dir = Backslashes(ParentDirectory(exe));
  const std::wstring service_exe = Backslashes(exe);
  PROCESS_INFORMATION process{};
  const BOOL started =
      CreateProcessW(service_exe.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                     nullptr, service_dir.c_str(), &startup, &process);
  CloseHandle(write_end);
  if (null_input) CloseHandle(null_input);
  if (!started) {
    CloseHandle(read_end);
    *error = "cannot start the service (error " + std::to_string(GetLastError()) + ") from " +
             std::string(exe.begin(), exe.end());
    report(*error);
    return {};
  }

  // Read until the ready line shows up. The service writes it as soon as it listens, and then keeps
  // writing trace lines, so the search is bounded by bytes rather than by waiting for EOF.
  std::string seen;
  int port = 0;
  std::string service_token;
  const ULONGLONG deadline = GetTickCount64() + 30000;
  bool ok = false;
  while (GetTickCount64() < deadline) {
    DWORD available = 0;
    if (!PeekNamedPipe(read_end, nullptr, 0, nullptr, &available, nullptr)) break;
    if (available == 0) {
      if (WaitForSingleObject(process.hProcess, 20) == WAIT_OBJECT_0) break;
      continue;
    }
    char buffer[4096];
    DWORD got = 0;
    if (!ReadFile(read_end, buffer, sizeof(buffer) - 1, &got, nullptr) || got == 0) break;
    buffer[got] = '\0';
    seen.append(buffer, got);
    if (ParseReady(seen, &port, &service_token)) {
      ok = true;
      break;
    }
    if (seen.size() > 1 << 20) break;
  }
  CloseHandle(read_end);

  // Whatever the service said, keep it beside the shell: when start-up fails there is nowhere else to
  // look for the reason.
  {
    std::ofstream log(log_path.c_str(), std::ios::binary | std::ios::trunc);
    log << seen;
    DWORD code = 0;
    if (!ok && GetExitCodeProcess(process.hProcess, &code))
      log << "\n[service exited with " << code << "]\n";
  }

  if (!ok) {
    TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    *error = "the service did not report a listening port: " + seen.substr(0, 400) +
             "\n(its output is in " + std::string(log_path.begin(), log_path.end()) + ")";
    return {};
  }

  g_service = process;
  g_service_owned = true;

  std::wstring wide_token(service_token.begin(), service_token.end());
  return L"http://127.0.0.1:" + std::to_wstring(port) + L"/?token=" + wide_token;
}

void StopService() {
  if (!g_service_owned) return;
  g_service_owned = false;
  if (g_service.hProcess) {
    TerminateProcess(g_service.hProcess, 0);
    WaitForSingleObject(g_service.hProcess, 3000);
    CloseHandle(g_service.hThread);
    CloseHandle(g_service.hProcess);
    g_service = PROCESS_INFORMATION{};
  }
}

/** Append one line to the shell's log, keeping what start-up reported. */
void AppendLog(const std::string &line) {
  const std::wstring path = ExeDirectory() + L"\\slic3rw_studio_service.log";
  std::ofstream log(path.c_str(), std::ios::binary | std::ios::app);
  log << line << "\n";
}

void ResizeWebView() {
  if (!g_controller) return;
  RECT bounds{};
  GetClientRect(g_window, &bounds);
  g_controller->put_Bounds(bounds);
}

void Reveal() {
  if (g_revealed) return;
  g_revealed = true;
  ShowWindow(g_window, SW_SHOW);
  SetForegroundWindow(g_window);
  ResizeWebView();
}

/** Write the page to a PNG. `--capture=<file>` uses it to prove what the shell renders without a
 *  person watching the screen; it is also the only reliable way to see through a compositor that
 *  captures as empty from outside the process. */
bool CapturePage(const std::wstring &path) {
  ComPtr<IStream> stream;
  const HRESULT opened =
      SHCreateStreamOnFileEx(path.c_str(), STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE,
                             FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &stream);
  if (FAILED(opened)) {
    AppendLog("[capture] cannot open " + std::string(path.begin(), path.end()) + " (" +
              std::to_string(static_cast<long>(opened)) + ")");
    return false;
  }
  const HRESULT started = g_webview->CapturePreview(
      COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream.Get(),
      Callback<ICoreWebView2CapturePreviewCompletedHandler>(
          [stream](HRESULT result) -> HRESULT {
            AppendLog(std::string("[capture] ") + (SUCCEEDED(result) ? "ok" : "failed") + " " +
                      std::to_string(static_cast<long>(result)));
            PostMessageW(g_window, WM_CLOSE, 0, 0);
            return S_OK;
          })
          .Get());
  if (FAILED(started)) AppendLog("[capture] cannot start (" +
                                 std::to_string(static_cast<long>(started)) + ")");
  return SUCCEEDED(started);
}

void ShowFallbackPage(const std::wstring &detail) {
  // A window that says what went wrong beats a window that stays blank: there is no second place to
  // look for the reason.
  std::wstring escaped;
  for (const wchar_t c : detail) {
    if (c == L'\n')
      escaped += L"<br>";
    else if (c == L'<')
      escaped += L"&lt;";
    else if (c == L'&')
      escaped += L"&amp;";
    else
      escaped += c;
  }
  const std::wstring html =
      L"<!doctype html><meta charset=\"utf-8\"><body style=\"font:14px/1.6 system-ui;background:#16181c;"
      L"color:#d8dee8;padding:48px\"><h2 style=\"font-weight:600\">无法连接切片服务 / Cannot reach the "
      L"slicing service</h2><p style=\"color:#93a0b2\">" +
      escaped + L"</p>";
  if (g_webview) g_webview->NavigateToString(html.c_str());
  Reveal();
}

void CreateWebView(const std::wstring &url) {
  std::wstring user_data = EnvironmentVariable(L"LOCALAPPDATA");
  user_data += L"\\slic3rw\\studio\\WebView2";

  // The DevTools protocol is opened only when asked for, and only for this run's profile: the port
  // is a debugger's door into the page, not something to leave ajar in a shipped window.
  ComPtr<ICoreWebView2EnvironmentOptions> options;
  if (g_debug_port > 0) {
    std::wstring arguments = L"--remote-debugging-port=" + std::to_wstring(g_debug_port);
    ComPtr<CoreWebView2EnvironmentOptions> concrete = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    if (concrete && SUCCEEDED(concrete->put_AdditionalBrowserArguments(arguments.c_str()))) {
      options = concrete;
      AppendLog("[devtools] port " + std::to_string(g_debug_port));
    }
  }

  const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
      nullptr, user_data.c_str(), options.Get(),
      Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
          [url](HRESULT result, ICoreWebView2Environment *environment) -> HRESULT {
            if (FAILED(result) || !environment) {
              ShowFallbackPage(L"WebView2 环境创建失败（HRESULT " +
                               std::to_wstring(result) + L"）");
              return S_OK;
            }
            g_environment = environment;
            environment->CreateCoreWebView2Controller(
                g_window,
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [url](HRESULT create_result, ICoreWebView2Controller *controller) -> HRESULT {
                      if (FAILED(create_result) || !controller) {
                        ShowFallbackPage(L"WebView2 控制器创建失败（HRESULT " +
                                         std::to_wstring(create_result) + L"）");
                        return S_OK;
                      }
                      g_controller = controller;
                      controller->get_CoreWebView2(&g_webview);
                      ResizeWebView();
                      controller->put_IsVisible(TRUE);

                      // F5 reloads, Ctrl+Shift+I opens the inspector: the two keys a person reaches
                      // for when a page misbehaves, and there is no menu bar to hold them.
                      ComPtr<ICoreWebView2Settings> settings;
                      if (SUCCEEDED(g_webview->get_Settings(&settings)) && settings) {
                        settings->put_AreDefaultContextMenusEnabled(FALSE);
                        settings->put_IsStatusBarEnabled(FALSE);
                      }
                      EventRegistrationToken token{};
                      controller->add_AcceleratorKeyPressed(
                          Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
                              [](ICoreWebView2Controller *,
                                 ICoreWebView2AcceleratorKeyPressedEventArgs *args) -> HRESULT {
                                COREWEBVIEW2_KEY_EVENT_KIND kind{};
                                args->get_KeyEventKind(&kind);
                                if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) return S_OK;
                                UINT key = 0;
                                args->get_VirtualKey(&key);
                                const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                                const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                                if (key == VK_F5) {
                                  g_webview->Reload();
                                } else if (key == 'I' && control && shift) {
                                  g_webview->OpenDevToolsWindow();
                                }
                                return S_OK;
                              })
                              .Get(),
                          &token);

                      EventRegistrationToken navigation{};
                      g_webview->add_NavigationCompleted(
                          Callback<ICoreWebView2NavigationCompletedEventHandler>(
                              [](ICoreWebView2 *, ICoreWebView2NavigationCompletedEventArgs *args)
                                  -> HRESULT {
                                BOOL ok = FALSE;
                                args->get_IsSuccess(&ok);
                                if (ok)
                                  Reveal();
                                else
                                  ShowFallbackPage(
                                      L"页面加载失败。请确认切片服务仍在运行，"
                                      L"或按 F5 重试。 / The page failed to load. Check that the "
                                      L"service is still running, or press F5.");
                                AppendLog(std::string("[navigation] ") + (ok ? "ok" : "failed"));
                                // Give the first frame time to paint before grabbing it.
                                if (ok && !g_capture_path.empty()) {
                                  // The tabs are buttons on the page, so switching is a click on
                                  // them — the same route a user takes, not a special mode the page
                                  // has to support.
                                  if (!g_capture_stage.empty() && g_webview) {
                                    const std::wstring script =
                                        L"document.querySelector('[data-tab=\"" + g_capture_stage +
                                        L"\"]')?.click()";
                                    g_webview->ExecuteScript(script.c_str(), nullptr);
                                    AppendLog("[capture] stage " +
                                              std::string(g_capture_stage.begin(), g_capture_stage.end()));
                                  }
                                  // Wait for the page to say it is connected rather than for a
                                  // fixed number of milliseconds: the first answer on a cold service
                                  // is seconds away, and a fixed wait either photographs the loading
                                  // screen or wastes the difference.
                                  SetTimer(g_window, kReadyPollTimer, kReadyPollIntervalMs, nullptr);
                                }
                                return S_OK;
                              })
                              .Get(),
                          &navigation);

                      g_webview->Navigate(url.c_str());
                      return S_OK;
                    })
                    .Get());
            return S_OK;
          })
          .Get());

  if (FAILED(hr)) ShowFallbackPage(L"CreateCoreWebView2EnvironmentWithOptions 失败（HRESULT " +
                                   std::to_wstring(hr) + L"）");
}

LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case WM_SIZE:
      ResizeWebView();
      return 0;
    case WM_GETMINMAXINFO: {
      auto *info = reinterpret_cast<MINMAXINFO *>(lparam);
      info->ptMinTrackSize = POINT{kMinWidth, kMinHeight};
      return 0;
    }
    case WM_CLOSE:
      DestroyWindow(window);
      return 0;
    case WM_TIMER:
      if (wparam == kCaptureTimer) {
        KillTimer(window, kCaptureTimer);
        AppendLog("[capture] timer fired");
        if (!CapturePage(g_capture_path)) PostMessageW(window, WM_CLOSE, 0, 0);
        return 0;
      }
      if (wparam == kReadyPollTimer) {
        if (!g_webview) return 0;
        if (++g_ready_polls > kReadyPollAttempts) {
          KillTimer(window, kReadyPollTimer);
          AppendLog("[capture] page still loading after the wait; capturing anyway");
          SetTimer(window, kCaptureTimer, 500, nullptr);
          return 0;
        }
        g_webview->ExecuteScript(
            kReadyProbe,
            Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                [](HRESULT error, LPCWSTR result) -> HRESULT {
                  if (SUCCEEDED(error) && result && wcsstr(result, L"ready")) {
                    KillTimer(g_window, kReadyPollTimer);
                    AppendLog("[capture] page reports connected");
                    // The frames the page asks the GPU for still land a little after the text changes.
                    SetTimer(g_window, kCaptureTimer, 1200, nullptr);
                  }
                  return S_OK;
                })
                .Get());
        return 0;
      }
      break;
    case WM_DESTROY:
      g_webview.Reset();
      g_controller.Reset();
      g_environment.Reset();
      StopService();
      PostQuitMessage(0);
      return 0;
    default:
      break;
  }
  return DefWindowProcW(window, message, wparam, lparam);
}

void EnableDpiAwareness() {
  // Per-monitor v2 keeps the page crisp when the window moves between screens; the call is absent on
  // older Windows, so it is resolved rather than linked.
  using SetContext = BOOL(WINAPI *)(DPI_AWARENESS_CONTEXT);
  const HMODULE user32 = GetModuleHandleW(L"user32.dll");
  if (auto set = reinterpret_cast<SetContext>(
          reinterpret_cast<void *>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"))))
    set(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  else
    SetProcessDPIAware();
}

/** --url=<address> attaches to an already running service instead of starting one.
 *  --capture=<file> writes the page to a PNG once it has painted, then exits.
 *  --capture-stage=<tab> clicks that tab first, so each screen can be photographed on its own.
 *  --remote-debugging-port=<n> opens the DevTools protocol on this WebView2 for a debugger. */
void ParseCommandLine(std::wstring *url, std::wstring *capture) {
  int count = 0;
  LPWSTR *arguments = CommandLineToArgvW(GetCommandLineW(), &count);
  for (int i = 1; arguments && i < count; ++i) {
    const std::wstring argument = arguments[i];
    if (argument.rfind(L"--url=", 0) == 0)
      *url = argument.substr(6);
    else if (argument.rfind(L"--capture=", 0) == 0)
      *capture = argument.substr(10);
    else if (argument.rfind(L"--capture-stage=", 0) == 0)
      g_capture_stage = argument.substr(16);
    else if (argument.rfind(L"--remote-debugging-port=", 0) == 0)
      g_debug_port = _wtoi(argument.substr(24).c_str());
  }
  if (arguments) LocalFree(arguments);
}

}  // namespace

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
  EnableDpiAwareness();
  const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(com)) {
    Message(L"COM 初始化失败（HRESULT " + std::to_wstring(com) + L"）");
    return 1;
  }

  const slic3rw::webview2::Info runtime = slic3rw::webview2::Detect();
  AppendLog("[runtime] installed=" + std::to_string(runtime.installed ? 1 : 0) + " source=" +
            runtime.source + " version=" + std::string(runtime.version.begin(), runtime.version.end()));
  if (!runtime.usable()) {
    // Nothing is downloaded here. The page is opened, the user installs the runtime, and the next
    // start finds it — the shell never pulls an executable off the network on its own.
    std::wstring text =
        L"界面由 WebView2 渲染，但这台机器上没有可用的 WebView2 运行时。\n\n"
        L"打开下载页去安装吗？装好后重新打开本程序。\n\n"
        L"The UI is rendered by WebView2, which this machine does not have. Open the download page? "
        L"Install it, then start the shell again.";
    if (MessageBoxW(nullptr, text.c_str(), kTitle, MB_YESNO | MB_ICONQUESTION) != IDYES) {
      std::wstring where = L"可以从这里手动安装：\n";
      where += slic3rw::webview2::RuntimeDownloadUrl();
      Message(where, kTitle, MB_ICONINFORMATION);
      CoUninitialize();
      return 1;
    }
    std::string error;
    slic3rw::webview2::InstallRuntime(&error);
    Message(L"已打开下载页。装完 WebView2 运行时后重新打开本程序。", kTitle, MB_ICONINFORMATION);
    CoUninitialize();
    return 1;
  }

  WNDCLASSEXW window_class{sizeof(WNDCLASSEXW)};
  window_class.style = CS_HREDRAW | CS_VREDRAW;
  window_class.lpfnWndProc = WindowProc;
  window_class.hInstance = instance;
  window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  window_class.hbrBackground = CreateSolidBrush(RGB(0x16, 0x18, 0x1c));
  window_class.lpszClassName = kClassName;
  if (!RegisterClassExW(&window_class)) {
    Message(L"窗口类注册失败（" + std::to_wstring(GetLastError()) + L"）");
    CoUninitialize();
    return 1;
  }

  const int screen_width = GetSystemMetrics(SM_CXSCREEN);
  const int screen_height = GetSystemMetrics(SM_CYSCREEN);
  const int width = min(kDefaultWidth, screen_width - 80);
  const int height = min(kDefaultHeight, screen_height - 80);

  g_window = CreateWindowExW(0, kClassName, kTitle, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             width, height, nullptr, nullptr, instance, nullptr);
  if (!g_window) {
    Message(L"窗口创建失败（" + std::to_wstring(GetLastError()) + L"）");
    CoUninitialize();
    return 1;
  }

  std::wstring url;
  ParseCommandLine(&url, &g_capture_path);
  std::wstring startup_error;
  if (url.empty()) {
    std::string error;
    url = StartService(&error);
    if (url.empty()) startup_error = std::wstring(error.begin(), error.end());
  }

  if (url.empty()) {
    ShowWindow(g_window, SW_SHOW);
    CreateWebView(L"about:blank");
    ShowFallbackPage(L"没有可连接的服务：\n" + startup_error);
  } else {
    CreateWebView(url);
  }

  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }

  StopService();
  CoUninitialize();
  return 0;
}
