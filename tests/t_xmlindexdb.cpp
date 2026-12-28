#include <QTest>
#include <QStandardPaths>

#include <QSqlQuery>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QProcess>
#include <optional>
#include <QtEnvironmentVariables>

#include <xmlindexdb.h>

#include "docdigest.h"
#include "qtestcase.h"
#include "testconfig.h"
#include "documentsaverxml.h"
#include "kraftdoc.h"
#include "defaultprovider.h"

class T_XmlIndexDb: public QObject {
    Q_OBJECT
private Q_SLOTS:

    // copies the example xml document to a temporary path that simulates the
    // storage tree of kraft.
    void initTestCase()
    {
        // the document index database goes to the local data dir, keep it out of the users real one
        QStandardPaths::setTestModeEnabled(true);

        Q_ASSERT(_dir.isValid());

        // dir.path() returns the unique directory path

        //        const QString kraftHome{TESTS_PATH};
        //        QVERIFY(!kraftHome.isEmpty());

        QProcess p;
        p.start("../bin/kraftdemodata", {"--lang", "de", _dir.path()}, QIODeviceBase::ReadOnly);
        p.waitForStarted();
        p.waitForFinished();

        int ex = p.exitCode();
        QCOMPARE(ex, 0);

        // read the output of the demo data script
        QByteArray all = p.readAllStandardOutput();
        qDebug() << "** all:" << all;
        Q_ASSERT(!all.isEmpty());

        // read until ": " from the back
        const QByteArray token{"Kraft base dir: "};
        int pos = all.lastIndexOf(token);

        QVERIFY(pos > 0);
        pos += token.length();
        QVERIFY(pos < all.length());

        // ...and cut out the test dir
        _baseDir = all.right(all.length() - pos);
        _baseDir.chop(1);
        qDebug() << "Base dir:" << _baseDir;
        // kraftdemodata ran in another process, register its dir as current one (writes Kraft2.ini into _dir)
        qputenv("KRAFT_DATA_DIR", _dir.path().toUtf8());
        QVERIFY(DefaultProvider::self()->switchToV2BaseDir(_baseDir));
        // construct only now, after the v2 dir is set up, because the index is tied to the v2 dir
        _indx.emplace();
    }

    void checkPathesByIdent()
    {
        const QString sExp{_baseDir + "/xmldoc/2026/06/181d923a-365b-5ae0-a8f5-5462603603c4"};
        {
            const QFileInfo s{ _indx->xmlPathByIdent("202625-9001")};
            QCOMPARE(s.filePath(), sExp+".xml");
        }
        {
            const QFileInfo s1{ _indx->pdfPathByIdent("202625-9001")};
            QCOMPARE(s1.filePath(), sExp+".pdf");
        }
    }

    void checkPathesByUuid()
    {
        const QString sExp{_baseDir + "/xmldoc/2026/06/18dd2db9-4b14-5cbc-aee5-8ad02ad0063d"};
        {
            const QFileInfo s{ _indx->xmlPathByUuid("18dd2db9-4b14-5cbc-aee5-8ad02ad0063d")};
            QCOMPARE(s.filePath(), sExp+".xml");
        }
        {
            const QFileInfo s1{ _indx->pdfPathByUuid("18dd2db9-4b14-5cbc-aee5-8ad02ad0063d")};
            QCOMPARE(s1.filePath(), sExp+".pdf");
        }
    }

    void findDigest()
    {
        DocDigest d = _indx->findDigest("2026", "18dd2db9-4b14-5cbc-aee5-8ad02ad0063d");
        QCOMPARE(d.clientAddress(), QString("Familie\nJulia und Markus Becker\nAm Oberberg 12\n91126 Schwabach"));
        QDate expD(2026,06,30);

        QCOMPARE(d.rawDate(), expD);
    }

