#pragma once

// The logos_sdk.h logos-module-builder generates for zebrad_ui_backend, faked: the calls
// ZebradBackend makes, with the generated signatures (`nix build .#generate`). zebrad_module
// answers status() and the regtest probe, holds start() and stop() for the test to answer, and
// takes every other call without answering; intents_module records each respond and answers it,
// from the event loop or when the test releases it, with the next of the test's answers (taken,
// once they run out).

#include <QCoreApplication>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

#include <functional>
#include <string>
#include <utility>

#include "logos_module_context.h"

struct Timeout {
    Timeout() = default;
    explicit Timeout(int ms) : ms(ms) {}
    int ms = 0;
};

namespace logos {
struct CallError {
    std::string code;
    std::string message;
    std::string origin;
    bool ok() const { return code.empty(); }
};
template <typename T>
struct AsyncResult {
    T value{};
    CallError error;
    bool ok() const { return error.ok(); }
};
} // namespace logos

struct LogosResult {
    bool success = false;
    QVariant value;
    QVariant error;
};

struct ZebradModule {
    // Its answers are posted to `events`, so those still pending when a test ends go with it
    // rather than reach the next test's backend.
    QObject events;
    template <typename... A> bool onZebradStateChanged(A&&...) { return true; }
    // status() answers `status`, from the event loop. While holdStatus, the calls wait for
    // answerStatus(), which answers them and stops holding, or failHeldStatus(), which fails them.
    QVariantMap status{{QStringLiteral("state"), QStringLiteral("stopped")}};
    bool holdStatus = false;
    QList<std::function<void(logos::AsyncResult<QVariantMap>)>> heldStatus;
    void answerHeldStatus(const logos::AsyncResult<QVariantMap>& r) {
        const auto held = std::exchange(heldStatus, {});
        for (const auto& cb : held) cb(r);
    }
    void answerStatus(const QVariantMap& s) {
        status = s;
        holdStatus = false;
        logos::AsyncResult<QVariantMap> r;
        r.value = s;
        answerHeldStatus(r);
    }
    void failHeldStatus() {
        logos::AsyncResult<QVariantMap> r;
        r.error = {"call_failed", "auth token not recognized", "zebrad_module"};
        answerHeldStatus(r);
    }
    int statusCalls = 0;
    template <typename Cb, typename... A> void statusAsyncResult(Cb cb, A&&...) {
        ++statusCalls;
        if (holdStatus) { heldStatus.append(cb); return; }
        logos::AsyncResult<QVariantMap> r;
        r.value = status;
        QMetaObject::invokeMethod(&events, [cb, r] { cb(r); }, Qt::QueuedConnection);
    }
    template <typename... A> void logTailAsyncResult(A&&...) {}
    // defaultConfig("regtest"), the regtest probe, answers defaults where the instance offers
    // regtest and {} where it doesn't, failing the first failProbes; counts them in probes. While
    // holdProbes, the answers wait for answerProbe().
    bool regtest = false;
    int failProbes = 0;
    int probes = 0;
    bool holdProbes = false;
    QList<std::function<void()>> heldProbes;
    void answerProbe() {
        if (!heldProbes.isEmpty()) heldProbes.takeFirst()();
    }
    template <typename Cb, typename... A> void defaultConfigAsyncResult(const QString& network, Cb cb, A&&...) {
        ++probes;
        logos::AsyncResult<QVariantMap> r;
        if (failProbes > 0) {
            --failProbes;
            r.error = {"call_failed", "auth token not recognized", "zebrad_module"};
        } else if (network != QLatin1String("regtest") || regtest) {
            r.value = {{QStringLiteral("listen"), QStringLiteral("127.0.0.1:18344")}};
        }
        if (holdProbes) heldProbes.append([cb, r] { cb(r); });
        else QMetaObject::invokeMethod(&events, [cb, r] { cb(r); }, Qt::QueuedConnection);
    }
    // getConfig(network) answers {"dataDir": "/data/<network>"}, failing the first
    // failConfigReads reads; counts them in configReads. While holdConfigReads, the answers wait
    // for answerConfigRead(), oldest first.
    int failConfigReads = 0;
    int configReads = 0;
    bool holdConfigReads = false;
    QList<std::function<void()>> heldConfigReads;
    void answerConfigRead() {
        if (!heldConfigReads.isEmpty()) heldConfigReads.takeFirst()();
    }
    template <typename Cb, typename... A> void getConfigAsyncResult(const QString& network, Cb cb, A&&...) {
        ++configReads;
        logos::AsyncResult<QVariantMap> r;
        if (failConfigReads > 0) {
            --failConfigReads;
            r.error = {"call_failed", "auth token not recognized", "zebrad_module"};
        } else {
            r.value = {{QStringLiteral("dataDir"), QStringLiteral("/data/") + network}};
        }
        if (holdConfigReads) heldConfigReads.append([cb, r] { cb(r); });
        else QMetaObject::invokeMethod(&events, [cb, r] { cb(r); }, Qt::QueuedConnection);
    }
    // configure(network, settings) takes them and answers with them, failing the first
    // failConfigures calls (no reply) and refusing the first refuseConfigures; the networks are
    // kept here. While holdConfigures, the answers wait for answerConfigure(i), the i-th still held.
    QStringList configured;
    int failConfigures = 0;
    int refuseConfigures = 0;
    bool holdConfigures = false;
    QList<std::function<void()>> heldConfigures;
    void answerConfigure(int i = 0) {
        if (i < heldConfigures.size()) heldConfigures.takeAt(i)();
    }
    template <typename Cb, typename... A>
    void configureAsyncResult(const QString& network, const QVariantMap& settings, Cb cb, A&&...) {
        configured << network;
        logos::AsyncResult<LogosResult> r;
        if (failConfigures > 0) {
            --failConfigures;
            r.error = {"timeout", "no reply in 20000 ms", "zebrad_module"};
        } else if (refuseConfigures > 0) {
            --refuseConfigures;
            r.value = {false, {}, QStringLiteral("port 8232 is in use")};
        } else {
            r.value = {true, settings, {}};
        }
        if (holdConfigures) heldConfigures.append([cb, r] { cb(r); });
        else QMetaObject::invokeMethod(&events, [cb, r] { cb(r); }, Qt::QueuedConnection);
    }
    // start() and stop() are named in `operations`, in order, and wait for answerOperation(),
    // oldest first.
    QStringList operations;
    QList<std::function<void(logos::AsyncResult<LogosResult>)>> heldOperations;
    void answerOperation(bool success) {
        logos::AsyncResult<LogosResult> r;
        r.value.success = success;
        if (!heldOperations.isEmpty()) heldOperations.takeFirst()(r);
    }
    template <typename Cb, typename... A> void startAsyncResult(const QString&, Cb cb, A&&...) {
        operations << QStringLiteral("start");
        heldOperations.append(cb);
    }
    template <typename Cb, typename... A> void stopAsyncResult(Cb cb, A&&...) {
        operations << QStringLiteral("stop");
        heldOperations.append(cb);
    }
};

