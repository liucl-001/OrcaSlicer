#include "GuiHostPort.hpp"

#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <nlohmann/json.hpp>
#include <wx/app.h>
#include <wx/arrstr.h>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/thread.h>

#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/MsgDialog.hpp"
#include "slic3r/GUI/Notebook.hpp"
#include "slic3r/GUI/NotificationManager.hpp"
#include "slic3r/GUI/PartPlate.hpp"
#include "slic3r/GUI/Plater.hpp"

namespace plugin_host {

namespace {

using namespace Slic3r;
using namespace Slic3r::GUI;

using nlohmann::json;

ph::RpcResult unimplemented(const std::string& name, const char* why)
{
    return ph::rpc_error(ph::kErrNotImplemented, "'" + name + "' is declared but not wired yet: " + why);
}

wxString utf8_of(const json& args, const char* key, const char* fallback = "")
{
    if (args.contains(key) && args[key].is_string())
        return wxString::FromUTF8(args[key].get<std::string>().c_str());
    return wxString::FromUTF8(fallback);
}

// --- plugin tabs -------------------------------------------------------------------------------
//
// A tab is described by the plugin and built from the host's widgets. The registry below is the only
// thing that maps a plugin's control id to a window; the plugin never sees a wx object.

enum class ControlKind { Label, Button, Text, Check };

struct TabEntry {
    int                                 tab  = -1;
    wxWindow*                           page = nullptr;
    std::string                         owner; // plugin id that created it; empty = host
    std::map<std::string, wxWindow*>    controls;
    std::map<std::string, ControlKind>  kinds;
};

std::mutex            g_tabs_mu;
std::vector<TabEntry> g_tabs; // written on the UI thread; read anywhere under the mutex

std::mutex g_sink_mu;
EventSink  g_sink;

// Caller holds g_tabs_mu.
TabEntry* find_tab(int tab);

// Caller holds g_tabs_mu. The host itself has no id and may touch anything it built; a plugin may
// only touch what it created.
bool may_touch(const TabEntry& entry, const std::string& caller)
{
    return caller.empty() || entry.owner.empty() || entry.owner == caller;
}

// Called on the UI thread from a wx handler, so it must only queue: the write itself happens on the
// plugin host's writer thread.
void emit_control_event(int tab, const std::string& id, const char* event, const wxString& value)
{
    std::string owner;
    {
        std::lock_guard<std::mutex> lock(g_tabs_mu);
        if (TabEntry* entry = find_tab(tab); entry != nullptr)
            owner = entry->owner;
    }

    EventSink sink;
    {
        std::lock_guard<std::mutex> lock(g_sink_mu);
        sink = g_sink;
    }
    if (!sink)
        return;
    sink(owner, "ui.control",
         json{{"tab", tab}, {"id", id}, {"event", event}, {"value", value.ToUTF8().data()}}.dump());
}

TabEntry* find_tab(int tab)
{
    for (TabEntry& entry : g_tabs) {
        if (entry.tab == tab)
            return &entry;
    }
    return nullptr;
}

ph::RpcResult ui_tab_create(const json& args, const std::string& caller)
{
    MainFrame* frame = wxGetApp().mainframe;
    if (frame == nullptr || frame->m_tabpanel == nullptr)
        return ph::rpc_error(ph::kErrUnavailable, "no main notebook");
    if (!args.contains("controls") || !args["controls"].is_array())
        return ph::rpc_error(ph::kErrInvalidParams, "'controls' must be an array");

    Notebook*  notebook = frame->m_tabpanel;
    wxPanel*   page     = new wxPanel(notebook);
    wxBoxSizer* sizer   = new wxBoxSizer(wxVERTICAL);

    TabEntry entry;
    entry.page  = page;
    entry.owner = caller;

    // Bindings need the final tab index, which only exists after insertion: hand them a slot that is
    // filled in below.
    auto tab_slot = std::make_shared<int>(-1);

    for (const auto& item : args["controls"]) {
        if (!item.is_object())
            return ph::rpc_error(ph::kErrInvalidParams, "each control must be an object");
        const std::string id   = item.value("id", std::string());
        const std::string type = item.value("type", std::string("label"));
        if (id.empty())
            return ph::rpc_error(ph::kErrInvalidParams, "every control needs an id");
        const wxString text = utf8_of(item, "text");
        const wxString value = utf8_of(item, "value");

        if (type == "label") {
            auto* label = new wxStaticText(page, wxID_ANY, value.IsEmpty() ? text : value);
            sizer->Add(label, 0, wxALL, 6);
            entry.controls[id] = label;
            entry.kinds[id]    = ControlKind::Label;
        } else if (type == "button") {
            auto* button = new wxButton(page, wxID_ANY, text.IsEmpty() ? wxString::FromUTF8(id.c_str()) : text);
            button->Bind(wxEVT_BUTTON, [tab_slot, id](wxCommandEvent&) {
                emit_control_event(*tab_slot, id, "click", wxString());
            });
            sizer->Add(button, 0, wxEXPAND | wxALL, 6);
            entry.controls[id] = button;
            entry.kinds[id]    = ControlKind::Button;
        } else if (type == "text") {
            auto* text_ctrl = new wxTextCtrl(page, wxID_ANY, value);
            text_ctrl->Bind(wxEVT_TEXT, [tab_slot, id, text_ctrl](wxCommandEvent&) {
                emit_control_event(*tab_slot, id, "change", text_ctrl->GetValue());
            });
            sizer->Add(text_ctrl, 0, wxEXPAND | wxALL, 6);
            entry.controls[id] = text_ctrl;
            entry.kinds[id]    = ControlKind::Text;
        } else if (type == "checkbox") {
            auto* check = new wxCheckBox(page, wxID_ANY, text, wxDefaultPosition, wxDefaultSize, 0);
            check->SetValue(value == "true");
            check->Bind(wxEVT_CHECKBOX, [tab_slot, id, check](wxCommandEvent&) {
                emit_control_event(*tab_slot, id, "change", check->IsChecked() ? "true" : "false");
            });
            sizer->Add(check, 0, wxALL, 6);
            entry.controls[id] = check;
            entry.kinds[id]    = ControlKind::Check;
        } else {
            delete page;
            return ph::rpc_error(ph::kErrInvalidParams, "unknown control type '" + type + "'");
        }
    }

    page->SetSizer(sizer);
    sizer->SetSizeHints(page);

    const int index = static_cast<int>(notebook->GetPageCount());
    if (!notebook->InsertPage(static_cast<size_t>(index), page, utf8_of(args, "title", "Plugin"), true)) {
        delete page;
        return ph::rpc_error(ph::kErrUnavailable, "the notebook refused the page");
    }
    *tab_slot  = index;
    entry.tab  = index;

    {
        std::lock_guard<std::mutex> lock(g_tabs_mu);
        g_tabs.push_back(std::move(entry));
    }
    BOOST_LOG_TRIVIAL(info) << "[plugin_host] tab " << index << " created";
    return ph::rpc_ok(json{{"tab", index}}.dump());
}

ph::RpcResult ui_tab_remove(const json& args, const std::string& caller)
{
    MainFrame* frame = wxGetApp().mainframe;
    if (frame == nullptr || frame->m_tabpanel == nullptr)
        return ph::rpc_error(ph::kErrUnavailable, "no main notebook");
    const int index = args.value("index", -1);
    if (index < 0 || index >= static_cast<int>(frame->m_tabpanel->GetPageCount()))
        return ph::rpc_error(ph::kErrInvalidParams, "no such tab");

    bool ours = false;
    {
        std::lock_guard<std::mutex> lock(g_tabs_mu);
        for (auto it = g_tabs.begin(); it != g_tabs.end(); ++it) {
            if (it->tab == index) {
                if (!may_touch(*it, caller))
                    return ph::rpc_error(ph::kErrInvalidParams,
                                         "tab " + std::to_string(index) + " belongs to another plugin");
                g_tabs.erase(it);
                ours = true;
                break;
            }
        }
    }
    if (!ours)
        return ph::rpc_error(ph::kErrInvalidParams, "tab " + std::to_string(index) + " is not a plugin tab");

    frame->m_tabpanel->RemovePage(static_cast<size_t>(index));
    // RemovePage drops the page but the entries above it move down; keep the registry honest.
    {
        std::lock_guard<std::mutex> lock(g_tabs_mu);
        for (TabEntry& entry : g_tabs) {
            if (entry.tab > index)
                --entry.tab;
        }
    }
    return ph::rpc_ok("true");
}

ph::RpcResult ui_tab_count()
{
    MainFrame* frame = wxGetApp().mainframe;
    if (frame == nullptr || frame->m_tabpanel == nullptr)
        return ph::rpc_ok("0");
    return ph::rpc_ok(json(frame->m_tabpanel->GetPageCount()).dump());
}

ph::RpcResult ui_tab_title(const json& args)
{
    MainFrame* frame = wxGetApp().mainframe;
    if (frame == nullptr || frame->m_tabpanel == nullptr)
        return ph::rpc_error(ph::kErrUnavailable, "no main notebook");
    const int index = args.value("index", -1);
    if (index < 0 || index >= static_cast<int>(frame->m_tabpanel->GetPageCount()))
        return ph::rpc_error(ph::kErrInvalidParams, "no such tab");
    return ph::rpc_ok(json(frame->m_tabpanel->GetPageText(static_cast<size_t>(index)).ToUTF8().data()).dump());
}

ph::RpcResult ui_control_set_value(const json& args, const std::string& caller)
{
    const int         tab = args.value("tab", -1);
    const std::string id  = args.value("id", std::string());
    const wxString    value = utf8_of(args, "value");

    std::lock_guard<std::mutex> lock(g_tabs_mu);
    TabEntry* entry = find_tab(tab);
    if (entry == nullptr)
        return ph::rpc_error(ph::kErrInvalidParams, "no such plugin tab");
    if (!may_touch(*entry, caller))
        return ph::rpc_error(ph::kErrInvalidParams, "tab " + std::to_string(tab) + " belongs to another plugin");
    auto control = entry->controls.find(id);
    if (control == entry->controls.end())
        return ph::rpc_error(ph::kErrInvalidParams, "no control '" + id + "' in tab " + std::to_string(tab));

    switch (entry->kinds[id]) {
    case ControlKind::Label: static_cast<wxStaticText*>(control->second)->SetLabel(value); break;
    case ControlKind::Button: static_cast<wxButton*>(control->second)->SetLabel(value); break;
    case ControlKind::Text: static_cast<wxTextCtrl*>(control->second)->ChangeValue(value); break;
    case ControlKind::Check: static_cast<wxCheckBox*>(control->second)->SetValue(value == "true"); break;
    }
    BOOST_LOG_TRIVIAL(info) << "[plugin_host] tab " << tab << " control '" << id
                            << "' set to '" << value.ToUTF8().data() << "'";
    return ph::rpc_ok("true");
}

ph::RpcResult ui_control_set_enabled(const json& args, const std::string& caller)
{
    const int         tab     = args.value("tab", -1);
    const std::string id      = args.value("id", std::string());
    const bool        enabled = args.value("enabled", true);

    std::lock_guard<std::mutex> lock(g_tabs_mu);
    TabEntry* entry = find_tab(tab);
    if (entry == nullptr)
        return ph::rpc_error(ph::kErrInvalidParams, "no such plugin tab");
    if (!may_touch(*entry, caller))
        return ph::rpc_error(ph::kErrInvalidParams, "tab " + std::to_string(tab) + " belongs to another plugin");
    auto control = entry->controls.find(id);
    if (control == entry->controls.end())
        return ph::rpc_error(ph::kErrInvalidParams, "no control '" + id + "' in tab " + std::to_string(tab));
    control->second->Enable(enabled);
    return ph::rpc_ok("true");
}

Plater* plater_or_null()
{
    return wxGetApp().plater();
}

ph::RpcResult document_current_plate_index()
{
    Plater* plater = plater_or_null();
    if (plater == nullptr)
        return ph::rpc_error(ph::kErrUnavailable, "no plater");
    return ph::rpc_ok(json(plater->get_partplate_list().get_curr_plate_index()).dump());
}

ph::RpcResult document_plate_printer_model()
{
    Plater* plater = plater_or_null();
    if (plater == nullptr)
        return ph::rpc_error(ph::kErrUnavailable, "no plater");
    PartPlate* plate = plater->get_partplate_list().get_curr_plate();
    if (plate == nullptr)
        return ph::rpc_error(ph::kErrUnavailable, "no current plate");
    const DynamicPrintConfig* config = plate->config();
    if (config == nullptr || !config->has("printer_model"))
        return ph::rpc_ok(json(std::string()).dump());
    return ph::rpc_ok(json(config->opt_string("printer_model")).dump());
}

ph::RpcResult document_default_gcode_file_name()
{
    Plater* plater = plater_or_null();
    if (plater == nullptr)
        return ph::rpc_error(ph::kErrUnavailable, "no plater");
    const wxString name = plater->get_export_gcode_filename(wxEmptyString, true);
    return ph::rpc_ok(json(name.ToUTF8().data()).dump());
}

ph::RpcResult document_import(const json& args)
{
    Plater* plater = plater_or_null();
    if (plater == nullptr)
        return ph::rpc_error(ph::kErrUnavailable, "no plater");
    if (!args.contains("paths") || !args["paths"].is_array())
        return ph::rpc_error(ph::kErrInvalidParams, "'paths' must be an array of file names");

    wxArrayString files;
    for (const auto& entry : args["paths"]) {
        if (!entry.is_string())
            return ph::rpc_error(ph::kErrInvalidParams, "'paths' must contain strings only");
        files.Add(wxString::FromUTF8(entry.get<std::string>().c_str()));
    }
    if (files.IsEmpty())
        return ph::rpc_error(ph::kErrInvalidParams, "'paths' is empty");

    const bool loaded = plater->load_files(files);
    return ph::rpc_ok(json{{"loaded", loaded}, {"count", files.GetCount()}}.dump());
}

ph::RpcResult ui_message(const json& args)
{
    const std::string kind = args.value("kind", std::string("info"));
    const wxString    text =
        wxString::FromUTF8(args.contains("message") ? args["message"].get<std::string>().c_str() : "");
    const wxString title =
        wxString::FromUTF8(args.contains("title") ? args["title"].get<std::string>().c_str() : "");

    long style = wxOK;
    wxString caption = title;
    if (kind == "error") {
        style |= wxICON_ERROR;
        if (caption.IsEmpty())
            caption = _L("Error");
    } else if (kind == "warning") {
        style |= wxICON_WARNING;
        if (caption.IsEmpty())
            caption = _L("Warning");
    } else if (kind == "question") {
        style = wxYES_NO | wxICON_QUESTION;
        if (caption.IsEmpty())
            caption = _L("Question");
    } else {
        style |= wxICON_INFORMATION;
        if (caption.IsEmpty())
            caption = _L("Information");
    }

    // Modal on the UI thread, which is where invoke() already runs: the plugin's call blocks until
    // the user answers, and its own process stays responsive because the host serves host calls on
    // worker threads. MsgDialog's constructor is protected (it is a base class), so go through
    // MessageDialog, the public dialog the app itself uses for plain messages.
    MessageDialog dialog(wxGetApp().mainframe, text, caption, style);
    return ph::rpc_ok(json(dialog.ShowModal()).dump());
}

ph::RpcResult ui_notify(const json& args)
{
    Plater* plater = plater_or_null();
    if (plater == nullptr)
        return ph::rpc_error(ph::kErrUnavailable, "no plater");

    const std::string level = args.value("level", std::string("info"));
    const wxString    text =
        wxString::FromUTF8(args.contains("message") ? args["message"].get<std::string>().c_str() : "");

    NotificationManager::NotificationLevel notification_level =
        NotificationManager::NotificationLevel::RegularNotificationLevel;
    if (level == "warning")
        notification_level = NotificationManager::NotificationLevel::WarningNotificationLevel;
    else if (level == "error")
        notification_level = NotificationManager::NotificationLevel::ErrorNotificationLevel;

    plater->get_notification_manager()->push_notification(
        NotificationType::CustomNotification, notification_level, text.ToUTF8().data());
    return ph::rpc_ok("true");
}

// Runs on the UI thread; returns false when the control is gone.
bool click_control_now(int tab, const std::string& id)
{
    wxButton* button = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_tabs_mu);
        TabEntry* entry = find_tab(tab);
        if (entry == nullptr)
            return false;
        auto control = entry->controls.find(id);
        if (control == entry->controls.end() || entry->kinds[id] != ControlKind::Button)
            return false;
        button = static_cast<wxButton*>(control->second);
    }
    // Out of the lock: the handler asks the tab registry who owns the tab, and that needs it.
    wxCommandEvent event(wxEVT_BUTTON, button->GetId());
    event.SetEventObject(button);
    return button->GetEventHandler()->ProcessEvent(event);
}

} // namespace

