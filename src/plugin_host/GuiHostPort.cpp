#include "GuiHostPort.hpp"

#include <string>
#include <vector>

#include <boost/filesystem.hpp>
#include <boost/log/trivial.hpp>
#include <nlohmann/json.hpp>
#include <wx/app.h>
#include <wx/arrstr.h>

#include "slic3r/GUI/GUI_App.hpp"
#include "slic3r/GUI/MainFrame.hpp"
#include "slic3r/GUI/MsgDialog.hpp"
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

} // namespace

ph::RpcResult GuiHostPort::invoke(ph::Face face, const std::string& name,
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
    if (name == "command.ui.panel.show")
        return unimplemented(name, "needs the XRC panel loader");
    if (name == "command.ui.tab.create" || name == "command.ui.tab.remove" ||
        name == "data.ui.tab.title" || name == "data.ui.tab.count" ||
        name == "command.ui.preferences.register_tab" || name == "command.ui.preferences.open" ||
        name == "command.ui.show_cloud_upload" || name == "command.ui.web_request")
        return unimplemented(name, "notebook and WebView wiring comes after the first slice");

    // --- command: downloads, packages, events --------------------------------------------------
    if (name == "command.download.start" || name == "command.download.cancel")
        return unimplemented(name, "downloader integration not wired");
    if (name == "data.plugin.packages" || name == "command.plugin.update_check" ||
        name == "command.plugin.download")
        return unimplemented(name, "plugin package manager not wired");
    if (name == "command.events.subscribe" || name == "command.events.unsubscribe")
        return unimplemented(name, "event channel not wired");

    return ph::rpc_error(ph::kErrNoMethod, "the host has no handler for '" + name + "'");
}

} // namespace plugin_host
