#include "test_server-info.h"
#include <QSet>
#include <QtTest/QtTest>

#include "../src/api/server-info.h"

static QSet<QString> asSet(const QStringList& values)
{
    return QSet<QString>(values.begin(), values.end());
}

void ServerInfoTest::testFeature() {
    ServerInfo info1;
    QString feature1 = "file-search,office-preview,seafile-pro";
    info1.parseFeatureFromStrings(feature1.split(','));
    QVERIFY(info1.proEdition);
    QVERIFY(info1.fileSearch);
    QVERIFY(info1.officePreview);
    QSet<QString> info1_set = asSet(feature1.split(','));
    QSet<QString> info1b_set = asSet(info1.getFeatureStrings());
    QCOMPARE(info1_set, info1b_set);

    ServerInfo info2;
    QString feature2 = "file-search,seafile-pro";
    info2.parseFeatureFromStrings(feature2.split(','));
    QVERIFY(info2.proEdition);
    QVERIFY(info2.fileSearch);
    QVERIFY(!info2.officePreview);
    QSet<QString> info2_set = asSet(feature2.split(','));
    QSet<QString> info2b_set = asSet(info2.getFeatureStrings());
    QCOMPARE(info2_set, info2b_set);

    ServerInfo info3;
    QString feature3 = "file-search,office-preview,seafile-pro";
    info3.parseFeatureFromStrings(feature3.split(','));
    QVERIFY(info3.proEdition);
    QVERIFY(info3.fileSearch);
    QVERIFY(info3.officePreview);
    QSet<QString> info3_set = asSet(feature3.split(','));
    QSet<QString> info3b_set = asSet(info3.getFeatureStrings());
    QCOMPARE(info3_set, info3b_set);

    info3.parseFeatureFromString("office-preview", false);
    QVERIFY(!info3.officePreview);
}

void ServerInfoTest::testVersion() {
    ServerInfo info;
    QString version = "1.2.4";
    info.parseVersionFromString(version);
    QCOMPARE(info.majorVersion, 1u);
    QCOMPARE(info.minorVersion, 2u);
    QCOMPARE(info.patchVersion, 4u);
    QCOMPARE(info.getVersionString(), version);
}

QTEST_APPLESS_MAIN(ServerInfoTest)