void GuiHostPort::set_event_sink(EventSink sink)
{
    std::lock_guard<std::mutex> lock(g_sink_mu);
    g_sink = std::move(sink);
}

std::vector<std::tuple<int, std::string, std::string>> GuiHostPort::plugin_buttons() const
{
    std::vector<std::tuple<int, std::string, std::string>> out;
    std::lock_guard<std::mutex>                            lock(g_tabs_mu);
    for (const TabEntry& entry : g_tabs) {
        for (const auto& control : entry.controls) {
            if (entry.kinds.at(control.first) == ControlKind::Button)
                out.emplace_back(entry.tab, control.first, entry.owner);
        }
    }
    return out;
}

bool GuiHostPort::simulate_control_click(int tab, const std::string& id)
{
    if (wxThread::IsMain())
        return click_control_now(tab, id);
    if (wxTheApp == nullptr)
        return false;

    struct Slot {
        std::mutex              mutex;
        std::condition_variable cv;
        bool                    done = false;
        bool                    ok   = false;
    };
    auto slot = std::make_shared<Slot>();
    wxTheApp->CallAfter([slot, tab, id] {
        const bool ok = click_control_now(tab, id);
        {
            std::lock_guard<std::mutex> lock(slot->mutex);
            slot->ok   = ok;
            slot->done = true;
        }
        slot->cv.notify_all();
    });

    std::unique_lock<std::mutex> lock(slot->mutex);
    slot->cv.wait_for(lock, std::chrono::seconds(5), [&] { return slot->done; });
    return slot->ok;
}

