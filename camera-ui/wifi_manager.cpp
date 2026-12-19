#include <gio/gio.h>

#include "wifi_manager.h"

#include <QDebug>
#include <algorithm>
#include <memory>

namespace {
using Variant = std::unique_ptr<GVariant, decltype(&g_variant_unref)>;
constexpr auto wifiPath = "/net/connman/technology/wifi";
constexpr auto technology = "net.connman.Technology";
constexpr auto manager = "net.connman.Manager";

struct Status {
    bool available = false;
    bool enabled = false;
    QVector<WifiManager::Network> networks;
    QString error;
};

Variant call(GDBusConnection *bus, const char *path, const char *interface,
             const char *method, GVariant *args, const char *type, int timeout = 4000)
{
    GError *error = nullptr;
    Variant result(g_dbus_connection_call_sync(bus, "net.connman", path, interface,
                   method, args, G_VARIANT_TYPE(type), G_DBUS_CALL_FLAGS_NONE,
                   timeout, nullptr, &error), g_variant_unref);
    if (error) {
        qWarning() << "ConnMan" << method << error->message;
        g_error_free(error);
    }
    return result;
}

QVector<WifiManager::Network> parseServices(GVariant *reply)
{
    QVector<WifiManager::Network> networks;
    Variant services(g_variant_get_child_value(reply, 0), g_variant_unref);
    GVariantIter iter;
    g_variant_iter_init(&iter, services.get());
    const char *path;
    GVariant *props;
    while (g_variant_iter_next(&iter, "(&o@a{sv})", &path, &props)) {
        Variant properties(props, g_variant_unref);
        const char *type = nullptr;
        if (!g_variant_lookup(props, "Type", "&s", &type) || !g_str_equal(type, "wifi"))
            continue;

        const char *state = "";
        g_variant_lookup(props, "State", "&s", &state);
        const bool connected = g_str_equal(state, "ready") || g_str_equal(state, "online");
        guint8 strength = 0;
        if (!g_variant_lookup(props, "Strength", "y", &strength) && !connected)
            continue;

        const char *name = nullptr;
        if (!g_variant_lookup(props, "Name", "&s", &name) || !*name)
            name = "隐藏网络";
        auto security = WifiManager::Security::Unknown;
        Variant modes(g_variant_lookup_value(props, "Security", G_VARIANT_TYPE("as")),
                      g_variant_unref);
        if (modes) {
            GVariantIter values;
            g_variant_iter_init(&values, modes.get());
            const char *mode;
            while (g_variant_iter_next(&values, "&s", &mode)) {
                if (g_str_equal(mode, "wps"))
                    continue;
                security = g_str_equal(mode, "none") ? WifiManager::Security::Open
                                                     : WifiManager::Security::Encrypted;
                break;
            }
        }
        gboolean favorite = FALSE;
        g_variant_lookup(props, "Favorite", "b", &favorite);
        gboolean autoConnect = FALSE, immutable = FALSE;
        g_variant_lookup(props, "AutoConnect", "b", &autoConnect);
        g_variant_lookup(props, "Immutable", "b", &immutable);
        Variant ipv4(g_variant_lookup_value(props, "IPv4", G_VARIANT_TYPE_VARDICT),
                     g_variant_unref);
        const char *address = nullptr;
        if (ipv4)
            g_variant_lookup(ipv4.get(), "Address", "&s", &address);
        networks.append({QString::fromUtf8(name), security, strength, connected,
                         QString::fromUtf8(path), bool(favorite), QString::fromUtf8(address),
                         bool(autoConnect), bool(immutable)});
    }
    std::stable_sort(networks.begin(), networks.end(),
                     [](const WifiManager::Network &a, const WifiManager::Network &b) {
        return a.connected != b.connected ? a.connected : a.strength > b.strength;
    });
    return networks;
}

void readStatus(GDBusConnection *bus, Status &status)
{
    status.available = false;
    status.enabled = false;
    auto reply = call(bus, "/", manager, "GetTechnologies", nullptr, "(a(oa{sv}))");
    if (!reply)
        return;
    Variant technologies(g_variant_get_child_value(reply.get(), 0), g_variant_unref);
    GVariantIter iter;
    g_variant_iter_init(&iter, technologies.get());
    const char *path;
    GVariant *props;
    while (g_variant_iter_next(&iter, "(&o@a{sv})", &path, &props)) {
        Variant properties(props, g_variant_unref);
        if (g_str_equal(path, wifiPath)) {
            gboolean powered = FALSE;
            status.available = g_variant_lookup(props, "Powered", "b", &powered);
            status.enabled = powered;
            return;
        }
    }
}

enum class Result { Connected, PasswordRequired, InvalidKey, Timeout, Canceled, Failed };
constexpr auto agentPath = "/com/tspi/Camera/WifiAgent";
constexpr auto service = "net.connman.Service";
constexpr auto xml = R"xml(
<node><interface name="net.connman.Agent">
  <method name="RequestInput">
    <arg type="o" direction="in"/><arg type="a{sv}" direction="in"/>
    <arg type="a{sv}" direction="out"/>
  </method>
  <method name="ReportError"><arg type="o" direction="in"/><arg type="s" direction="in"/></method>
  <method name="Cancel"/>
  <method name="Release"/>
</interface></node>)xml";

