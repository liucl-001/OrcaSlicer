// Copyright (c) 2026 liucl
// SPDX-License-Identifier: AGPL-3.0-only
//
// slic3rw_slicer — the slicing service. This is the only program of mine that
// links libslic3r and wx; the licence boundary of the whole design rests on
// that, so nothing here may be reused by the shell.
//
// It is the GUI application with its window hidden: the point is not to be
// headless in the cheap way, it is to slice through the same code the user
// clicks through (presets, plater, background slicing, G-code export), so the
// output is identical rather than merely similar.
//
// Environment:
//   SLIC3RW_PORT   preferred loopback port (0 = ephemeral, the default)
//   SLIC3RW_TOKEN  bearer token; generated when unset
//
// On success one line goes to stdout, for the shell to parse:
//   {"ready":true,"port":N,"token":"..."}

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <string>

// Defined in GUI_App.cpp. The GUI asks a person at the window for things a service cannot answer —
// install this runtime, restore that crashed session — via modal dialogs; a windowless run says no
// here, or every request waits behind a prompt nobody is looking at.
namespace Slic3r {
namespace GUI {
extern bool g_windowless_run;
}
} // namespace Slic3r

namespace {

// Startup tracing. A windowed GUI process cannot rely on a console, so every
// stage writes a line to a file next to the executable until the service is up.
std::FILE *trace_file()
{
    static std::FILE *file = [] {
        std::FILE *f = nullptr;
        if (const char *path = std::getenv("SLIC3RW_TRACE"); path != nullptr && *path != '\0')
            f = std::fopen(path, "a");
        return f;
    }();
    return file;
}

void trace(const char *what)
{
    if (std::FILE *f = trace_file()) {
        std::fprintf(f, "%s\n", what);
        std::fflush(f);
    }
}

void trace(const std::string &what) { trace(what.c_str()); }

struct BootTrace
{
    BootTrace() { trace("boot: before wxEntry"); }
};

BootTrace g_boot_trace;

} // namespace

#include <wx/app.h>
#include <wx/init.h>

#include <boost/dll/runtime_symbol_info.hpp>
#include <boost/filesystem.hpp>

#include "libslic3r/Platform.hpp"
#include "libslic3r/Thread.hpp"
#include "libslic3r/Utils.hpp"
#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/GUI_Init.hpp"
#include "slic3r/GUI/MainFrame.hpp"

#include "RpcServer.hpp"
#include "SlicerService.hpp"

namespace {

namespace fs = boost::filesystem;

/** True when the path holds any character outside ASCII. The reused GUI resolves its fonts, shaders
 *  and translation files through narrow (ANSI) strings, so a package that sits under a path with
 *  Chinese characters in it loads no font, returns false from GUI_App::OnInit and quits before it
 *  ever binds a port — which looks exactly like "the program does not start". */
static bool has_non_ascii(const std::wstring &text)
{
    for (const wchar_t c : text)
        if (c > 0x7f)
            return true;
    return false;
}

/** The same folder, reached through an ASCII path. Windows short (8.3) names would do it, but modern
 *  volumes no longer generate them; a directory junction needs no administrator rights and is the
 *  one such creator Windows ships (cmd's mklink /J), so the mirror is made once under LOCALAPPDATA and
 *  reused. When no mirror can be made the original path is returned: a package under an ASCII path
 *  (the common case) never enters this function at all. */
static std::wstring ascii_mirror(const std::wstring &dir)
{
    if (!has_non_ascii(dir))
        return dir;

    wchar_t local[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH) == 0)
        return dir;

    const std::wstring home = std::wstring(local) + L"\\slic3rw";
    const std::wstring link = home + L"\\mirror-" + std::to_wstring(std::hash<std::wstring>{}(dir));

    if (GetFileAttributesW(link.c_str()) == INVALID_FILE_ATTRIBUTES) {
        CreateDirectoryW(home.c_str(), nullptr);
        std::wstring command = L"cmd.exe /c mklink /J \"" + link + L"\" \"" + dir + L"\"";
        std::vector<wchar_t> buffer(command.begin(), command.end());
        buffer.push_back(L'\0');
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_HIDE;
        PROCESS_INFORMATION process{};
        if (CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                           nullptr, &startup, &process)) {
            WaitForSingleObject(process.hProcess, 15000);
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }
    }

    if (GetFileAttributesW(link.c_str()) == INVALID_FILE_ATTRIBUTES) {
        trace("mirror: cannot mirror a non-ASCII install path; fonts will not load");
        return dir;
    }
    trace("mirror: install path reached through an ASCII junction");
    return link;
}

