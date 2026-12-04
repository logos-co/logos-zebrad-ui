#pragma once

#include "logos_module_context.h"
#include "rep_ZebradBackend_source.h"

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

private:
    void poll();
    void loadConfig();
    void applyStatus(QVariantMap st);
    void probeRegtest();
    void configure(const QString& dispatch, const QString& network);

    QTimer* m_poll = nullptr;
    bool m_stopping = false;
};