struct Attempt {
    QByteArray owner;
    QByteArray path;
    QByteArray password;
    GCancellable *cancel;
    GMainLoop *loop;
    Result result = Result::Failed;
    bool supplied = false;
};

void handleAgent(GDBusConnection *, const char *sender, const char *, const char *,
                 const char *method, GVariant *args, GDBusMethodInvocation *inv, void *data)
{
    auto &a = *static_cast<Attempt *>(data);
    const char *path = nullptr;
    if (g_variant_n_children(args))
        g_variant_get_child(args, 0, "&o", &path);
    if (a.owner != sender || (path && a.path != path) || g_cancellable_is_cancelled(a.cancel)) {
        g_dbus_method_invocation_return_dbus_error(inv, "net.connman.Agent.Error.Canceled",
                                                   "No matching request");
        return;
    }
    if (g_str_equal(method, "RequestInput")) {
        GVariant *fields = g_variant_get_child_value(args, 1);
        GVariant *passphrase = g_variant_lookup_value(fields, "Passphrase", nullptr);
        g_variant_unref(fields);
        if (passphrase) {
            g_variant_unref(passphrase);
            if (!a.password.isEmpty() && !a.supplied) {
                GVariantBuilder reply;
                g_variant_builder_init(&reply, G_VARIANT_TYPE_VARDICT);
                g_variant_builder_add(&reply, "{sv}", "Passphrase",
                                      g_variant_new_string(a.password.constData()));
                a.supplied = true;
                g_dbus_method_invocation_return_value(inv, g_variant_new("(a{sv})", &reply));
                return;
            }
            a.result = a.supplied ? Result::InvalidKey : Result::PasswordRequired;
        }
        g_dbus_method_invocation_return_dbus_error(inv, "net.connman.Agent.Error.Canceled",
                                                   "Input unavailable");
        return;
    }
    if (g_str_equal(method, "ReportError")) {
        const char *reason;
        g_variant_get_child(args, 1, "&s", &reason);
        if (g_str_equal(reason, "invalid-key") || g_str_equal(reason, "auth-failed"))
            a.result = Result::InvalidKey;
        else if (g_str_equal(reason, "operation-timeout"))
            a.result = Result::Timeout;
    } else if (a.result == Result::Failed) {
        a.result = Result::Canceled;
        g_cancellable_cancel(a.cancel);
    }
    g_dbus_method_invocation_return_value(inv, nullptr);
}

void onConnected(GObject *source, GAsyncResult *async, void *data)
{
    auto &a = *static_cast<Attempt *>(data);
    GError *error = nullptr;
    auto *reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), async, &error);
    if (reply) {
        a.result = Result::Connected;
        g_variant_unref(reply);
    } else {
        gchar *name = g_dbus_error_get_remote_error(error);
        if (g_strcmp0(name, "net.connman.Error.AlreadyConnected") == 0)
            a.result = Result::Connected;
        else if (a.result == Result::Failed) {
            if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) ||
                g_strcmp0(name, "net.connman.Error.OperationTimeout") == 0)
                a.result = Result::Timeout;
            else if (g_strcmp0(name, "net.connman.Error.InvalidKey") == 0)
                a.result = Result::InvalidKey;
            else if (g_cancellable_is_cancelled(a.cancel))
                a.result = Result::Canceled;
        }
        g_free(name);
        g_error_free(error);
    }
    g_main_loop_quit(a.loop);
}

