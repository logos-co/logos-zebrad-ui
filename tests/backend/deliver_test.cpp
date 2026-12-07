// zcash.node.configure through ZebradBackend::deliver(), as intents_module delivers it, with
// fakes of the generated SDK (fakes/): the answer goes back once, and one intents_module doesn't
// take is logged, never sent again. One for mainnet or testnet that comes before the first status
// that answers waits for it, a little while at most, and one for regtest for the regtest probe too;
// one for no network or one never offered is answered at once. One still waiting when the app
// unloads is answered failed. The unload waits until intents_module has replied to the answer of every
// delivery deliver() took; once it is done, a delivery is refused.

#include "ZebradBackend.h"
#include "logos_sdk.h"

#include <QtTest>

#include <memory>

namespace {
QStringList g_warnings;
void capture(QtMsgType type, const QMessageLogContext&, const QString& message) {
    if (type == QtWarningMsg) g_warnings << message;
}
bool logged(const QString& dispatch) {
    for (const QString& w : g_warnings)
        if (w.contains(QStringLiteral("zcash.node.configure")) && w.contains(dispatch)) return true;
    return false;
}
} // namespace

class DeliverTest : public QObject {
    Q_OBJECT

    std::unique_ptr<LogosModules> m_modules;
    std::unique_ptr<ZebradBackend> m_backend;

    void startBackend() {
        m_backend = std::make_unique<ZebradBackend>();
        m_backend->_logosCoreSetLogosModulesPtr_(m_modules.get());
        m_backend->_logosCoreSetContext_({}, {}, {});
    }

    QString deliver(const QString& dispatch, const QString& intent, const QString& params) {
        return m_backend->deliver(dispatch, intent, params, QStringLiteral("requester_backend"));
    }

    int m_finished = 0;  // unloadFinished() calls
    LogosShutdown unload() {
        m_backend->_logosCoreSetUnloadFinished_([this] { ++m_finished; });
        return m_backend->_logosCoreAboutToUnload_();
    }

    void verifyFailed(int i, const char* dispatch) {
        const Intents::Respond r = m_modules->responds.at(i);
        QCOMPARE(r.dispatch, QString::fromLatin1(dispatch));
        QVERIFY(!r.ok);
        QCOMPARE(r.error, QStringLiteral("failed"));
    }

private slots:
    void init() {
        m_finished = 0;
        g_warnings.clear();
        qInstallMessageHandler(capture);
        m_modules = std::make_unique<LogosModules>();
    }

    void cleanup() {
        m_backend.reset();
        m_modules.reset();
        qInstallMessageHandler(nullptr);
    }

    void answersOnce() {
        startBackend();
        QCOMPARE(deliver("d-1", "zcash.node.configure", R"({"network":"testnet"})"), QString(R"({"ok":true})"));
        QTRY_COMPARE(m_modules->responds.size(), 1);
        const Intents::Respond r = m_modules->responds.first();
        QCOMPARE(r.module, QStringLiteral("intents_module"));
        QCOMPARE(r.dispatch, QStringLiteral("d-1"));
        QVERIFY(r.ok);
        QVERIFY(r.error.isEmpty());
        QTest::qWait(200);
        QCOMPARE(m_modules->responds.size(), 1);
        QVERIFY2(g_warnings.isEmpty(), qPrintable(g_warnings.join(u'\n')));
    }

    void anUnknownNetworkIsABadRequest() {
        startBackend();
        QCOMPARE(deliver("d-2", "zcash.node.configure", R"({"network":"moonnet"})"), QString(R"({"ok":true})"));
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QVERIFY(!m_modules->responds.first().ok);
        QCOMPARE(m_modules->responds.first().error, QStringLiteral("bad_request"));
    }

