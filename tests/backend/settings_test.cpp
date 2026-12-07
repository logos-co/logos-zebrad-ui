// The node's settings and the regtest probe are asked again on each poll until they're answered.
// A call can fail while the backend comes up (the module may not know its token yet), and the
// settings form waits for the settings, the network picker and a regtest request for the probe.
// One read and one probe are out at a time, and a read's reply from before a switch of network or
// a save is dropped: the form reloads whenever the settings change, and would lose what the person
// typed. One save is out at a time, and the network stays while it is: a refused save keeps the
// settings and what was typed, and one with no reply reads the settings again.

#include "ZebradBackend.h"
#include "logos_sdk.h"

#include <QtTest>

#include <memory>

namespace {
QString settingsOf(const char* network) {
    return QStringLiteral(R"({"dataDir":"/data/%1"})").arg(QLatin1String(network));
}
} // namespace

class SettingsTest : public QObject {
    Q_OBJECT

    std::unique_ptr<LogosModules> m_modules;
    std::unique_ptr<ZebradBackend> m_backend;

    ZebradModule& node() { return m_modules->zebrad_module; }

    void startBackend() {
        if (!m_modules) m_modules = std::make_unique<LogosModules>();
        m_backend = std::make_unique<ZebradBackend>();
        m_backend->_logosCoreSetLogosModulesPtr_(m_modules.get());
        m_backend->_logosCoreSetContext_({}, {}, {});
    }

private slots:
    void cleanup() {
        m_backend.reset();
        m_modules.reset();
    }

    void aFailedReadIsAskedAgainUntilTheSettingsArrive() {
        m_modules = std::make_unique<LogosModules>();
        m_modules->zebrad_module.failConfigReads = 1;
        m_backend = std::make_unique<ZebradBackend>();
        m_backend->_logosCoreSetLogosModulesPtr_(m_modules.get());
        m_backend->_logosCoreSetContext_({}, {}, {});

        QTRY_VERIFY_WITH_TIMEOUT(!m_backend->configJson().isEmpty(), 10000);
        QCOMPARE(m_backend->configJson(), settingsOf("testnet"));
        const int reads = m_modules->zebrad_module.configReads;
        QVERIFY(reads >= 2);
        // Once they have arrived, the polls don't ask again.
        QTest::qWait(2500);
        QCOMPARE(m_modules->zebrad_module.configReads, reads);
    }

    void aFailedRegtestProbeIsAskedAgain() {
        m_modules = std::make_unique<LogosModules>();
        m_modules->zebrad_module.regtest = true;
        m_modules->zebrad_module.failProbes = 1;
        m_backend = std::make_unique<ZebradBackend>();
        m_backend->_logosCoreSetLogosModulesPtr_(m_modules.get());
        m_backend->_logosCoreSetContext_({}, {}, {});

        QTRY_COMPARE_WITH_TIMEOUT(m_backend->networksJson(), QStringLiteral(R"(["mainnet","testnet","regtest"])"), 10000);
        const int probes = m_modules->zebrad_module.probes;
        QVERIFY(probes >= 2);
        // Once it is answered, the polls don't ask again.
        QTest::qWait(2500);
        QCOMPARE(m_modules->zebrad_module.probes, probes);
    }

    // A regtest request that came while the first probe failed waits for the retry that answers.
    void aRegtestDeliveryAfterAFailedProbeWaitsForTheRetry() {
        m_modules = std::make_unique<LogosModules>();
        m_modules->zebrad_module.regtest = true;
        m_modules->zebrad_module.failProbes = 1;
        m_backend = std::make_unique<ZebradBackend>();
        m_backend->_logosCoreSetLogosModulesPtr_(m_modules.get());
        m_backend->_logosCoreSetContext_({}, {}, {});
        m_backend->deliver(QStringLiteral("d-1"), QStringLiteral("zcash.node.configure"),
                           QStringLiteral(R"({"network":"regtest"})"), QStringLiteral("requester_backend"));

        QTRY_COMPARE_WITH_TIMEOUT(m_modules->responds.size(), 1, 10000);
        QVERIFY2(m_modules->responds.first().ok, qPrintable(m_modules->responds.first().error));
        QCOMPARE(m_backend->network(), QStringLiteral("regtest"));
        QCOMPARE(m_modules->zebrad_module.probes, 2);
    }

    // A slow read and a slow probe: the polls don't send another while one is out.
    void aSlowReadOrProbeIsNotOverlapped() {
        m_modules = std::make_unique<LogosModules>();
        node().holdConfigReads = true;
        node().holdProbes = true;
        startBackend();
        QCOMPARE(node().configReads, 1);
        QCOMPARE(node().probes, 1);
        QTest::qWait(4500);  // two polls
        QCOMPARE(node().configReads, 1);
        QCOMPARE(node().probes, 1);
        node().answerConfigRead();
        node().answerProbe();
        QCOMPARE(m_backend->configJson(), settingsOf("testnet"));
    }