ph::RpcResult GuiHostPort::invoke(const std::string& caller, ph::Face face, const std::string& name,
                                  const std::string& args_json)
{
    (void) face;

    json args = json::object();
    if (!args_json.empty() && args_json != "null") {
        args = json::parse(args_json, nullptr, false);
        if (args.is_discarded())
            return ph::rpc_error(ph::kErrInvalidParams, "arguments are not valid JSON");
    }

    BOOST_LOG_TRIVIAL(trace) << "plugin host call: " << name;

    // --- data: document ------------------------------------------------------------------------
    if (name == "data.document.current_plate_index")
        return document_current_plate_index();
    if (name == "data.document.plate_printer_model")
        return document_plate_printer_model();
    if (name == "data.document.default_gcode_file_name")
        return document_default_gcode_file_name();
    if (name == "data.document.all_plates_selected")
        return unimplemented(name, "needs the 3D preview selection, not present upstream");
    if (name == "data.document.gcode_file")
        return unimplemented(name, "no stored last-export path upstream");
    if (name == "data.document.recent_projects")
        return unimplemented(name, "recent list is not exposed as data upstream");
    if (name == "data.document.filament_preset")
        return unimplemented(name, "preset lookup not wired");

    // --- command: document ---------------------------------------------------------------------
    if (name == "command.document.import")
        return document_import(args);
    if (name == "command.document.export_gcode3mf")
        return unimplemented(name, "needs the plate/export flow");

    // --- command: UI ---------------------------------------------------------------------------
    if (name == "command.ui.message")
        return ui_message(args);
    if (name == "command.ui.notify")
        return ui_notify(args);
    if (name == "command.ui.tab.create")
        return ui_tab_create(args, caller);
    if (name == "command.ui.tab.remove")
        return ui_tab_remove(args, caller);
    if (name == "data.ui.tab.count")
        return ui_tab_count();
    if (name == "data.ui.tab.title")
        return ui_tab_title(args);
    if (name == "command.ui.control.set_value")
        return ui_control_set_value(args, caller);
    if (name == "command.ui.control.set_enabled")
        return ui_control_set_enabled(args, caller);
    if (name == "command.ui.panel.show")
        return unimplemented(name, "a modal panel is the tab builder plus a dialog around it");
    if (name == "command.ui.preferences.register_tab" || name == "command.ui.preferences.open" ||
        name == "command.ui.show_cloud_upload" || name == "command.ui.web_request")
        return unimplemented(name, "preferences, cloud upload and WebView wiring come later");

    // --- command: downloads, packages, events --------------------------------------------------
    if (name == "command.download.start" || name == "command.download.cancel")
        return unimplemented(name, "downloader integration not wired");
    if (name == "data.plugin.packages" || name == "command.plugin.update_check" ||
        name == "command.plugin.download")
        return unimplemented(name, "plugin package manager not wired");
    if (name == "command.events.subscribe" || name == "command.events.unsubscribe")
        return unimplemented(name, "every running plugin already receives ui.control events");

    return ph::rpc_error(ph::kErrNoMethod, "the host has no handler for '" + name + "'");
}

} // namespace plugin_host