    // A network never offered, or none, needs nothing from the module: answered at once.
    void anUnknownNetworkOrNoneIsAnsweredAtOnce() {
        m_modules->zebrad_module.holdStatus = true;
        m_modules->zebrad_module.holdProbes = true;
        startBackend();
        deliver("d-23", "zcash.node.configure", R"({"network":"moonnet"})");
        deliver("d-24", "zcash.node.configure", "{}");
        QTRY_COMPARE_WITH_TIMEOUT(m_modules->responds.size(), 2, 1000);
        QCOMPARE(m_modules->responds.at(0).error, QStringLiteral("bad_request"));
        QVERIFY(m_modules->responds.at(1).ok);
    }

    // mainnet and testnet are always offered: a slow regtest probe doesn't hold them up.
    void aMainnetDeliveryDoesNotWaitForTheProbe() {
        m_modules->zebrad_module.holdProbes = true;
        startBackend();
        QTRY_COMPARE(m_backend->state(), QStringLiteral("stopped"));
        deliver("d-25", "zcash.node.configure", R"({"network":"mainnet"})");
        QTRY_COMPARE_WITH_TIMEOUT(m_modules->responds.size(), 1, 1000);
        QVERIFY(m_modules->responds.first().ok);
        QCOMPARE(m_backend->network(), QStringLiteral("mainnet"));
    }

    // A probe not answered by the end of the wait says neither that regtest is offered nor that it
    // isn't: the request failed, not a bad_request, and one once the probe is in goes through.
    void aRegtestDeliveryWhoseProbeHasNotAnsweredFails() {
        m_modules->zebrad_module.regtest = true;
        m_modules->zebrad_module.holdProbes = true;
        startBackend();
        deliver("d-26", "zcash.node.configure", R"({"network":"regtest"})");
        QTRY_COMPARE_WITH_TIMEOUT(m_modules->responds.size(), 1, 10000);
        QVERIFY(!m_modules->responds.first().ok);
        QCOMPARE(m_modules->responds.first().error, QStringLiteral("failed"));
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
        m_modules->zebrad_module.answerProbe();
        QCOMPARE(m_backend->networksJson(), QStringLiteral(R"(["mainnet","testnet","regtest"])"));
        deliver("d-27", "zcash.node.configure", R"({"network":"regtest"})");
        QTRY_COMPARE(m_modules->responds.size(), 2);
        QVERIFY(m_modules->responds.at(1).ok);
        QCOMPARE(m_backend->network(), QStringLiteral("regtest"));
    }

