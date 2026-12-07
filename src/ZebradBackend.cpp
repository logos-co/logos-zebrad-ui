#include "ZebradBackend.h"

#include "logos_sdk.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

#include <cmath>
#include <utility>

namespace {
constexpr int kPollMs = 2000;
constexpr int kStartTimeoutMs = 30000;
constexpr int kStopTimeoutMs = 40000;  // Zebra gives its tasks 20 s to wind down
constexpr int kLogLines = 80;
constexpr int kIntentCallMs = 10000;
// How long a delivery waits for the node's first status, the regtest probe and a save in flight
// before it is answered as things stand.
constexpr int kWaitMs = 3 * kPollMs;
// An answer sent as the app unloads, which waits for it: kept short.
constexpr int kUnloadCallMs = 2000;
const QString kConfigureIntent = QStringLiteral("zcash.node.configure");
const QString kRegtest = QStringLiteral("regtest");

bool isStopped(const QString& s) {
    return s == QLatin1String("stopped") || s == QLatin1String("failed") || s == QLatin1String("unavailable");
}

QString toJson(const QVariantMap& m) {
    return QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(m)).toJson(QJsonDocument::Compact));
}
QString describe(const QString& e) { return e.isEmpty() ? QStringLiteral("unknown error") : e; }
QString describe(const logos::CallError& e) { return describe(QString::fromStdString(e.message)); }

// The module refuses a setting of the wrong type, and a JSON number arrives here as a double.
QVariantMap integral(QVariantMap m) {
    for (auto it = m.begin(); it != m.end(); ++it) {
        const double d = it->toDouble();
        if (it->typeId() == QMetaType::Double && std::floor(d) == d) *it = QVariant::fromValue<qint64>(qint64(d));
    }
    return m;
}

// Zebra's lines are "2026-10-08T03:01:52.132456Z  INFO span: crate::module: message";
// keep the time of day, the level and the message.
QString compactLog(const QString& raw) {
    static const QRegularExpression line(QStringLiteral(
        "^\\d{4}-\\d\\d-\\d\\dT(\\d\\d:\\d\\d:\\d\\d)\\S*\\s+(TRACE|DEBUG|INFO|WARN|ERROR)\\s+(.*)$"));
    static const QRegularExpression target(QStringLiteral("^.*?(?:[a-z_][a-z0-9_]*::)+[a-z_][a-z0-9_]*: "));
    QStringList out;
    for (const QString& l : raw.trimmed().split(u'\n')) {
        const auto m = line.match(l);
        if (!m.hasMatch()) { out << l; continue; }
        QString msg = m.captured(3);
        msg.remove(target);
        out << m.captured(1) + QStringLiteral("  ") + m.captured(2).leftJustified(5) + QStringLiteral("  ") + msg;
    }
    return out.join(u'\n');
}
}

ZebradBackend::ZebradBackend(QObject* parent) : ZebradBackendSimpleSource(parent) {
    setNetwork(QStringLiteral("testnet"));
    setNetworksJson(QStringLiteral("[\"mainnet\",\"testnet\"]"));
    m_wait.setSingleShot(true);
    m_wait.setInterval(kWaitMs);
    connect(&m_wait, &QTimer::timeout, this, [this] { configureWaiting(true); });
}

void ZebradBackend::onContextReady() {
    // The callback runs on the IPC read stack, so it only queues.
    modules().zebrad_module.onZebradStateChanged([this](QString payload) {
        QTimer::singleShot(0, this, [this, payload] {
            applyStatus(QJsonDocument::fromJson(payload.toUtf8()).object().toVariantMap());
        });
    });
    m_poll = new QTimer(this);
    m_poll->setInterval(kPollMs);
    connect(m_poll, &QTimer::timeout, this, [this] { poll(); });
    m_poll->start();
    poll();  // probes regtest and reads the settings too
}

