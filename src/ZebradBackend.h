#pragma once

#include "logos_module_context.h"
#include "rep_ZebradBackend_source.h"

#include <QHash>
#include <QList>
#include <QTimer>
#include <QVariantMap>

// Every zebrad_module call is made here; the QML renders. The event carries state changes
// at once; the poll carries height and peers, which move without one.
class ZebradBackend : public ZebradBackendSimpleSource, public LogosModuleContext {
    Q_OBJECT
public:
    explicit ZebradBackend(QObject* parent = nullptr);

    void selectNetwork(QString network) override;
    void saveConfig(QString configJson) override;
    void start() override;
    void stop() override;
    void refresh() override;

    // intents_module's delivery of zcash.node.configure; the generated glue
    // lets no one else call it.
    QString deliver(const QString& dispatch, const QString& intent,
                    const QString& paramsJson, const QString& requester);

protected:
    void onContextReady() override;
    LogosShutdown aboutToUnload() override;

private:
    void poll();
    void loadConfig();
    void applyStatus(QVariantMap st);
    void probeRegtest();
    void configure(const QString& dispatch, const QString& network);
    bool readyFor(const QString& network) const;
    void configureWaiting(bool waited = false);
    void answer(const QString& dispatch, bool ok, const QString& error, int timeoutMs);
    void answered();

    QTimer* m_poll = nullptr;
    bool m_stopping = false;
    // Deliveries waiting for what their network needs: the first status that answers, and for
    // regtest the probe too.
    struct Waiting { QString dispatch, network; };
    QList<Waiting> m_waiting;
    bool m_statusKnown = false;
    bool m_regtestProbed = false;  // the probe has an answer; a failed one is asked again
    bool m_probing = false;        // one probe at a time
    QTimer m_wait;
    // One settings read at a time. A switch of network or a save makes a newer generation, and a
    // reply from an older one is dropped.
    bool m_configReading = false;
    quint64 m_configGen = 0;
    // Saves by network. Only the latest one's reply counts, and a network isn't read while a save
    // to it is out: the form waits for what the save wrote.
    struct Saves { int out = 0; quint64 latest = 0; };
    QHash<QString, Saves> m_saves;
    // Deliveries taken whose answer intents_module hasn't replied to, or whose call hasn't
    // failed, yet: the unload waits for them.
    int m_answering = 0;
    bool m_unloading = false;    // aboutToUnload() ran: nothing new starts, a delivery is answered failed
    bool m_unloadWaits = false;  // it returned Asynchronous and unloadFinished() hasn't run
    bool m_unloadDone = false;   // it returned Synchronous or unloadFinished() ran: deliveries are refused
};