    void addAndUpdateEntry()
    {
        KraftDoc doc;
        doc.setDocType("Rechnung");
        doc.setDate(QDate(2026, 3, 7));
        doc.setIdent("77-2026");
        doc.setUuid("aaaaaaaa-1111-2222-3333-444444444444");
        const int mapSize = XmlIndexDb::dateMap().size();
        _indx->addEntry(&doc);
        QCOMPARE(XmlIndexDb::dateMap().size(), mapSize + 1);

        const QString sExp{_baseDir + "/xmldoc/2026/03/aaaaaaaa-1111-2222-3333-444444444444.xml"};
        QCOMPARE(_indx->xmlPathByIdent("77-2026").filePath(), sExp);

        // date change moves the path to the new month and updates the digest and the date map
        doc.setDate(QDate(2026, 4, 1));
        doc.setWhiteboard("changed");
        _indx->updateEntry(&doc);
        QCOMPARE(_indx->xmlPathByUuid(doc.uuid()).filePath(), _baseDir + "/xmldoc/2026/04/aaaaaaaa-1111-2222-3333-444444444444.xml");
        QCOMPARE(XmlIndexDb::dateMap().size(), mapSize + 1);
        QVERIFY(XmlIndexDb::dateMap().contains(QDate(2026, 4, 1)));
        QVERIFY(!XmlIndexDb::dateMap().contains(QDate(2026, 3, 7)));

        DocDigest d = _indx->findDigest("2026", "2026/04/" + doc.uuid());
        QCOMPARE(d.rawDate(), QDate(2026, 4, 1));
        QCOMPARE(d.ident(), QString("77-2026"));
    }

    // the index database must not be in the v2 dir, which might be shared or synced
    void indexIsLocal()
    {
        const QString dbFile = XmlIndexDb::indexDbFile();
        QVERIFY(QFileInfo::exists(dbFile));
        QVERIFY(!dbFile.startsWith(_baseDir));
        QVERIFY(!QFileInfo::exists(_baseDir + "/kraftindx.db"));

        // named after the current dir entry of Kraft2.ini, which is the last component of the v2 dir
        const QString currDir = QDir(_baseDir).dirName();
        QCOMPARE(DefaultProvider::self()->currentV2DirUniqueSnippet(), currDir);
        QVERIFY(QFileInfo(dbFile).fileName().startsWith(QString("kraftindx-%1-").arg(currDir)));

        // a copy of the data tree has the same snippet, but needs its own index
        QTemporaryDir copy;
        const QString copyDir = copy.path() + "/" + currDir;
        QVERIFY(QDir().mkpath(copyDir));
        qputenv("KRAFT_DATA_DIR", copy.path().toUtf8());
        QVERIFY(DefaultProvider::self()->switchToV2BaseDir(copyDir));
        QCOMPARE(DefaultProvider::self()->currentV2DirUniqueSnippet(), currDir);
        const QString copyDbFile = XmlIndexDb::indexDbFile();
        qputenv("KRAFT_DATA_DIR", _dir.path().toUtf8());
        QVERIFY(DefaultProvider::self()->switchToV2BaseDir(_baseDir));
        QVERIFY(copyDbFile != dbFile);
        QCOMPARE(XmlIndexDb::indexDbFile(), dbFile);
    }

    // changes made to the xml tree by others, ie. through syncing, are picked up by refresh()
    void refreshPicksUpExternalChanges()
    {
        const QString uuidMoved{"18dd2db9-4b14-5cbc-aee5-8ad02ad0063d"};
        const QString identRemoved{"202625-9001"};
        const QString xmlDir{_baseDir + "/xmldoc/2026"};

        QVERIFY(!_indx->xmlPathByIdent(identRemoved).filePath().isEmpty());

        // a document was moved to another month
        QVERIFY(QDir().mkpath(xmlDir + "/05"));
        QVERIFY(QFile::rename(xmlDir + "/06/" + uuidMoved + ".xml", xmlDir + "/05/" + uuidMoved + ".xml"));
        // a document was removed
        QVERIFY(QFile::remove(_indx->xmlPathByIdent(identRemoved).filePath()));
        // a sync client created a conflict file
        QVERIFY(QFile::copy(xmlDir + "/05/" + uuidMoved + ".xml", xmlDir + "/06/" + uuidMoved + " (conflicted copy).xml"));

        QVERIFY(_indx->refresh());
        // nothing changed since the last refresh
        QVERIFY(!_indx->refresh());

        QCOMPARE(_indx->xmlPathByUuid(uuidMoved).filePath(), xmlDir + "/05/" + uuidMoved + ".xml");
        QVERIFY(_indx->xmlPathByIdent(identRemoved).filePath().isEmpty());
        // added in addAndUpdateEntry without a file
        QVERIFY(_indx->xmlPathByUuid("aaaaaaaa-1111-2222-3333-444444444444").filePath().isEmpty());
    }

