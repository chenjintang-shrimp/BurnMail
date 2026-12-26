#pragma once

#include <gio/gio.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace BurnMail::LinuxCommon {

/**
 * Native Linux Freedesktop D-Bus Notifications (`org.freedesktop.Notifications`)
 * + AppIndicator / StatusNotifierItem (`org.kde.StatusNotifierItem` + `com.canonical.dbusmenu`)
 * built directly on GLib GDBus (zero extra libraries beyond GTK4 / GIO).
 */
class LinuxDbusTrayNotifier {
public:
    struct Callbacks {
        std::function<void()> on_restore;
        std::function<void()> on_sync;
        std::function<void()> on_quit;
    };

    LinuxDbusTrayNotifier() = default;
    ~LinuxDbusTrayNotifier() { Shutdown(); }

    LinuxDbusTrayNotifier(const LinuxDbusTrayNotifier&) = delete;
    LinuxDbusTrayNotifier& operator=(const LinuxDbusTrayNotifier&) = delete;

    bool Initialize(
        const std::string& app_id,
        const std::string& display_name,
        const std::string& icon_name,
        Callbacks          callbacks)
    {
        Shutdown();
        app_id_       = app_id;
        display_name_ = display_name;
        icon_name_    = icon_name.empty() ? "mail-unread" : icon_name;
        callbacks_    = std::move(callbacks);
        alive_        = std::make_shared<std::atomic<bool>>(true);

        GError* err = nullptr;
        bus_ = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &err);
        if (!bus_) {
            g_clear_error(&err);
            return false;
        }

        RegisterStatusNotifierObject();
        RegisterDbusMenuObject();
        RegisterWithWatcherAsync();
        return true;
    }

    void Shutdown() {
        if (alive_) {
            alive_->store(false, std::memory_order_release);
        }
        if (bus_) {
            if (sni_reg_id_ != 0) {
                g_dbus_connection_unregister_object(bus_, sni_reg_id_);
                sni_reg_id_ = 0;
            }
            if (menu_reg_id_ != 0) {
                g_dbus_connection_unregister_object(bus_, menu_reg_id_);
                menu_reg_id_ = 0;
            }
            g_object_unref(bus_);
            bus_ = nullptr;
        }
        if (sni_node_info_) {
            g_dbus_node_info_unref(sni_node_info_);
            sni_node_info_ = nullptr;
        }
        if (menu_node_info_) {
            g_dbus_node_info_unref(menu_node_info_);
            menu_node_info_ = nullptr;
        }
        watcher_registered_ = false;
    }

    [[nodiscard]] bool IsConnected() const noexcept { return bus_ != nullptr; }
    [[nodiscard]] bool HasTrayWatcher() const noexcept { return watcher_registered_; }

    /**
     * Dispatches a native Freedesktop desktop notification via
     * `org.freedesktop.Notifications.Notify` on the session D-Bus.
     */
    void ShowNotification(const std::string& title, const std::string& body, int32_t timeout_ms = 5000) {
        if (!bus_) return;

        GVariantBuilder actions_b;
        g_variant_builder_init(&actions_b, G_VARIANT_TYPE("as"));
        g_variant_builder_add(&actions_b, "s", "default");
        g_variant_builder_add(&actions_b, "s", "Open");

        GVariantBuilder hints_b;
        g_variant_builder_init(&hints_b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&hints_b, "{sv}", "category", g_variant_new_string("email.arrived"));
        g_variant_builder_add(&hints_b, "{sv}", "desktop-entry", g_variant_new_string(app_id_.c_str()));
        g_variant_builder_add(&hints_b, "{sv}", "urgency", g_variant_new_byte(1));

        GVariant* params = g_variant_new(
            "(susssasa{sv}i)",
            display_name_.c_str(),
            static_cast<guint32>(0),
            icon_name_.c_str(),
            title.c_str(),
            body.c_str(),
            &actions_b,
            &hints_b,
            static_cast<gint32>(timeout_ms));

        g_dbus_connection_call(
            bus_,
            "org.freedesktop.Notifications",
            "/org/freedesktop/Notifications",
            "org.freedesktop.Notifications",
            "Notify",
            params,
            G_VARIANT_TYPE("(u)"),
            G_DBUS_CALL_FLAGS_NONE,
            3000,
            nullptr,
            nullptr,
            nullptr);
    }