void ZebradBackend::applyStatus(QVariantMap st) {
    QString state = st.value("state").toString();
    if (state.isEmpty()) return;
    // A stop in flight can read "running" until Zebra has wound down.
    if (m_stopping && state == QLatin1String("running")) state = QStringLiteral("stopping");
    st.insert("state", state);
    setState(state);
    setStatusJson(toJson(st));
    const QString running = st.value("network").toString().toLower();
    if (!running.isEmpty() && state != QLatin1String("stopped") && running != network()) {
        setNetwork(running);  // show the node that is actually running
        setConfigJson({});
        ++m_configGen;
        loadConfig();
    }
    m_statusKnown = true;
    configureWaiting();
}

void ZebradBackend::poll() {
    if (!isContextReady() || m_unloading) return;
    // The regtest probe and a settings read can fail while the backend comes up, and the network
    // picker and the form wait for them: ask again on each poll until they're answered.
    if (!m_regtestProbed) probeRegtest();
    if (configJson().isEmpty()) loadConfig();
    modules().zebrad_module.statusAsyncResult([this](logos::AsyncResult<QVariantMap> r) {
        if (!r.ok()) { setState(QStringLiteral("unavailable")); return; }
        applyStatus(r.value);
    });
    modules().zebrad_module.logTailAsyncResult(kLogLines, [this](logos::AsyncResult<QString> r) {
        if (r.ok()) setLogText(compactLog(r.value));
    });
}

// regtest exists only where the module's instance holds a regtest.json; then it has defaults.
// One probe at a time.
void ZebradBackend::probeRegtest() {
    if (m_unloading || m_probing) return;
    m_probing = true;
    modules().zebrad_module.defaultConfigAsyncResult(QStringLiteral("regtest"), [this](logos::AsyncResult<QVariantMap> r) {
        m_probing = false;
        if (!r.ok()) return;
        m_regtestProbed = true;
        if (!r.value.isEmpty()) setNetworksJson(QStringLiteral("[\"mainnet\",\"testnet\",\"regtest\"]"));
        configureWaiting();
    });
}

// One read at a time. A reply from before a switch of network or a save is dropped, and settings
// still missing then are read again at once.
void ZebradBackend::loadConfig() {
    if (!isContextReady() || m_unloading || m_configReading) return;
    m_configReading = true;
    const quint64 gen = m_configGen;
    modules().zebrad_module.getConfigAsyncResult(network(), [this, gen](logos::AsyncResult<QVariantMap> r) {
        m_configReading = false;
        if (gen != m_configGen) {
            if (configJson().isEmpty()) loadConfig();
            return;
        }
        if (r.ok()) setConfigJson(toJson(r.value));
    });
}

// Not while a save is out: its reply is for the network shown.
void ZebradBackend::selectNetwork(QString n) {
    if (m_unloading || saving() || n == network()) return;
    setNetwork(n);
    setConfigJson({});  // the form waits for this network's settings rather than show the last one's
    ++m_configGen;
    setLastError({});
    loadConfig();
}

// One save at a time, and the network can't be switched while it is out, so its reply is the
// latest. A refused save wrote nothing (the module checks every setting first): the settings stay
// and the form keeps what was typed. A save with no reply may have been written or not, so the
// settings are read again. A switch to the running node's network meanwhile drops the reply.
void ZebradBackend::saveConfig(QString configJson) {
    if (!isContextReady() || m_unloading || saving()) return;
    const QString n = network();
    const QVariantMap cfg = integral(QJsonDocument::fromJson(configJson.toUtf8()).object().toVariantMap());
    ++m_configGen;  // a read sent before this save would bring back the settings it replaces
    setSaving(true);
    modules().zebrad_module.configureAsyncResult(n, cfg, [this, n](logos::AsyncResult<LogosResult> r) {
        setSaving(false);
        const QString error = !r.ok()          ? describe(r.error)
                            : !r.value.success ? describe(r.value.error.toString())
                                               : QString();
        if (n != network()) {
            if (!error.isEmpty())
                qWarning().noquote() << "zebrad_ui: saving the" << n << "settings failed:" << error;
        } else if (!r.ok()) {
            setLastError(error);
            setConfigJson({});
            ++m_configGen;
            loadConfig();
        } else if (!error.isEmpty()) {
            setLastError(error);
        } else {
            setLastError({});
            setConfigJson(toJson(r.value.value.toMap()));
        }
        // A failed save leaves its error, and a refused one what was typed: a request waiting to
        // switch away would clear them, so it is failed. One for a network never offered isn't
        // switching anywhere, and regtest may be offered until the probe says.
        if (!error.isEmpty() && n == network()) {
            for (auto it = m_waiting.begin(); it != m_waiting.end();) {
                const bool mayBeOffered = offered(it->network) || (it->network == kRegtest && !m_regtestProbed);
                const bool away = mayBeOffered && it->network != network()
                                  && (!m_statusKnown || isStopped(state()));
                if (!away) { ++it; continue; }
                answer(it->dispatch, false, QStringLiteral("failed"), kIntentCallMs);
                it = m_waiting.erase(it);
            }
        }
        configureWaiting();
    });
}