struct Intents {
    // How intents_module answers a respond: it takes it, refuses it (it no longer holds the
    // delivery), or the call fails (no reply within its timeout).
    enum class Answer { Taken, Refused, CallFailed };
    struct Respond {
        QString module, dispatch;
        bool ok;
        QString dataJson, error;
    };

    QString module;
    QList<Answer>* answers = nullptr;
    QList<Respond>* responds = nullptr;
    QObject* events = nullptr;  // the answers are posted here
    const bool* hold = nullptr;                    // ...or, while it is set, kept in held
    QList<std::function<void()>>* held = nullptr;

    void respondAsync(const QString& dispatch, bool ok, const QString& dataJson, const QString& error,
                      std::function<void(QString)> callback, Timeout = Timeout()) {
        const Answer a = next(dispatch, ok, dataJson, error);
        // The generated respondAsync hands a failed call over as an empty reply.
        const QString reply = a == Answer::Taken     ? QStringLiteral("{\"ok\":true}")
                            : a == Answer::Refused   ? QStringLiteral("{\"ok\":false}")
                                                     : QString();
        QMetaObject::invokeMethod(events, [callback, reply] { callback(reply); },
                                  Qt::QueuedConnection);
    }
    void respondAsyncResult(const QString& dispatch, bool ok, const QString& dataJson, const QString& error,
                            std::function<void(logos::AsyncResult<QString>)> callback, Timeout = Timeout()) {
        const Answer a = next(dispatch, ok, dataJson, error);
        logos::AsyncResult<QString> r;
        if (a == Answer::CallFailed) r.error = {"call_failed", "timed out", module.toStdString()};
        else r.value = a == Answer::Taken ? QStringLiteral("{\"ok\":true}") : QStringLiteral("{\"ok\":false}");
        if (*hold) held->append([callback, r] { callback(r); });
        else QMetaObject::invokeMethod(events, [callback, r] { callback(r); }, Qt::QueuedConnection);
    }

private:
    Answer next(const QString& dispatch, bool ok, const QString& dataJson, const QString& error) {
        responds->append({module, dispatch, ok, dataJson, error});
        return answers->isEmpty() ? Answer::Taken : answers->takeFirst();
    }
};

struct LogosModules {
    ZebradModule zebrad_module;
    QList<Intents::Answer> intentsAnswers;  // for the next responds, in order
    QList<Intents::Respond> responds;
    // While holdResponds, intents_module's replies to respondAsyncResult wait for releaseRespond(),
    // oldest first.
    bool holdResponds = false;
    QList<std::function<void()>> heldResponds;
    void releaseRespond() {
        if (!heldResponds.isEmpty()) heldResponds.takeFirst()();
    }

    QObject events;                         // the intents answers still pending when a test ends go with it

    Intents bind_intents(const QString& moduleName) {
        return Intents{moduleName, &intentsAnswers, &responds, &events, &holdResponds, &heldResponds};
    }
};