Result connectService(GDBusConnection *bus, Attempt &a)
{
    // Pin both calls and callbacks to the unique owner of net.connman.
    auto *owner = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner",
        g_variant_new("(s)", "net.connman"), G_VARIANT_TYPE("(s)"),
        G_DBUS_CALL_FLAGS_NONE, 3000, a.cancel, nullptr);
    if (!owner)
        return Result::Failed;
    const char *name;
    g_variant_get(owner, "(&s)", &name);
    a.owner = name;
    g_variant_unref(owner);

    static const GDBusInterfaceVTable handlers = {handleAgent, nullptr, nullptr, {}};
    auto *node = g_dbus_node_info_new_for_xml(xml, nullptr);
    guint id = g_dbus_connection_register_object(bus, agentPath, node->interfaces[0],
                                                  &handlers, &a, nullptr, nullptr);
    g_dbus_node_info_unref(node);
    if (!id)
        return Result::Failed;

    auto registration = [&](const char *method) {
        auto *reply = g_dbus_connection_call_sync(bus, a.owner, "/", manager, method,
            g_variant_new("(o)", agentPath), G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_NONE,
            3000, nullptr, nullptr);
        if (!reply)
            return false;
        g_variant_unref(reply);
        return true;
    };
    if (registration("RegisterAgent")) {
        if (!g_cancellable_is_cancelled(a.cancel)) {
            // Connect waits for RequestInput. Dispatch both on this worker's context.
            g_dbus_connection_call(bus, a.owner, a.path, service, "Connect", nullptr,
                G_VARIANT_TYPE_UNIT, G_DBUS_CALL_FLAGS_NONE, 60000, a.cancel, onConnected, &a);
            g_main_loop_run(a.loop);
            if (a.result == Result::Timeout || a.result == Result::Canceled)
                g_dbus_connection_call(bus, a.owner, a.path, service, "Disconnect", nullptr,
                    nullptr, G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, nullptr, nullptr);
        }
        registration("UnregisterAgent");
    }
    g_dbus_connection_unregister_object(bus, id);
    return a.result;
}
} // namespace

// One agent per connection attempt. Only cancel() runs on the UI thread.
class WifiManager::WifiAgent
{
public:
    WifiAgent() : cancel_(g_cancellable_new()) {}
    ~WifiAgent() { g_object_unref(cancel_); }
    void cancel() { g_cancellable_cancel(cancel_); }
    Result run(const QString &path, const QString &password);

private:
    Q_DISABLE_COPY(WifiAgent)
    GCancellable *cancel_;
};

Result WifiManager::WifiAgent::run(const QString &path, const QString &password)
{
    auto *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, cancel_, nullptr);
    if (!bus)
        return Result::Failed;
    auto *context = g_main_context_new();
    g_main_context_push_thread_default(context);
    Attempt attempt;
    attempt.path = path.toUtf8();
    attempt.password = password.toUtf8();
    attempt.cancel = cancel_;
    attempt.loop = g_main_loop_new(context, FALSE);
    const Result result = connectService(bus, attempt);
    attempt.password.fill(0);
    g_main_loop_unref(attempt.loop);
    g_main_context_pop_thread_default(context);
    g_main_context_unref(context);
    g_object_unref(bus);
    return result;
}

WifiManager::WifiManager(QObject *parent)
    : QObject(parent)
{
    timer_.setInterval(3000);
    connect(&timer_, &QTimer::timeout, this, [this]() { request(Request::Status); });
}

WifiManager::~WifiManager()
{
    cancelConnection();
    thread_.quit();
    thread_.wait();
}

void WifiManager::setActive(bool active)
{
    if (active_ == active)
        return;
    active_ = active;
    if (active) {
        timer_.start();
        if (selected_.path.isEmpty()) {
            refresh();
        } else {
            // Returning from password entry only needs the latest service states.
            selected_ = Network{};
            request(Request::Status);
        }
    } else {
        timer_.stop();
    }
}

void WifiManager::setEnabled(bool enabled)
{
    request(enabled ? Request::Enable : Request::Disable);
}

void WifiManager::refresh()
{
    request(Request::Scan);
}

void WifiManager::selectNetwork(const Network &network)
{
    if (!active_ || agent_ || changing_ || network.connected || network.path.isEmpty() ||
        network.security == Security::Unknown)
        return;
    selected_ = network;
    if (network.security == Security::Encrypted && !network.saved)
        emit passwordRequired(network.name);
    else
        startConnection(QString());
}

void WifiManager::submitPassword(const QString &password)
{
    if (!password.isEmpty() && !selected_.path.isEmpty())
        startConnection(password);
}

void WifiManager::cancelConnection()
{
    if (agent_) {
        agent_->cancel();
        agent_.reset();
    }
}