    // A read sent before a save and answered after it would bring back the settings the save
    // replaced: it is dropped.
    void aReadAnsweredAfterASaveIsDropped() {
        m_modules = std::make_unique<LogosModules>();
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("testnet"));
        node().holdConfigReads = true;
        m_backend->refresh();
        QCOMPARE(node().configReads, 2);
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/saved"})"));
        QTRY_COMPARE(m_backend->configJson(), QStringLiteral(R"({"dataDir":"/saved"})"));
        node().answerConfigRead();
        QCOMPARE(m_backend->configJson(), QStringLiteral(R"({"dataDir":"/saved"})"));
        QTest::qWait(2500);
        QCOMPARE(node().configReads, 2);
    }

    // A switch while a read is out, even back to the network it was for: its reply is dropped, and
    // the network shown is read once it is in, not alongside it.
    void aSwitchDuringAReadDropsItsReply() {
        m_modules = std::make_unique<LogosModules>();
        node().holdConfigReads = true;
        startBackend();                                          // reads testnet's
        m_backend->selectNetwork(QStringLiteral("mainnet"));
        m_backend->selectNetwork(QStringLiteral("testnet"));
        QCOMPARE(node().configReads, 1);
        node().answerConfigRead();
        QCOMPARE(m_backend->configJson(), QString());
        QCOMPARE(node().configReads, 2);
        node().answerConfigRead();
        QCOMPARE(m_backend->configJson(), settingsOf("testnet"));

        m_backend->selectNetwork(QStringLiteral("mainnet"));     // and on to another network
        QCOMPARE(node().configReads, 3);
        node().answerConfigRead();
        QCOMPARE(m_backend->configJson(), settingsOf("mainnet"));
    }

    // One save at a time: a second one, a switch of network and a start wait until it is in.
    void aSaveIsOutAloneAndKeepsTheNetwork() {
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("testnet"));
        node().holdConfigures = true;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/first"})"));
        QVERIFY(m_backend->saving());
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/second"})"));
        m_backend->selectNetwork(QStringLiteral("mainnet"));
        m_backend->start();
        QCOMPARE(node().configured.size(), 1);
        QCOMPARE(m_backend->network(), QStringLiteral("testnet"));
        QVERIFY(node().operations.isEmpty());
        node().answerConfigure();
        QVERIFY(!m_backend->saving());
        QCOMPARE(m_backend->configJson(), QStringLiteral(R"({"dataDir":"/first"})"));
        m_backend->selectNetwork(QStringLiteral("mainnet"));
        QCOMPARE(m_backend->network(), QStringLiteral("mainnet"));
    }

    // A refused save wrote nothing: the settings stay, so the form keeps what was typed, and the
    // error shows.
    void aRefusedSaveKeepsTheSettingsAndShowsWhy() {
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("testnet"));
        node().refuseConfigures = 1;
        const int reads = node().configReads;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/refused"})"));
        QTRY_VERIFY(!m_backend->saving());
        QCOMPARE(m_backend->lastError(), QStringLiteral("port 8232 is in use"));
        QCOMPARE(m_backend->configJson(), settingsOf("testnet"));
        QTest::qWait(2500);  // a poll
        QCOMPARE(node().configReads, reads);
    }

    // A save with no reply may have been written or not: the settings are read again, and the
    // error stays.
    void aSaveWithNoReplyReadsTheSettingsAgain() {
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("testnet"));
        node().failConfigures = 1;
        node().holdConfigReads = true;
        const int reads = node().configReads;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/lost"})"));
        QTRY_VERIFY(!m_backend->saving());
        QCOMPARE(m_backend->configJson(), QString());
        QCOMPARE(node().configReads, reads + 1);
        node().answerConfigRead();
        QCOMPARE(m_backend->configJson(), settingsOf("testnet"));
        QCOMPARE(m_backend->lastError(), QStringLiteral("no reply in 20000 ms"));
    }

    // The node started on another network while a save was out: the view follows it, and the
    // save's reply, for the network before, leaves that one's settings and error alone.
    void aSaveAnsweredAfterTheNodeMovedNetworkLeavesItAlone() {
        startBackend();
        QTRY_COMPARE(m_backend->configJson(), settingsOf("testnet"));
        node().holdConfigures = true;
        node().refuseConfigures = 1;
        m_backend->saveConfig(QStringLiteral(R"({"dataDir":"/refused"})"));
        node().status = {{QStringLiteral("state"), QStringLiteral("running")},
                         {QStringLiteral("network"), QStringLiteral("mainnet")}};
        QTRY_COMPARE_WITH_TIMEOUT(m_backend->network(), QStringLiteral("mainnet"), 5000);
        QTRY_COMPARE(m_backend->configJson(), settingsOf("mainnet"));
        QVERIFY(m_backend->saving());
        node().answerConfigure();
        QVERIFY(!m_backend->saving());
        QCOMPARE(m_backend->configJson(), settingsOf("mainnet"));
        QCOMPARE(m_backend->lastError(), QString());
    }
};

QTEST_GUILESS_MAIN(SettingsTest)
#include "settings_test.moc"
