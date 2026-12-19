#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include <QObject>
#include <QThread>
#include <QTimer>
#include <QVector>
#include <memory>

class WifiManager : public QObject
{
    Q_OBJECT

public:
    enum class Security { Unknown, Open, Encrypted };
    enum class Action { AutoConnectOn, AutoConnectOff, Disconnect, Forget };
    struct Network {
        QString name;
        Security security;
        int strength;
        bool connected;
        QString path;
        bool saved;
        QString ipv4;
        bool autoConnect;
        bool immutable;
    };

    explicit WifiManager(QObject *parent = nullptr);
    ~WifiManager() override;

    void setActive(bool active);
    void setEnabled(bool enabled);
    void refresh();
    void selectNetwork(const Network &network);
    void submitPassword(const QString &password);
    void cancelConnection();
    void manageNetwork(const QString &path, Action action);

signals:
    void actionFinished(const QString &path, Action action, bool success);
    void passwordRequired(const QString &name);
    void connecting();
    void connectionFinished(const QString &error);
    void busyChanged(const QString &message);
    void updated(bool available, bool enabled, const QVector<Network> &networks,
                 const QString &error);

private:
    class WifiAgent;
    enum class Request { Status, Scan, Enable, Disable };
    void request(Request action);
    void startConnection(const QString &password);

    Network selected_{};
    std::shared_ptr<WifiAgent> agent_;

    QThread thread_;
    QObject *worker_ = nullptr;
    QTimer timer_;
    bool active_ = false;
    bool busy_ = false;
    bool changing_ = false;
    bool powered_ = false;
    Request pending_ = Request::Status;
};

Q_DECLARE_METATYPE(WifiManager::Network)

#endif
