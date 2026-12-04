#pragma once

#include "logos_module_context.h"
#include "rep_NodeConfigureRequester_source.h"

#include <QString>

// Asks intents_module for zcash.node.configure on a click in its view, and
// shows how the newest request ended.
class NodeConfigureRequesterBackend : public NodeConfigureRequesterSimpleSource,
                                      public LogosModuleContext {
    Q_OBJECT
public:
    explicit NodeConfigureRequesterBackend(QObject* parent = nullptr)
        : NodeConfigureRequesterSimpleSource(parent) {}

    void ask(QString network) override;

protected:
    void onContextReady() override;

private:
    void fetchResult(const QString& handle);
    void setOutcome(const QString& outcome);

    int m_number = 0;
    QString m_handle;
    QString m_receipt;
};
