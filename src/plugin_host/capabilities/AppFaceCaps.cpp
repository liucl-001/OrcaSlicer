#include "AppFaceCaps.hpp"

#include "CapabilityRegistry.hpp"

namespace ph {

void register_app_face_capabilities(CapabilityRegistry& registry)
{
    // --- data: document and plater state -------------------------------------------------------
    registry.add_forwarded("data.document.current_plate_index", Face::Data, ThreadAffinity::Ui,
                           "Index of the plate currently shown in the plater");
    registry.add_forwarded("data.document.plate_printer_model", Face::Data, ThreadAffinity::Ui,
                           "printer_model of the current plate's print config");
    registry.add_forwarded("data.document.default_gcode_file_name", Face::Data, ThreadAffinity::Ui,
                           "File name the plater would use for the next G-code export");
    registry.add_forwarded("data.document.filament_preset", Face::Data, ThreadAffinity::Ui,
                           "Resolved filament_type for a preset name", {"preset"});
    registry.add_forwarded("data.document.all_plates_selected", Face::Data, ThreadAffinity::Ui,
                           "True when every plate is selected in the 3D preview");
    registry.add_forwarded("data.document.gcode_file", Face::Data, ThreadAffinity::Ui,
                           "Path of the G-code file produced by the last slice");
    registry.add_forwarded("data.document.recent_projects", Face::Data, ThreadAffinity::Ui,
                           "Recent projects as JSON");

    // --- command: document ---------------------------------------------------------------------
    registry.add_forwarded("command.document.import", Face::Command, ThreadAffinity::Ui,
                           "Load model files into the plater", {"paths"});
    registry.add_forwarded("command.document.export_gcode3mf", Face::Command, ThreadAffinity::Ui,
                           "Export G-code or 3MF for one plate or all of them",
                           {"file_index", "export_all"});

    // --- command: UI ---------------------------------------------------------------------------
    // Three dialogs collapse into one: the old show_message/show_rich_message/show_error trio
    // differed only in the widget class.
    registry.add_forwarded("command.ui.message", Face::Command, ThreadAffinity::Ui,
                           "Show a message box and return the pressed button id",
                           {"kind", "message"});
    // Replaces show_dialog(): the host instantiates the plugin's XRC panel itself and returns a
    // handle. No wxWindow crosses a process boundary, and the caller gets the dialog result
    // instead of a fire-and-forget `true`.
    registry.add_forwarded("command.ui.panel.show", Face::Command, ThreadAffinity::Ui,
                           "Show a plugin panel from XRC, modal or modeless", {"title", "xrc"});
    registry.add_forwarded("command.ui.tab.create", Face::Command, ThreadAffinity::Ui,
                           "Insert a tab hosting a plugin panel", {"title", "xrc"});
    registry.add_forwarded("command.ui.tab.remove", Face::Command, ThreadAffinity::Ui,
                           "Remove a tab previously created by a plugin", {"index"});
    registry.add_forwarded("data.ui.tab.title", Face::Data, ThreadAffinity::Ui,
                           "Title of a tab", {"index"});
    registry.add_forwarded("data.ui.tab.count", Face::Data, ThreadAffinity::Ui,
                           "Number of tabs in the main notebook");
    registry.add_forwarded("command.ui.preferences.register_tab", Face::Command, ThreadAffinity::Ui,
                           "Add a plugin tab to the preferences dialog", {"title", "xrc"});
    registry.add_forwarded("command.ui.preferences.open", Face::Command, ThreadAffinity::Ui,
                           "Open the preferences dialog");
    registry.add_forwarded("command.ui.notify", Face::Command, ThreadAffinity::Ui,
                           "Push a notification (level: info|warning|error)", {"level", "message"});
    registry.add_forwarded("command.ui.show_cloud_upload", Face::Command, ThreadAffinity::Ui,
                           "Bring up the cloud upload page with a preselected entry", {"name"});
    // Replaces handler_web_request(): the host runs the request and posts the response back to the
    // owning WebView, instead of the plugin mutating a wxWebView it was handed.
    registry.add_forwarded("command.ui.web_request", Face::Command, ThreadAffinity::Ui,
                           "Run a UI-defined web request and post the reply to its WebView",
                           {"plugin", "payload"});

    // --- command: downloads --------------------------------------------------------------------
    // Progress and completion travel on the event channel; the old signature passed a function
    // pointer plus a context pointer straight into the plugin.
    registry.add_forwarded("command.download.start", Face::Command, ThreadAffinity::Any,
                           "Start a download, returns {id}", {"url"});
    registry.add_forwarded("command.download.cancel", Face::Command, ThreadAffinity::Any,
                           "Cancel a running download", {"id"});

    // --- command: plugin packages --------------------------------------------------------------
    registry.add_forwarded("data.plugin.packages", Face::Data, ThreadAffinity::Any,
                           "Installed plugin packages");
    registry.add_forwarded("command.plugin.update_check", Face::Command, ThreadAffinity::Any,
                           "Check the plugin manifest for updates");
    registry.add_forwarded("command.plugin.download", Face::Command, ThreadAffinity::Any,
                           "Download and install a plugin package", {"name"});

    // --- command: event channel ----------------------------------------------------------------
    registry.add_forwarded("command.events.subscribe", Face::Command, ThreadAffinity::Any,
                           "Subscribe to host events by topic", {"topics"});
    registry.add_forwarded("command.events.unsubscribe", Face::Command, ThreadAffinity::Any,
                           "Unsubscribe from host events", {"topics"});
}

} // namespace ph