private:
    static constexpr const char* kSniPath  = "/StatusNotifierItem";
    static constexpr const char* kMenuPath = "/StatusNotifierItem/Menu";

    void RegisterStatusNotifierObject() {
        static const char* kSniXml = R"XML(
<node>
  <interface name="org.kde.StatusNotifierItem">
    <property name="Category" type="s" access="read"/>
    <property name="Id" type="s" access="read"/>
    <property name="Title" type="s" access="read"/>
    <property name="Status" type="s" access="read"/>
    <property name="IconName" type="s" access="read"/>
    <property name="ToolTip" type="(sa(iiay)ss)" access="read"/>
    <property name="ItemIsMenu" type="b" access="read"/>
    <property name="Menu" type="o" access="read"/>
    <method name="Activate">
      <arg name="x" type="i" direction="in"/>
      <arg name="y" type="i" direction="in"/>
    </method>
    <method name="SecondaryActivate">
      <arg name="x" type="i" direction="in"/>
      <arg name="y" type="i" direction="in"/>
    </method>
    <method name="ContextMenu">
      <arg name="x" type="i" direction="in"/>
      <arg name="y" type="i" direction="in"/>
    </method>
    <method name="Scroll">
      <arg name="delta" type="i" direction="in"/>
      <arg name="orientation" type="s" direction="in"/>
    </method>
  </interface>
</node>
)XML";
        GError* err = nullptr;
        sni_node_info_ = g_dbus_node_info_new_for_xml(kSniXml, &err);
        if (!sni_node_info_) {
            g_clear_error(&err);
            return;
        }

        static const GDBusInterfaceVTable kSniVTable = {
            &LinuxDbusTrayNotifier::OnSniMethodCall,
            &LinuxDbusTrayNotifier::OnSniGetProperty,
            nullptr,
            { nullptr }
        };

        sni_reg_id_ = g_dbus_connection_register_object(
            bus_,
            kSniPath,
            sni_node_info_->interfaces[0],
            &kSniVTable,
            this,
            nullptr,
            &err);
        g_clear_error(&err);
    }

    void RegisterDbusMenuObject() {
        static const char* kMenuXml = R"XML(
<node>
  <interface name="com.canonical.dbusmenu">
    <property name="Version" type="u" access="read"/>
    <property name="Status" type="s" access="read"/>
    <method name="GetLayout">
      <arg name="parentId" type="i" direction="in"/>
      <arg name="recursionDepth" type="i" direction="in"/>
      <arg name="propertyNames" type="as" direction="in"/>
      <arg name="revision" type="u" direction="out"/>
      <arg name="layout" type="(ia{sv}av)" direction="out"/>
    </method>
    <method name="Event">
      <arg name="id" type="i" direction="in"/>
      <arg name="eventId" type="s" direction="in"/>
      <arg name="data" type="v" direction="in"/>
      <arg name="timestamp" type="u" direction="in"/>
    </method>
    <method name="AboutToShow">
      <arg name="id" type="i" direction="in"/>
      <arg name="needUpdate" type="b" direction="out"/>
    </method>
  </interface>
</node>
)XML";
        GError* err = nullptr;
        menu_node_info_ = g_dbus_node_info_new_for_xml(kMenuXml, &err);
        if (!menu_node_info_) {
            g_clear_error(&err);
            return;
        }

        static const GDBusInterfaceVTable kMenuVTable = {
            &LinuxDbusTrayNotifier::OnMenuMethodCall,
            &LinuxDbusTrayNotifier::OnMenuGetProperty,
            nullptr,
            { nullptr }
        };

        menu_reg_id_ = g_dbus_connection_register_object(
            bus_,
            kMenuPath,
            menu_node_info_->interfaces[0],
            &kMenuVTable,
            this,
            nullptr,
            &err);
        g_clear_error(&err);
    }

    void RegisterWithWatcherAsync() {
        if (!bus_ || sni_reg_id_ == 0) return;
        struct RegCtx {
            LinuxDbusTrayNotifier* self;
            std::shared_ptr<std::atomic<bool>> alive;
        };
        auto* ctx = new RegCtx{ this, alive_ };
        g_dbus_connection_call(
            bus_,
            "org.kde.StatusNotifierWatcher",
            "/StatusNotifierWatcher",
            "org.kde.StatusNotifierWatcher",
            "RegisterStatusNotifierItem",
            g_variant_new("(s)", kSniPath),
            nullptr,
            G_DBUS_CALL_FLAGS_NONE,
            2500,
            nullptr,
            +[](GObject* src, GAsyncResult* res, gpointer ud) {
                std::unique_ptr<RegCtx> c(static_cast<RegCtx*>(ud));
                GError* err = nullptr;
                GVariant* ret = g_dbus_connection_call_finish(G_DBUS_CONNECTION(src), res, &err);
                if (ret) {
                    g_variant_unref(ret);
                    if (c->alive && c->alive->load(std::memory_order_acquire)) {
                        c->self->watcher_registered_ = true;
                    }
                }
                g_clear_error(&err);
            },
            ctx);
    }

    static void OnSniMethodCall(
        GDBusConnection*, const gchar*, const gchar*, const gchar*,
        const gchar* method_name, GVariant*, GDBusMethodInvocation* inv, gpointer ud)
    {
        auto* self = static_cast<LinuxDbusTrayNotifier*>(ud);
        if (g_strcmp0(method_name, "Activate") == 0 || g_strcmp0(method_name, "ContextMenu") == 0) {
            if (self->callbacks_.on_restore) self->callbacks_.on_restore();
        } else if (g_strcmp0(method_name, "SecondaryActivate") == 0) {
            if (self->callbacks_.on_sync) self->callbacks_.on_sync();
        }
        g_dbus_method_invocation_return_value(inv, nullptr);
    }

    static GVariant* OnSniGetProperty(
        GDBusConnection*, const gchar*, const gchar*, const gchar*,
        const gchar* prop_name, GError**, gpointer ud)
    {
        auto* self = static_cast<LinuxDbusTrayNotifier*>(ud);
        if (g_strcmp0(prop_name, "Category") == 0)   return g_variant_new_string("Communications");
        if (g_strcmp0(prop_name, "Id") == 0)         return g_variant_new_string(self->app_id_.c_str());
        if (g_strcmp0(prop_name, "Title") == 0)      return g_variant_new_string(self->display_name_.c_str());
        if (g_strcmp0(prop_name, "Status") == 0)     return g_variant_new_string("Active");
        if (g_strcmp0(prop_name, "IconName") == 0)   return g_variant_new_string(self->icon_name_.c_str());
        if (g_strcmp0(prop_name, "ItemIsMenu") == 0) return g_variant_new_boolean(FALSE);
        if (g_strcmp0(prop_name, "Menu") == 0)       return g_variant_new_object_path(kMenuPath);
        if (g_strcmp0(prop_name, "ToolTip") == 0) {
            GVariantBuilder empty_pix;
            g_variant_builder_init(&empty_pix, G_VARIANT_TYPE("a(iiay)"));
            return g_variant_new(
                "(sa(iiay)ss)",
                self->icon_name_.c_str(),
                &empty_pix,
                self->display_name_.c_str(),
                "BurnMail — IMAP IDLE background sync active");
        }
        return nullptr;
    }

    static GVariant* MakeMenuItemVariant(gint32 id, const char* label, bool is_sep = false) {
        GVariantBuilder props;
        g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
        if (is_sep) {
            g_variant_builder_add(&props, "{sv}", "type", g_variant_new_string("separator"));
        } else {
            g_variant_builder_add(&props, "{sv}", "label", g_variant_new_string(label));
            g_variant_builder_add(&props, "{sv}", "enabled", g_variant_new_boolean(TRUE));
            g_variant_builder_add(&props, "{sv}", "visible", g_variant_new_boolean(TRUE));
        }
        GVariantBuilder empty_children;
        g_variant_builder_init(&empty_children, G_VARIANT_TYPE("av"));
        return g_variant_new("(ia{sv}av)", id, &props, &empty_children);
    }

    static void OnMenuMethodCall(
        GDBusConnection*, const gchar*, const gchar*, const gchar*,
        const gchar* method_name, GVariant* params, GDBusMethodInvocation* inv, gpointer ud)
    {
        auto* self = static_cast<LinuxDbusTrayNotifier*>(ud);
        if (g_strcmp0(method_name, "GetLayout") == 0) {
            GVariantBuilder root_props;
            g_variant_builder_init(&root_props, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&root_props, "{sv}", "children-display", g_variant_new_string("submenu"));

            GVariantBuilder children;
            g_variant_builder_init(&children, G_VARIANT_TYPE("av"));
            g_variant_builder_add(&children, "v", MakeMenuItemVariant(1, "Open BurnMail"));
            g_variant_builder_add(&children, "v", MakeMenuItemVariant(2, "Sync Now"));
            g_variant_builder_add(&children, "v", MakeMenuItemVariant(3, nullptr, true));
            g_variant_builder_add(&children, "v", MakeMenuItemVariant(4, "Quit BurnMail"));

            GVariant* layout = g_variant_new("(ia{sv}av)", 0, &root_props, &children);
            g_dbus_method_invocation_return_value(inv, g_variant_new("(u@(ia{sv}av))", static_cast<guint32>(1), layout));
            return;
        }
        if (g_strcmp0(method_name, "Event") == 0) {
            gint32 id = 0;
            const gchar* ev_id = nullptr;
            GVariant* data = nullptr;
            guint32 ts = 0;
            g_variant_get(params, "(isvu)", &id, &ev_id, &data, &ts);
            if (data) g_variant_unref(data);
            if (g_strcmp0(ev_id, "clicked") == 0) {
                if (id == 1 && self->callbacks_.on_restore)      self->callbacks_.on_restore();
                else if (id == 2 && self->callbacks_.on_sync)    self->callbacks_.on_sync();
                else if (id == 4 && self->callbacks_.on_quit)    self->callbacks_.on_quit();
            }
            g_dbus_method_invocation_return_value(inv, nullptr);
            return;
        }
        if (g_strcmp0(method_name, "AboutToShow") == 0) {
            g_dbus_method_invocation_return_value(inv, g_variant_new("(b)", FALSE));
            return;
        }
        g_dbus_method_invocation_return_value(inv, nullptr);
    }

    static GVariant* OnMenuGetProperty(
        GDBusConnection*, const gchar*, const gchar*, const gchar*,
        const gchar* prop_name, GError**, gpointer)
    {
        if (g_strcmp0(prop_name, "Version") == 0) return g_variant_new_uint32(3);
        if (g_strcmp0(prop_name, "Status") == 0)  return g_variant_new_string("normal");
        return nullptr;
    }

    std::string app_id_;
    std::string display_name_;
    std::string icon_name_;
    Callbacks   callbacks_;

    GDBusConnection* bus_                = nullptr;
    GDBusNodeInfo*   sni_node_info_      = nullptr;
    GDBusNodeInfo*   menu_node_info_     = nullptr;
    guint            sni_reg_id_         = 0;
    guint            menu_reg_id_        = 0;
    bool             watcher_registered_ = false;
    std::shared_ptr<std::atomic<bool>> alive_;
};

} // namespace BurnMail::LinuxCommon