    // The network can't be switched while a save is out: a delivery waits for the save...
    void aDeliveryDuringASaveWaitsForIt() {
        startBackend();
        QTRY_VERIFY(!m_backend->configJson().isEmpty());
        m_modules->zebrad_module.holdConfigures = true;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/saved"})"));
        deliver("d-28", "zcash.node.configure", R"({"network":"mainnet"})");
        QTest::qWait(300);
        QVERIFY(m_modules->responds.isEmpty());
        m_modules->zebrad_module.answerConfigure();
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QVERIFY(m_modules->responds.first().ok);
        QCOMPARE(m_backend->network(), QStringLiteral("mainnet"));
    }

    // ...unless it asks for the network shown, which needs no switch.
    void aDeliveryForTheNetworkShownDoesNotWaitForASave() {
        startBackend();
        QTRY_VERIFY(!m_backend->configJson().isEmpty());
        m_modules->zebrad_module.holdConfigures = true;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/saved"})"));
        deliver("d-30", "zcash.node.configure", R"({"network":"testnet"})");
        QTRY_COMPARE_WITH_TIMEOUT(m_modules->responds.size(), 1, 1000);
        QVERIFY(m_modules->responds.first().ok);
        QVERIFY(m_backend->saving());
        m_modules->zebrad_module.answerConfigure();
    }

    // A save that fails leaves its error and what was typed: a request that waited for it to
    // switch away is failed rather than clear them.
    void aDeliveryWaitingThroughARefusedSaveFails() {
        startBackend();
        QTRY_VERIFY(!m_backend->configJson().isEmpty());
        const QString settings = m_backend->configJson();
        m_modules->zebrad_module.holdConfigures = true;
        m_modules->zebrad_module.refuseConfigures = 1;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/refused"})"));
        deliver("d-31", "zcash.node.configure", R"({"network":"mainnet"})");
        QTest::qWait(300);
        QVERIFY(m_modules->responds.isEmpty());
        m_modules->zebrad_module.answerConfigure();
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QVERIFY(!m_modules->responds.first().ok);
        QCOMPARE(m_modules->responds.first().error, QStringLiteral("failed"));
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
        QCOMPARE(m_backend->lastError(), QStringLiteral("port 8232 is in use"));
        QCOMPARE(m_backend->configJson(), settings);
    }

    // ...and so is one taken just before the save fails, before the event loop has come round.
    void aDeliveryAcceptedJustBeforeARefusedSaveFails() {
        startBackend();
        QTRY_VERIFY(!m_backend->configJson().isEmpty());
        const QString settings = m_backend->configJson();
        m_modules->zebrad_module.holdConfigures = true;
        m_modules->zebrad_module.refuseConfigures = 1;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/refused"})"));
        deliver("d-32", "zcash.node.configure", R"({"network":"mainnet"})");
        m_modules->zebrad_module.answerConfigure();
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QCOMPARE(m_modules->responds.first().error, QStringLiteral("failed"));
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
        QCOMPARE(m_backend->lastError(), QStringLiteral("port 8232 is in use"));
        QCOMPARE(m_backend->configJson(), settings);
    }

    // ...and one that waited through a save with no reply: the error stays.
    void aDeliveryWaitingThroughASaveWithNoReplyFails() {
        startBackend();
        QTRY_VERIFY(!m_backend->configJson().isEmpty());
        m_modules->zebrad_module.holdConfigures = true;
        m_modules->zebrad_module.failConfigures = 1;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/lost"})"));
        deliver("d-33", "zcash.node.configure", R"({"network":"mainnet"})");
        QTest::qWait(300);
        m_modules->zebrad_module.answerConfigure();
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QCOMPARE(m_modules->responds.first().error, QStringLiteral("failed"));
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
        QCOMPARE(m_backend->lastError(), QStringLiteral("no reply in 20000 ms"));
    }

    // regtest, once the probe says it isn't offered, is a bad_request at once, save or not.
    void anUnsupportedRegtestDeliveryDuringASaveIsABadRequest() {
        startBackend();
        QTRY_VERIFY(!m_backend->configJson().isEmpty());
        QTRY_VERIFY(m_modules->zebrad_module.probes > 0);
        QTest::qWait(100);  // the probe's answer: no regtest
        m_modules->zebrad_module.holdConfigures = true;
        m_modules->zebrad_module.refuseConfigures = 1;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/refused"})"));
        deliver("d-34", "zcash.node.configure", R"({"network":"regtest"})");
        QTRY_COMPARE_WITH_TIMEOUT(m_modules->responds.size(), 1, 1000);
        QCOMPARE(m_modules->responds.first().error, QStringLiteral("bad_request"));
        m_modules->zebrad_module.answerConfigure();
        QTest::qWait(100);
        QCOMPARE(m_modules->responds.size(), 1);
    }

    // ...and one whose save is still out at the end of the wait failed: it wasn't shown.
    void aDeliveryWhoseSaveOutlastsTheWaitFails() {
        startBackend();
        QTRY_VERIFY(!m_backend->configJson().isEmpty());
        m_modules->zebrad_module.holdConfigures = true;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/saved"})"));
        deliver("d-29", "zcash.node.configure", R"({"network":"mainnet"})");
        QTRY_COMPARE_WITH_TIMEOUT(m_modules->responds.size(), 1, 10000);
        QVERIFY(!m_modules->responds.first().ok);
        QCOMPARE(m_modules->responds.first().error, QStringLiteral("failed"));
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
        m_modules->zebrad_module.answerConfigure();
    }

    void anotherIntentIsRefusedAndNotAnswered() {
        startBackend();
        QCOMPARE(deliver("d-3", "zcash.wallet.unlock", "{}"), QString(R"({"ok":false})"));
        QTest::qWait(200);
        QVERIFY(m_modules->responds.isEmpty());
    }

    // The respond call fails (no reply in its time): the hand-off has happened, so it is logged.
    void aFailedAnswerIsLogged() {
        startBackend();
        m_modules->intentsAnswers = {Intents::Answer::CallFailed};
        deliver("d-4", "zcash.node.configure", R"({"network":"testnet"})");
        QTRY_VERIFY2(logged("d-4"), qPrintable(g_warnings.join(u'\n')));
    }

    // intents_module no longer holds the delivery: final, so logged and not sent again, though a
    // second respond would be taken.
    void aRefusalIsLoggedAndNotRetried() {
        startBackend();
        m_modules->intentsAnswers = {Intents::Answer::Refused};
        deliver("d-5", "zcash.node.configure", R"({"network":"testnet"})");
        QTRY_VERIFY2(logged("d-5"), qPrintable(g_warnings.join(u'\n')));
        QTest::qWait(500);
        QCOMPARE(m_modules->responds.size(), 1);
    }

    // Until the first status the backend doesn't know whether the node is stopped: a delivery
    // then waits for it, and a stopped node shows the network asked for.
    void aDeliveryBeforeTheFirstStatusWaitsForIt() {
        m_modules->zebrad_module.holdStatus = true;
        startBackend();
        deliver("d-6", "zcash.node.configure", R"({"network":"mainnet"})");
        QTest::qWait(200);
        m_modules->zebrad_module.answerStatus({{QStringLiteral("state"), QStringLiteral("stopped")}});
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QVERIFY(m_modules->responds.first().ok);
        QCOMPARE(m_backend->network(), QStringLiteral("mainnet"));
    }

    // ...and a node that is running keeps showing its own network.
    void aDeliveryBeforeTheFirstStatusOfARunningNodeKeepsItsNetwork() {
        m_modules->zebrad_module.holdStatus = true;
        startBackend();
        deliver("d-7", "zcash.node.configure", R"({"network":"mainnet"})");
        QTest::qWait(200);
        m_modules->zebrad_module.answerStatus({{QStringLiteral("state"), QStringLiteral("running")},
                                               {QStringLiteral("network"), QStringLiteral("testnet")}});
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QVERIFY(m_modules->responds.first().ok);
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
    }

    // Whether regtest is a network here comes from the probe: a delivery waits for its answer
    // rather than call regtest unknown.
    void aRegtestDeliveryWaitsForTheProbe() {
        m_modules->zebrad_module.regtest = true;
        m_modules->zebrad_module.holdProbes = true;
        startBackend();
        deliver("d-8", "zcash.node.configure", R"({"network":"regtest"})");
        QTest::qWait(200);
        m_modules->zebrad_module.answerProbe();
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QVERIFY2(m_modules->responds.first().ok, qPrintable(m_modules->responds.first().error));
        QCOMPARE(m_backend->network(), QStringLiteral("regtest"));
    }

    // A status that fails says only that the module didn't answer, not that the node is stopped:
    // the delivery keeps waiting for one that answers.
    void aFailedFirstStatusKeepsTheDeliveryWaiting() {
        m_modules->zebrad_module.holdStatus = true;
        startBackend();
        deliver("d-8", "zcash.node.configure", R"({"network":"mainnet"})");
        QTest::qWait(100);
        m_modules->zebrad_module.failHeldStatus();
        QTest::qWait(300);
        QVERIFY(m_modules->responds.isEmpty());
        m_modules->zebrad_module.answerStatus({{QStringLiteral("state"), QStringLiteral("running")},
                           {QStringLiteral("network"), QStringLiteral("mainnet")}});
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QVERIFY(m_modules->responds.first().ok);
        QCOMPARE(m_backend->network(), QStringLiteral("mainnet"));
    }

    // ...but not for long: with no status that answers, it is answered as things stand once the
    // wait is over. The module being unavailable counts as a stopped node, as in the picker.
    void aDeliveryIsAnsweredWhenTheWaitIsOver() {
        m_modules->zebrad_module.holdStatus = true;
        startBackend();
        deliver("d-9", "zcash.node.configure", R"({"network":"mainnet"})");
        QTest::qWait(100);
        m_modules->zebrad_module.failHeldStatus();
        QTRY_COMPARE_WITH_TIMEOUT(m_modules->responds.size(), 1, 10000);
        QVERIFY(m_modules->responds.first().ok);
        QCOMPARE(m_backend->network(), QStringLiteral("mainnet"));
    }

    // ...and the same when no status replies at all by then: the module isn't answering. A
    // status that comes later shows the node as it is.
    void aDeliveryWithNoStatusReplyIsAnsweredAsUnavailable() {
        m_modules->zebrad_module.holdStatus = true;
        startBackend();
        deliver("d-11", "zcash.node.configure", R"({"network":"mainnet"})");
        QTRY_COMPARE_WITH_TIMEOUT(m_modules->responds.size(), 1, 10000);
        QVERIFY(m_modules->responds.first().ok);
        QCOMPARE(m_backend->state(), QStringLiteral("unavailable"));
        QCOMPARE(m_backend->network(), QStringLiteral("mainnet"));
        m_modules->zebrad_module.answerStatus({{QStringLiteral("state"), QStringLiteral("running")},
                                               {QStringLiteral("network"), QStringLiteral("testnet")}});
        QCOMPARE(m_backend->state(), QStringLiteral("running"));
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
    }

    // A delivery still waiting when the app unloads is answered failed: the app went before it
    // could act. The unload is done once intents_module has replied to that answer.
    void aDeliveryWaitingAtUnloadIsAnsweredFailed() {
        m_modules->zebrad_module.holdStatus = true;
        startBackend();
        m_modules->holdResponds = true;
        deliver("d-10", "zcash.node.configure", R"({"network":"mainnet"})");
        QTest::qWait(100);
        QVERIFY(unload() == LogosShutdown::Asynchronous);
        QCOMPARE(m_modules->responds.size(), 1);
        verifyFailed(0, "d-10");
        QTest::qWait(100);
        QCOMPARE(m_finished, 0);
        m_modules->releaseRespond();
        QCOMPARE(m_finished, 1);
    }

    // With no delivery taken there is nothing to wait for.
    void withNothingTakenTheUnloadIsDoneAtOnce() {
        startBackend();
        QVERIFY(unload() == LogosShutdown::Synchronous);
        QTest::qWait(100);
        QCOMPARE(m_finished, 0);
        QVERIFY(m_modules->responds.isEmpty());
    }

    // deliver() took it and its queued step hasn't run yet: the unload still waits for its answer,
    // which that step sends, failed.
    void anUnloadRightAfterDeliverWaitsForItsAnswer() {
        startBackend();
        QTRY_COMPARE(m_backend->state(), QStringLiteral("stopped"));
        m_modules->holdResponds = true;
        QCOMPARE(deliver("d-13", "zcash.node.configure", R"({"network":"mainnet"})"), QString(R"({"ok":true})"));
        QVERIFY(unload() == LogosShutdown::Asynchronous);
        QTRY_COMPARE(m_modules->responds.size(), 1);
        verifyFailed(0, "d-13");
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
        QTest::qWait(100);
        QCOMPARE(m_finished, 0);
        m_modules->releaseRespond();
        QCOMPARE(m_finished, 1);
    }

    // An answer already sent, intents_module's reply still to come: the unload waits for it.
    void anUnloadWaitsForAnAnswerInFlight() {
        startBackend();
        m_modules->holdResponds = true;
        deliver("d-14", "zcash.node.configure", R"({"network":"mainnet"})");
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QVERIFY(m_modules->responds.first().ok);
        QVERIFY(unload() == LogosShutdown::Asynchronous);
        QTest::qWait(100);
        QCOMPARE(m_finished, 0);
        m_modules->releaseRespond();
        QCOMPARE(m_finished, 1);
    }

    // A delivery during the unload is taken, not refused (intents_module would wait for its
    // backstop), answered failed, and waited for too.
    void aDeliveryDuringTheUnloadIsAnsweredAndWaitedFor() {
        startBackend();
        m_modules->holdResponds = true;
        deliver("d-15", "zcash.node.configure", R"({"network":"mainnet"})");
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QVERIFY(unload() == LogosShutdown::Asynchronous);
        QCOMPARE(deliver("d-16", "zcash.node.configure", R"({"network":"testnet"})"), QString(R"({"ok":true})"));
        QTRY_COMPARE(m_modules->responds.size(), 2);
        verifyFailed(1, "d-16");
        QCOMPARE(m_backend->network(), QStringLiteral("mainnet"));
        m_modules->releaseRespond();
        QTest::qWait(100);
        QCOMPARE(m_finished, 0);
        m_modules->releaseRespond();
        QCOMPARE(m_finished, 1);
    }

    // Once the unload is done the host may tear the backend down before an answer goes out: a
    // delivery then is refused, not taken.
    void aDeliveryAfterTheUnloadIsDoneIsRefused() {
        startBackend();
        m_modules->holdResponds = true;
        deliver("d-17", "zcash.node.configure", R"({"network":"mainnet"})");
        QTRY_COMPARE(m_modules->responds.size(), 1);
        QVERIFY(unload() == LogosShutdown::Asynchronous);
        m_modules->releaseRespond();
        QCOMPARE(m_finished, 1);
        QCOMPARE(deliver("d-18", "zcash.node.configure", R"({"network":"testnet"})"), QString(R"({"ok":false})"));
        QTest::qWait(200);
        QCOMPARE(m_modules->responds.size(), 1);
        QCOMPARE(m_finished, 1);
        QVERIFY2(logged("d-18"), qPrintable(g_warnings.join(u'\n')));
    }

    // ...and the same after an unload that was done at once.
    void aDeliveryAfterASynchronousUnloadIsRefused() {
        startBackend();
        QVERIFY(unload() == LogosShutdown::Synchronous);
        QCOMPARE(deliver("d-19", "zcash.node.configure", R"({"network":"mainnet"})"), QString(R"({"ok":false})"));
        QTest::qWait(200);
        QVERIFY(m_modules->responds.isEmpty());
        QCOMPARE(m_finished, 0);
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
        QVERIFY2(logged("d-19"), qPrintable(g_warnings.join(u'\n')));
    }

    // Several at once, waiting and just taken: each is answered failed, and the unload is done
    // once, after the last reply.
    void severalPendingDeliveriesAtUnload() {
        m_modules->zebrad_module.holdStatus = true;
        startBackend();
        m_modules->holdResponds = true;
        deliver("d-20", "zcash.node.configure", R"({"network":"mainnet"})");
        deliver("d-21", "zcash.node.configure", R"({"network":"testnet"})");
        QTest::qWait(100);
        deliver("d-22", "zcash.node.configure", R"({"network":"mainnet"})");
        QVERIFY(unload() == LogosShutdown::Asynchronous);
        QTRY_COMPARE(m_modules->responds.size(), 3);
        verifyFailed(0, "d-20");
        verifyFailed(1, "d-21");
        verifyFailed(2, "d-22");
        m_modules->releaseRespond();
        m_modules->releaseRespond();
        QTest::qWait(100);
        QCOMPARE(m_finished, 0);
        m_modules->releaseRespond();
        QCOMPARE(m_finished, 1);
        QTest::qWait(100);
        QCOMPARE(m_finished, 1);
    }

    // A probe that fails says only that the module didn't answer, not that regtest is off: a
    // regtest delivery keeps waiting, and is answered as things stand once the wait is over.
    void aFailedProbeKeepsARegtestDeliveryWaiting() {
        m_modules->zebrad_module.regtest = true;
        m_modules->zebrad_module.failProbes = 1;
        startBackend();
        deliver("d-12", "zcash.node.configure", R"({"network":"regtest"})");
        QTest::qWait(300);
        QVERIFY(m_modules->responds.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(m_modules->responds.size(), 1, 10000);
    }
};

QTEST_GUILESS_MAIN(DeliverTest)
#include "deliver_test.moc"
