#include "GnomeWindow.h"

#include <adwaita.h>

#include <cstring>
#include <memory>
#include <string>

namespace {

struct AppLaunchOptions {
    bool force_light = false;
    bool force_dark  = false;
    bool demo_mode   = false;
    std::string snapshot_path;
    std::unique_ptr<BurnMail::Gnome::GnomeWindow> main_window;
};

void OnActivate(GtkApplication* app, gpointer user_data) {
    auto* opts = static_cast<AppLaunchOptions*>(user_data);

    AdwStyleManager* sm = adw_style_manager_get_default();
    if (opts->force_dark) {
        adw_style_manager_set_color_scheme(sm, ADW_COLOR_SCHEME_FORCE_DARK);
    } else if (opts->force_light) {
        adw_style_manager_set_color_scheme(sm, ADW_COLOR_SCHEME_FORCE_LIGHT);
    }

    if (!opts->main_window) {
        opts->main_window = std::make_unique<BurnMail::Gnome::GnomeWindow>(
            ADW_APPLICATION(app), opts->demo_mode, opts->snapshot_path);
    }
    opts->main_window->Present();
}

} // namespace

int main(int argc, char* argv[]) {
    AppLaunchOptions opts;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--dark") == 0) {
            opts.force_dark = true;
        } else if (std::strcmp(argv[i], "--light") == 0) {
            opts.force_light = true;
        } else if (std::strcmp(argv[i], "--demo") == 0) {
            opts.demo_mode = true;
        } else if (std::strcmp(argv[i], "--snapshot") == 0 && i + 1 < argc) {
            opts.snapshot_path = argv[++i];
        }
    }

    AdwApplication* app = adw_application_new(
        "top.lincube.BurnMail.Gnome",
        static_cast<GApplicationFlags>(G_APPLICATION_DEFAULT_FLAGS | G_APPLICATION_NON_UNIQUE)
    );
    g_signal_connect(app, "activate", G_CALLBACK(OnActivate), &opts);

    // Strip custom flags before passing argc/argv to GApplication so it doesn't complain
    char* clean_argv[] = { argv[0], nullptr };
    int status = g_application_run(G_APPLICATION(app), 1, clean_argv);
    opts.main_window.reset();
    g_object_unref(app);
    return status;
}
