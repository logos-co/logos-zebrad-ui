// Once the app unloads, the backend starts nothing new: no poll, no settings read, no regtest
// probe, and no node operation from a slot.

#include "ZebradBackend.h"
#include "logos_sdk.h"

#include <QtTest>

#include <memory>

class UnloadTest : public QObject {
    Q_OBJECT

    std::unique_ptr<LogosModules> m_modules;
    std::unique_ptr<ZebradBackend> m_backend;

    ZebradModule& node() { return m_modules->zebrad_module; }

    void startBackend() {
        m_modules = std::make_unique<LogosModules>();
        m_backend = std::make_unique<ZebradBackend>();
        m_backend->_logosCoreSetLogosModulesPtr_(m_modules.get());
        m_backend->_logosCoreSetContext_({}, {}, {});
        QTRY_COMPARE(m_backend->state(), QStringLiteral("stopped"));
    }

private slots:
    void cleanup() {
        m_backend.reset();
        m_modules.reset();
    }

    // A start or a stop answered after the unload doesn't poll.
    void aStartOrStopOutstandingAtUnloadPollsNothing() {
        startBackend();
        m_backend->start();
        m_backend->_logosCoreAboutToUnload_();
        int polls = node().statusCalls;
        node().answerOperation(true);
        QTest::qWait(100);
        QCOMPARE(node().statusCalls, polls);
        QVERIFY(!m_backend->busy());

        m_backend.reset();
        startBackend();
        m_backend->stop();
        m_backend->_logosCoreAboutToUnload_();
        polls = node().statusCalls;
        node().answerOperation(true);
        QTest::qWait(100);
        QCOMPARE(node().statusCalls, polls);
    }

    // A save answered after the unload, with no reply, reads nothing again.
    void aSaveOutstandingAtUnloadReadsNothing() {
        startBackend();
        QTRY_VERIFY(!m_backend->configJson().isEmpty());
        node().holdConfigures = true;
        node().failConfigures = 1;
        m_backend->saveConfig(QStringLiteral(R"({"cacheDir":"/elsewhere"})"));
        QVERIFY(m_backend->_logosCoreAboutToUnload_() == LogosShutdown::Synchronous);
        const int reads = node().configReads, polls = node().statusCalls;
        node().answerConfigure();
        QVERIFY(!m_backend->saving());
        QTest::qWait(2500);
        QCOMPARE(node().configReads, reads);
        QCOMPARE(node().statusCalls, polls);
    }

    // After the unload the slots and the poll timer call nothing.
    void nothingStartsAfterTheUnload() {
        startBackend();
        m_backend->_logosCoreAboutToUnload_();
        const int polls = node().statusCalls, reads = node().configReads, probes = node().probes;
        m_backend->start();
        m_backend->stop();
        m_backend->saveConfig(QStringLiteral(R"({"cacheDir":"/elsewhere"})"));
        m_backend->selectNetwork(QStringLiteral("mainnet"));
        m_backend->refresh();
        QTest::qWait(2500);
        QVERIFY(node().operations.isEmpty());
        QVERIFY(node().configured.isEmpty());
        QCOMPARE(node().statusCalls, polls);
        QCOMPARE(node().configReads, reads);
        QCOMPARE(node().probes, probes);
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
    }
};

QTEST_GUILESS_MAIN(UnloadTest)
#include "unload_test.moc"