void ZebradBackend::start() {
    if (!isContextReady() || m_unloading || busy() || saving()) return;
    setBusy(true);
    setLastError({});
    modules().zebrad_module.startAsyncResult(network(), [this](logos::AsyncResult<LogosResult> r) {
        setBusy(false);
        if (!r.ok()) setLastError(describe(r.error));
        else if (!r.value.success) setLastError(describe(r.value.error.toString()));
        poll();
    }, Timeout(kStartTimeoutMs));
}

void ZebradBackend::stop() {
    if (!isContextReady() || m_unloading || busy()) return;
    setBusy(true);
    m_stopping = true;
    modules().zebrad_module.stopAsyncResult([this](logos::AsyncResult<LogosResult> r) {
        setBusy(false);
        m_stopping = false;
        if (!r.ok()) setLastError(describe(r.error));
        poll();
    }, Timeout(kStopTimeoutMs));
}

void ZebradBackend::refresh() {
    loadConfig();
    poll();
}

// A hand-off: Basecamp has raised the app, so take it and answer once this returns.
QString ZebradBackend::deliver(const QString& dispatch, const QString& intent,
                               const QString& paramsJson, const QString&) {
    if (intent != kConfigureIntent || !isContextReady()) return QStringLiteral("{\"ok\":false}");
    // The unload is done and the host may tear the backend down: an answer could be lost.
    if (m_unloadDone) {
        qWarning().noquote() << "zebrad_ui: unloaded, so" << kConfigureIntent << dispatch << "is refused";
        return QStringLiteral("{\"ok\":false}");
    }
    const QString network = QJsonDocument::fromJson(paramsJson.toUtf8()).object()
                                .value(QStringLiteral("network")).toString();
    ++m_answering;  // until intents_module has replied to its answer
    // Waiting from now, so a save that fails before the event loop comes round sees it; the answer
    // goes out from the event loop, not this call. One taken during the unload is answered failed.
    const bool unloading = m_unloading;
    if (!unloading) m_waiting.append({dispatch, network});
    QMetaObject::invokeMethod(this, [this, dispatch, unloading] {
        if (unloading) answer(dispatch, false, QStringLiteral("failed"), kUnloadCallMs);
        else configureWaiting();
    }, Qt::QueuedConnection);
    return QStringLiteral("{\"ok\":true}");
}

// Whether the node is stopped is known from the first status that answers, and whether regtest is
// one of the networks from the first regtest probe that answers; a failed call says only that the
// module didn't. A delivery waits for what its network needs, and for a save in flight if it asks
// for another network, at most kWaitMs, and is then answered as things stand. No status reply by
// then is a module that isn't answering, as a failed call is.
bool ZebradBackend::offered(const QString& network) const {
    return QJsonDocument::fromJson(networksJson().toUtf8()).array().contains(network);
}