/** The executable's own folder as an ASCII path, which is the base everything the GUI loads by
 *  relative path hangs off. The wide program path is used throughout: the narrow one loses exactly
 *  the characters this is about. */
static fs::path ascii_exe_dir()
{
    const std::wstring exe = boost::dll::program_location().wstring();
    const size_t       slash = exe.find_last_of(L"\\/");
    const std::wstring dir = slash == std::wstring::npos ? std::wstring(L".") : exe.substr(0, slash);
    return fs::path(ascii_mirror(dir));
}

// GUI_App refuses to start unless resources_dir() points at a real directory:
// on_init_inner() checks it before doing anything else. CLI::setup() does this
// for the command line app; a service has to do it for itself. The lookup order
// is the environment override, then <exe>/resources, then the nearest ancestor
// that has resources/profiles — so the exe can live anywhere under the build
// tree and still find one.
void set_up_resource_dirs()
{
    fs::path resources;
    if (const char *override = std::getenv("SLIC3RW_RESOURCES"); override != nullptr && *override != '\0')
        resources = fs::path(override);

    if (resources.empty()) {
        fs::path probe = ascii_exe_dir();
        for (int depth = 0; depth <= 4 && resources.empty(); ++depth) {
            if (fs::is_directory(probe / "resources" / "profiles"))
                resources = probe / "resources";
            probe = probe.parent_path();
        }
    }

    if (resources.empty()) {
        trace("resources: none found");
        return;
    }

    Slic3r::set_resources_dir(resources.string());
    Slic3r::set_var_dir((resources / "images").string());
    Slic3r::set_local_dir((resources / "i18n").string());
    Slic3r::set_sys_shapes_dir((resources / "shapes").string());
    Slic3r::set_custom_gcodes_dir((resources / "custom_gcodes").string());
    trace(("resources: " + resources.string()).c_str());
}

// The workbench bundle. Order: the environment override, then the source-tree location baked in at
// configure time, then next to the exe — a packaged build puts web/dist beside the binary, while a
// build-tree run has the bundle only in the source tree. A missing bundle is not an error: the
// service is still a complete API.
std::string find_web_root()
{
    if (const char *override = std::getenv("SLIC3RW_WEB_ROOT"); override != nullptr && *override != '\0')
        return fs::path(override).string();

#ifdef SLIC3RW_WEB_DIST_DEFAULT
    if (fs::is_regular_file(fs::path(SLIC3RW_WEB_DIST_DEFAULT) / "index.html"))
        return fs::path(SLIC3RW_WEB_DIST_DEFAULT).string();
#endif

    fs::path probe = ascii_exe_dir();
    for (int depth = 0; depth <= 6; ++depth) {
        if (fs::is_regular_file(probe / "web" / "dist" / "index.html"))
            return (probe / "web" / "dist").string();
        if (!probe.has_parent_path())
            break;
        probe = probe.parent_path();
    }
    return {};
}

std::string make_token()
{
    std::random_device rd;
    std::mt19937_64    gen(rd());
    std::uniform_int_distribution<int> dist(0, 15);
    std::string token;
    token.reserve(32);
    for (int i = 0; i < 32; ++i)
        token.push_back("0123456789abcdef"[dist(gen)]);
    return token;
}

std::string env_or(const char *name, const std::string &fallback)
{
    const char *value = std::getenv(name);
    return (value != nullptr && *value != '\0') ? std::string(value) : fallback;
}

} // namespace