    // if a document exists in two month folders, the newest file is used and the
    // index does not flip between them on every refresh
    void duplicateUuidUsesNewestFile()
    {
        const QString uuid{"18dd2db9-4b14-5cbc-aee5-8ad02ad0063d"};
        const QString current = _indx->xmlPathByUuid(uuid).filePath();
        QVERIFY(!current.isEmpty());

        // an outdated copy in another folder, older than the current file
        const QString xmlDir{_baseDir + "/xmldoc/2026"};
        QVERIFY(QDir().mkpath(xmlDir + "/02"));
        const QString old = xmlDir + "/02/" + uuid + ".xml";
        QVERIFY(QFile::copy(current, old));
        {
            QFile f(old);
            QVERIFY(f.open(QIODevice::ReadWrite));
            QVERIFY(f.setFileTime(QFileInfo(current).lastModified().addSecs(-3600), QFileDevice::FileModificationTime));
        }

        _indx->refresh();
        QCOMPARE(_indx->xmlPathByUuid(uuid).filePath(), current);
        QVERIFY(!_indx->refresh());
        QVERIFY(!_indx->refresh());
        QCOMPARE(_indx->xmlPathByUuid(uuid).filePath(), current);

        QVERIFY(QFile::remove(old));
    }

    // a file changed with the same mtime, ie. within the mtime resolution of SMB,
    // is detected through its changed size
    void refreshDetectsSizeChangeWithSameMtime()
    {
        const QString uuid{"18dd2db9-4b14-5cbc-aee5-8ad02ad0063d"};
        const QString fileName = _indx->xmlPathByUuid(uuid).filePath();
        QFile file(fileName);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QByteArray content = file.readAll();
        const QDateTime mtime = file.fileTime(QFileDevice::FileModificationTime);
        file.close();

        QVERIFY(content.contains("Am Oberberg 12\n"));
        content.replace("Am Oberberg 12\n", "Am Oberberg 123\n");
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(file.write(content) == content.size());
        QVERIFY(file.flush()); // otherwise close() writes and sets a new mtime
        QVERIFY(file.setFileTime(mtime, QFileDevice::FileModificationTime));
        file.close();
        QCOMPARE(QFileInfo(fileName).lastModified().toMSecsSinceEpoch(), mtime.toMSecsSinceEpoch());

        QVERIFY(_indx->refresh());
        const DocDigest d = _indx->findDigest("2026", uuid);
        QVERIFY(d.clientAddress().contains("Am Oberberg 123"));
    }

    // a second Kraft process has already updated the shared index, so that the scan finds
    // no changed file. The change still has to be reported once.
    void refreshDetectsOtherProcess()
    {
        QVERIFY(!_indx->refresh());
        const QString uuid{"18dd2db9-4b14-5cbc-aee5-8ad02ad0063d"};
        {
            QSqlDatabase other = QSqlDatabase::addDatabase("QSQLITE", "otherProcess");
            other.setDatabaseName(XmlIndexDb::indexDbFile());
            QVERIFY(other.open());
            QSqlQuery q(other);
            QVERIFY(q.exec(QString("UPDATE docindex SET docDate='2026-06-29' WHERE uuid='%1'").arg(uuid)));
            QCOMPARE(q.numRowsAffected(), 1);
        }
        QSqlDatabase::removeDatabase("otherProcess");

        QVERIFY(_indx->refresh());
        QVERIFY(XmlIndexDb::dateMap().values(QDate(2026, 6, 29)).contains("2026/05/" + uuid));
        QVERIFY(!_indx->refresh());
    }

private:
    // needs to be defined according the example document in $KRAFT_HOME/xml
    QTemporaryDir _dir;
    std::optional<XmlIndexDb> _indx;
    QString _baseDir;
};

QTEST_MAIN(T_XmlIndexDb)

#include "t_xmlindexdb.moc"