bool ZebradBackend::readyFor(const QString& network) const {
    const bool saveInTheWay = saving() && network != this->network();
    if (network == kRegtest) {
        if (m_regtestProbed && !offered(network)) return true;  // a bad_request, at once
        return m_statusKnown && m_regtestProbed && !saveInTheWay;
    }
    if (network == QLatin1String("mainnet") || network == QLatin1String("testnet"))
        return m_statusKnown && !saveInTheWay;
    return true;  // none asked for, or one never offered
}

void ZebradBackend::configureWaiting(bool waited) {
    if (m_waiting.isEmpty()) { m_wait.stop(); return; }
    if (waited && state().isEmpty()) setState(QStringLiteral("unavailable"));
    QList<Waiting> ready;
    for (auto it = m_waiting.begin(); it != m_waiting.end();) {
        if (waited || readyFor(it->network)) { ready.append(*it); it = m_waiting.erase(it); }
        else ++it;
    }
    if (m_waiting.isEmpty()) m_wait.stop();
    else if (!m_wait.isActive()) m_wait.start();
    for (const Waiting& w : ready) configure(w.dispatch, w.network);
}

// The network asked for is shown if the node is stopped, as the network picker is.
void ZebradBackend::configure(const QString& dispatch, const QString& network) {
    // Not known to be offered, nor not to be: the probe hasn't answered.
    if (network == kRegtest && !m_regtestProbed) {
        answer(dispatch, false, QStringLiteral("failed"), kIntentCallMs);
        return;
    }
    const QJsonArray networks = QJsonDocument::fromJson(networksJson().toUtf8()).array();
    const bool known = network.isEmpty() || networks.contains(network);
    const bool switching = known && !network.isEmpty() && network != this->network() && isStopped(state());
    // A save still out at the end of the wait: the view can't switch yet.
    if (switching && saving()) {
        answer(dispatch, false, QStringLiteral("failed"), kIntentCallMs);
        return;
    }
    if (switching) selectNetwork(network);
    answer(dispatch, known, known ? QString() : QStringLiteral("bad_request"), kIntentCallMs);
}

// Being brought here is the whole request, so the answer is sent once: one that fails is logged,
// and a refusal (intents_module no longer holds the delivery) is final.
void ZebradBackend::answer(const QString& dispatch, bool ok, const QString& error, int timeoutMs) {
    modules().bind_intents(QStringLiteral("intents_module"))
        .respondAsyncResult(dispatch, ok, QStringLiteral("{}"), error,
                            [this, dispatch](logos::AsyncResult<QString> r) {
            if (!r.ok())
                qWarning().noquote() << "zebrad_ui: answering" << kConfigureIntent << dispatch
                                     << "failed:" << describe(r.error);
            else if (!QJsonDocument::fromJson(r.value.toUtf8()).object().value(QStringLiteral("ok")).toBool())
                qWarning().noquote() << "zebrad_ui: intents_module refused the answer to"
                                     << kConfigureIntent << dispatch << r.value;
            answered();
        }, Timeout(timeoutMs));
}

// Its answer's call has ended. An unload waiting for the answers is done after the last.
void ZebradBackend::answered() {
    if (--m_answering > 0 || !m_unloadWaits) return;
    m_unloadWaits = false;
    m_unloadDone = true;
    unloadFinished();
}

// The deliveries still waiting are answered failed: the app went before it could act on them.
// The unload is done once intents_module has replied to every answer, these and any already sent
// or still to come; each call has a Timeout, so it ends. After that a delivery is refused.
LogosShutdown ZebradBackend::aboutToUnload() {
    m_unloading = true;
    m_wait.stop();
    if (m_poll) m_poll->stop();
    const QList<Waiting> waiting = std::exchange(m_waiting, {});
    for (const Waiting& w : waiting) answer(w.dispatch, false, QStringLiteral("failed"), kUnloadCallMs);
    m_unloadWaits = m_answering > 0;
    m_unloadDone = !m_unloadWaits;
    return m_unloadWaits ? LogosShutdown::Asynchronous : LogosShutdown::Synchronous;
}