class SlicerApp : public Slic3r::GUI::GUI_App
{
public:
    bool OnInit() override
    {
        trace("oninit: enter");
        if (!Slic3r::GUI::GUI_App::OnInit()) {
            trace("oninit: GUI_App::OnInit returned false");
            return false;
        }
        trace("oninit: GUI_App::OnInit returned true");

        // The service has no UI: the window exists because the plater lives in
        // it, but it must not be shown.
        if (this->mainframe != nullptr)
            this->mainframe->Hide();

        // A windowless wx application leaves its main loop the moment it runs out of work, which for
        // this process means right after the first request is answered: the client then sees the
        // connection reset and the service is gone. The frame still exists (hidden), so keeping the
        // loop alive is a matter of not letting wx treat the absence of a visible frame as "quit".
        SetExitOnFrameDelete(false);
        trace(std::string("oninit: mainframe ") + (this->mainframe != nullptr ? "present" : "absent"));

        unsigned short port = 0;
        if (const std::string value = env_or("SLIC3RW_PORT", "0"); !value.empty())
            port = (unsigned short) std::atoi(value.c_str());
        const std::string token = env_or("SLIC3RW_TOKEN", make_token());

        m_service = std::make_unique<slic3rw::SlicerService>();
        m_server  = std::make_unique<slic3rw::RpcServer>(*m_service, token);
        m_service->set_emitter([this](const std::string &event, const nlohmann::json &data) {
            m_server->emit(event, data);
        });

        const std::string web_root = find_web_root();
        if (!web_root.empty())
            m_server->set_web_root(web_root);
        trace("oninit: web root " + (web_root.empty() ? std::string("none") : web_root));

        trace("oninit: binding port");
        if (!m_server->start(port)) {
            trace("oninit: cannot bind loopback port");
            return false;
        }
        trace("oninit: serving");

        std::printf("{\"ready\":true,\"port\":%u,\"token\":\"%s\"}\n", (unsigned) m_server->port(), token.c_str());
        std::fflush(stdout);
        return true;
    }

    int OnRun() override
    {
        trace("onrun: enter");
        const int code = Slic3r::GUI::GUI_App::OnRun();
        trace("onrun: returned " + std::to_string(code));
        return code;
    }

    int OnExit() override
    {
        trace("onexit: enter");
        if (m_service)
            m_service->shutdown();
        if (m_server)
            m_server->stop();
        return Slic3r::GUI::GUI_App::OnExit();
    }

private:
    std::unique_ptr<slic3rw::SlicerService> m_service;
    std::unique_ptr<slic3rw::RpcServer>     m_server;
};

// GUI_Init.cpp does not use wxIMPLEMENT_APP either: it constructs the GUI_App
// itself (so it can run the single-instance check first), hands it to wx, and
// then calls wxEntry. We take the same route, minus the single-instance check —
// a service must be startable more than once — and wrap it in a trace so a
// failure before OnInit is visible.
wxIMPLEMENT_APP_NO_MAIN(SlicerApp);

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int)
{
    trace("winmain: constructing app");
    try {
        // CLI::run() does these three before anything else. They are not
        // decoration: save_main_thread_id() is what libslic3r uses to tell the
        // GUI thread from workers, and without it every AppConfig::save() and
        // every "UI thread only" guard in the library fires on the main thread.
        Slic3r::set_current_thread_name("slic3rw_slicer_main");
        Slic3r::save_main_thread_id();
        Slic3r::detect_platform();

        set_up_resource_dirs();

        // GUI_App::on_init_inner() writes into init_params unconditionally (it
        // parks the preset substitutions there), so the service has to hand it a
        // live object exactly like GUI_Run() does. There are no command line
        // arguments: everything the service needs arrives through the API.
        static char                argv0[] = "slic3rw_slicer";
        static char               *argv[]  = {argv0, nullptr};
        static Slic3r::GUI::GUI_InitParams init_params;
        init_params.argc = 1;
        init_params.argv = argv;

        auto *app = new SlicerApp();
        app->init_params = &init_params;
        trace("winmain: app constructed");
        wxApp::SetInstance(app);
        // Tell the service which thread is the GUI thread while we are still on
        // it; wxTheApp is not readable from the HTTP workers.
        slic3rw::SlicerService::note_gui_thread(app);
        // No window, so no dialogs: skip the WebView2 runtime prompt and the crashed-session
        // restore question the GUI asks at startup.
        Slic3r::GUI::g_windowless_run = true;
        trace("winmain: entering wxEntry");
        const int rc = wxEntry(hInstance);
        trace(("winmain: wxEntry returned " + std::to_string(rc)).c_str());
        return rc;
    } catch (const std::exception &ex) {
        trace((std::string("winmain: exception: ") + ex.what()).c_str());
        return 2;
    } catch (...) {
        trace("winmain: unknown exception");
        return 3;
    }
}