void WifiManager::startConnection(const QString &password)
{
    if (agent_ || !worker_)
        return;
    agent_ = std::make_shared<WifiAgent>();
    const auto agent = agent_;
    const auto path = selected_.path;
    emit connecting();
    QMetaObject::invokeMethod(worker_, [this, agent, path, password]() {
        const auto result = agent->run(path, password);
        QMetaObject::invokeMethod(this, [this, agent, result]() {
            if (agent_ != agent)
                return;
            agent_.reset();
            if (result == Result::Connected) {
                if (active_) {
                    selected_ = Network{};
                    request(Request::Status);
                }
                emit connectionFinished(QString());
                return;
            }
            if (result == Result::PasswordRequired || result == Result::InvalidKey) {
                emit passwordRequired(selected_.name);
                emit connectionFinished(result == Result::InvalidKey ?
                    QStringLiteral("密码错误，请重试") : QStringLiteral("请输入密码"));
            } else {
                if (active_)
                    timer_.start();
                emit connectionFinished(result == Result::Timeout ? QStringLiteral("连接超时") :
                    result == Result::Canceled ? QStringLiteral("连接已取消") :
                                                 QStringLiteral("连接失败，请重试"));
            }
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void WifiManager::manageNetwork(const QString &path, Action action)
{
    if (!active_ || !worker_ || agent_ || changing_ || path.isEmpty())
        return;
    changing_ = true;
    emit busyChanged(QStringLiteral("正在处理…"));
    QMetaObject::invokeMethod(worker_, [this, path, action]() {
        bool success = false;
        auto *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
        if (bus) {
            const char *method = "SetProperty";
            GVariant *args = nullptr;
            if (action == Action::Disconnect)
                method = "Disconnect";
            else if (action == Action::Forget)
                method = "Remove";
            else
                args = g_variant_new("(sv)", "AutoConnect",
                                     g_variant_new_boolean(action == Action::AutoConnectOn));
            success = bool(call(bus, path.toUtf8().constData(), service,
                                method, args, "()", 8000));
            g_object_unref(bus);
        }
        QMetaObject::invokeMethod(this, [this, path, action, success]() {
            changing_ = false;
            emit actionFinished(path, action, success);
            request(Request::Status);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void WifiManager::request(Request action)
{
    if (!active_ || agent_ || changing_)
        return;
    if (!worker_) {
        worker_ = new QObject;
        worker_->moveToThread(&thread_);
        connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
        thread_.start();
    }
    if (action != Request::Status)
        emit busyChanged(action == Request::Scan ? QStringLiteral("正在刷新…")
                                                 : QStringLiteral("正在切换…"));

    if (busy_) {
        if (action != Request::Status && pending_ == Request::Status)
            pending_ = action;
        return;
    }
    busy_ = true;
    const bool wasPowered = powered_;
    QMetaObject::invokeMethod(worker_, [this, action, wasPowered]() {
        Status status;
        GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
        if (bus) {
            const bool toggle = action == Request::Enable || action == Request::Disable;
            if (toggle) {
                auto *args = g_variant_new("(sv)", "Powered",
                                           g_variant_new_boolean(action == Request::Enable));
                if (!call(bus, wifiPath, technology, "SetProperty", args, "()", 10000))
                    status.error = QStringLiteral("切换失败");
            }
            readStatus(bus, status);
            if (status.enabled && (action == Request::Scan || action == Request::Enable ||
                                   (!wasPowered && action == Request::Status))) {
                if (!call(bus, wifiPath, technology, "Scan", nullptr, "()", 20000))
                    status.error = QStringLiteral("扫描失败，请刷新");
                readStatus(bus, status);
            }
            if (status.enabled) {
                auto reply = call(bus, "/", manager, "GetServices", nullptr, "(a(oa{sv}))");
                if (reply)
                    status.networks = parseServices(reply.get());
                else
                    status.error = QStringLiteral("读取网络失败");
            }
            g_object_unref(bus);
        }
        if (!status.available)
            status.error = QStringLiteral("Wi-Fi 不可用");
        QMetaObject::invokeMethod(this, [this, status]() {
            busy_ = false;
            powered_ = status.enabled;
            if (agent_ || changing_)
                return;
            if (pending_ != Request::Status) {
                const Request next = pending_;
                pending_ = Request::Status;
                if (active_) {
                    request(next);
                    return;
                }
            }
            emit updated(status.available, status.enabled, status.networks, status.error);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}
