#include <QTest>
#include <QStandardPaths>

#include <QTemporaryDir>
#include <QFile>
#include <QLockFile>
#include <xmlindexdb.h>

#include "qtestcase.h"
#include "testconfig.h"
#include "kraftdoc.h"
#include "documentsaverxml.h"
#include "defaultprovider.h"
#include "kraftdb.h"
#include "docdigest.h"
#include "docposition.h"
#include "unitmanager.h"

void init_test_db()
{
    const QString dbName("__test.db");

    QDir sourceDir(TESTS_PATH);
    sourceDir.cdUp();
    const QByteArray ba {sourceDir.absolutePath().toLatin1()};
    qputenv("KRAFT_HOME", ba);

    QFile::remove(dbName);

    KraftDB::self()->dbConnect("QSQLITE", dbName, QString(), QString(), QString());

    SqlCommandList sqls = KraftDB::self()->parseCommandFile("create_schema.sql");
    QVERIFY(sqls.size() > 0);
    KraftDB::self()->processSqlCommands(sqls);

    sqls = KraftDB::self()->parseCommandFile("fill_schema_en.sql");
    QVERIFY(sqls.size() > 0);
    KraftDB::self()->processSqlCommands(sqls);

    sqls = KraftDB::self()->parseCommandFile("24_dbmigrate.sql");
    QVERIFY(sqls.size() > 0);
    KraftDB::self()->processSqlCommands(sqls);
}

class T_XmlSaver: public QObject {
    Q_OBJECT
private Q_SLOTS:

    // copies the example xml document to a temporary path that simulates the
    // storage tree of kraft.
    void initTestCase()
    {
        // the document index database goes to the local data dir, keep it out of the users real one
        QStandardPaths::setTestModeEnabled(true);

        Q_ASSERT(_dir.isValid());
        qputenv("KRAFT_DATA_DIR", _dir.path().toUtf8());

        // dir.path() returns the unique directory path
        const QString baseDir = DefaultProvider::self()->createV2BaseDir(_dir.path());

        const QString docPath = QString("%1/%2/").arg(baseDir).arg(_subdir);
        QDir d(docPath);
        d.mkpath(docPath);
        const QString filePath = d.filePath(_docUuid+".xml");
        qDebug() << "Example document path: " << docPath;

        const QString kraftHome{TESTS_PATH"/../"};
        const QString src{kraftHome+"xml/kraftdoc.xml"};
        qputenv("KRAFT_HOME", kraftHome.toUtf8());
        QVERIFY(QFile::copy(src, filePath));
        qDebug() << "Copied from" << src << "to filepath" << filePath;

        // generate the index
        XmlIndexDb indx;

        QFileInfo fi(docPath);
        QVERIFY(fi.exists());

        init_test_db();
    }

    void xmlVerify()
    {
        DocumentSaverXML xmlSaver;

        const QString kraftHome{TESTS_PATH};
        QVERIFY(!kraftHome.isEmpty());
        const QString src{kraftHome+"/../xml/kraftdoc.xml"};

        const QString schema{kraftHome+"/../xml/kraftdoc.xsd"};
        const QUrl schemaFile = QUrl::fromLocalFile(schema);
        QVERIFY(xmlSaver.verifyXmlFile(schemaFile, src));

    }

    void loadMetaAndHeader()
    {
        DocumentSaverXML xmlSaver;

        KraftDoc doc;
        QVERIFY(doc.state().isNew());
        QVERIFY(xmlSaver.loadByIdent(_docIdent, &doc));

        QCOMPARE(doc.ident(), "20110127");
        QCOMPARE(doc.docTypeStr(), "Rechnung");
        QCOMPARE(doc.whiteboard(), "whiteboard content");
        QCOMPARE(doc.uuid(), "f4deb784-6131-4e49-bd6d-92bd1355ea4d");
        QCOMPARE(doc.state().state(), KraftDocState::State::Final);
        QCOMPARE(doc.date(), QDate(2011, 1, 27));
        QCOMPARE(doc.timeOfSupplyStart(), QDateTime(QDate(2019, 11, 21), QTime(0,0)));
        QCOMPARE(doc.timeOfSupplyEnd(), QDateTime(QDate(2019, 11, 23), QTime(23,59, 59)));
        QCOMPARE(doc.owner(), "kf");
        QCOMPARE(doc.predecessor(), "id");
        QCOMPARE(doc.fullTax(), 19.0);
        QCOMPARE(doc.reducedTax(), 7.0);

        KraftAttrib attrib = doc.attribute("valid until");
        QCOMPARE(attrib.name(), "valid until");
        QCOMPARE(attrib.type(), KraftAttrib::Type::Date);
        QCOMPARE(attrib.value().toDate(), QDate(2012, 1, 21));

        attrib = doc.attribute("counter");
        QCOMPARE(attrib.name(), "counter");
        QCOMPARE(attrib.type(), KraftAttrib::Type::Integer);
        QCOMPARE(attrib.value().toInt(), 21);

        attrib = doc.attribute("orderNumber");
        QCOMPARE(attrib.type(), KraftAttrib::Type::String);
        QCOMPARE(attrib.value().toString(), "PO-2010-4711");

        attrib = doc.attribute("archived");
        QCOMPARE(attrib.type(), KraftAttrib::Type::Bool);
        QCOMPARE(attrib.value().toBool(), true);

        attrib = doc.attribute("hoursSpent");
        QCOMPARE(attrib.type(), KraftAttrib::Type::Float);
        QCOMPARE(attrib.value().toFloat(), 12.50f);

        const QStringList tags = doc.allTags();
        QVERIFY(tags.contains("foo"));
        QVERIFY(tags.contains("bar"));
        QVERIFY(!doc.state().isNew());

        QCOMPARE(doc.addressUid(), "BMhh9EhLwr");;
        QCOMPARE(doc.address(), "Goofy Stambulchicz\nEntenhausener Weg 42\n92192 Spradsdorf");

        QCOMPARE(doc.projectLabel(), "hausgarten");
        QCOMPARE(doc.salut(), "lieber goofy,");
        QCOMPARE(doc.preText(), "Wir freuen uns, mit Dir Geschäfte machen zu können.");

        QCOMPARE(doc.postText(), "Danke für dein Interesse,");
        QCOMPARE(doc.goodbye(), "mit den besten Grüssen,");
        QCOMPARE(doc.dueDate(), QDate(2011, 2, 17));
        QCOMPARE(doc.paymentDueDays(), 21);
    }

    // Documents written before the time of supply was stored with the time of
    // day only have the date. They still have to load.
    void loadDateOnlyTimeOfSupply()
    {
        const QString src{QString(TESTS_PATH) + "/../xml/kraftdoc.xml"};
        QFile in(src);
        QVERIFY(in.open(QIODevice::ReadOnly | QIODevice::Text));
        QString xml = QString::fromUtf8(in.readAll());
        in.close();

        xml.replace("<start>2019-11-21T00:00:00</start>", "<start>2019-11-21</start>");
        xml.replace("<end>2019-11-23T23:59:59</end>", "<end>2019-11-23</end>");
        QVERIFY(xml.contains("<start>2019-11-21</start>"));

        const QString legacyFile{_dir.filePath("legacy-tos.xml")};
        QFile out(legacyFile);
        QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Text));
        QVERIFY(out.write(xml.toUtf8()) > 0);
        out.close();

        DocumentSaverXML xmlSaver;
        KraftDoc doc;
        QVERIFY(xmlSaver.loadFromFile(QFileInfo(legacyFile), &doc));

        QCOMPARE(doc.timeOfSupplyStart(), QDateTime(QDate(2019, 11, 21), QTime(0, 0)));
        QCOMPARE(doc.timeOfSupplyEnd(), QDateTime(QDate(2019, 11, 23), QTime(23, 59, 59)));
    }

    void loadItems()
    {
        DocumentSaverXML xmlSaver;

        KraftDoc doc;
        QVERIFY(doc.state().isNew());

        QVERIFY(xmlSaver.loadByIdent(_docIdent, &doc));

        DocPositionList list = doc.positions();
        QCOMPARE(list.count(), 7);

        DocPosition *dp = list[0];
        QCOMPARE(dp->type(), DocPosition::Type::Position);
        QCOMPARE(dp->text(), QStringLiteral("first item"));
        QCOMPARE(dp->amount(), 8.4);
        QCOMPARE(dp->unit().einheitSingular(), QStringLiteral("sm"));
        QCOMPARE(dp->taxType(), DocPosition::Tax::Full);
        QCOMPARE(dp->unitPrice().toDouble(), 22.21);
        QCOMPARE(dp->overallPrice().toDouble(), 186.56);

        QVERIFY(dp->hasTag("Work"));

        dp = list[1];
        QCOMPARE(dp->type(), DocPosition::Type::Position);
        QCOMPARE(dp->text(), QStringLiteral("second item"));
        QCOMPARE(dp->amount(), 4.4);
        QCOMPARE(dp->unit().einheitSingular(), QStringLiteral("cbm"));
        QCOMPARE(dp->taxType(), DocPosition::Tax::Reduced);
        QCOMPARE(dp->unitPrice().toDouble(), 33.33);
        QCOMPARE(dp->overallPrice().toDouble(), 146.65);

        QVERIFY(dp->hasTag("Work"));
        QVERIFY(dp->hasTag("Plants"));

        // Alternative items keep their price, but it does not count.
        dp = list[2];
        QCOMPARE(dp->type(), DocPosition::Type::Alternative);
        QCOMPARE(dp->unitPrice().toDouble(), 22.21);
        QCOMPARE(dp->overallPrice().toDouble(), 0.0);

        // A text item has neither amount nor price.
        dp = list[4];
        QCOMPARE(dp->type(), DocPosition::Type::Text);
        QCOMPARE(dp->taxType(), DocPosition::Tax::None);
        QCOMPARE(dp->overallPrice().toDouble(), 0.0);

        // Demand items are not part of the sums either.
        dp = list[5];
        QCOMPARE(dp->type(), DocPosition::Type::Demand);
        QCOMPARE(dp->unit().einheitSingular(), QStringLiteral("pausch."));
        QCOMPARE(dp->unitPrice().toDouble(), 450.00);
        QCOMPARE(dp->overallPrice().toDouble(), 0.0);

        // The discount item counts with its negative price.
        dp = list[6];
        QCOMPARE(dp->type(), DocPosition::Type::ExtraDiscount);
        QCOMPARE(dp->taxType(), DocPosition::Tax::Full);
        QCOMPARE(dp->overallPrice().toDouble(), -23.99);

        const KraftAttrib discount = dp->attribute(DocPosition::Discount);
        QCOMPARE(discount.type(), KraftAttrib::Type::Float);
        QCOMPARE(discount.value().toFloat(), 5.0f);
    }

    void completeRoundTrip()
    {
        DocumentSaverXML xmlSaver;

        // --- Build the source document ---
        KraftDoc doc;
        doc.setDate(QDate(2024, 6, 15));
        doc.setDocType("Rechnung");
        doc.setIdent("RT-2024-001");
        doc.setWhiteboard("roundtrip whiteboard");
        doc.setPredecessor("prev-id");
        doc.setTaxValues(19.0, 7.0);

        // client block
        doc.setAddress("Max Mustermann\nMusterstraße 1\n12345 Musterstadt");
        doc.setAddressUid("uid-mustermann");

        // header block
        doc.setProjectLabel("Musterprojekt");
        doc.setTimeOfSupply(QDateTime(QDate(2024, 6, 10), QTime(8, 30)),
                            QDateTime(QDate(2024, 6, 12), QTime(16, 45)));
        doc.setSalut("Sehr geehrter Herr Mustermann,");
        doc.setPreTextRaw("Wir erlauben uns, folgende Positionen in Rechnung zu stellen.");

        // footer block
        // the macro has to survive the save, not be expanded into the file
        doc.setPostTextRaw("Bitte überweisen Sie den Betrag bis zum DUE_DATE.");
        doc.setGoodbye("Mit freundlichen Grüßen");
        doc.setDueDate(QDate(2024, 7, 6));
        doc.setBuyerRef("04011000-1234512345-06");

        // two line items
        DocPosition *pos1 = doc.createPosition();
        pos1->setText("Arbeitsleistung");
        pos1->setAmount(8.0);
        pos1->setUnit(UnitManager::self()->getUnit("Hour"));
        pos1->setUnitPrice(Geld(85.00));
        pos1->setTaxType(DocPosition::Tax::Full);
        pos1->wipeAndSetTags(QStringList{"Work"});

        DocPosition *pos2 = doc.createPosition();
        pos2->setText("Material");
        pos2->setAmount(3.0);
        pos2->setUnit(UnitManager::self()->getUnit("sm"));
        pos2->setUnitPrice(Geld(12.50));
        pos2->setTaxType(DocPosition::Tax::Reduced);
        pos2->wipeAndSetTags(QStringList{"Material"});

        // --- Save ---
        QVERIFY(xmlSaver.saveDocument(&doc));
        const QString savedFile = xmlSaver.lastSavedFileName();
        QVERIFY(!savedFile.isEmpty());
        QVERIFY(QFileInfo::exists(savedFile));

        // --- Reload ---
        KraftDoc doc2;
        doc2.setTaxValues(19.0, 7.0);
        QVERIFY(xmlSaver.loadFromFile(QFileInfo(savedFile), &doc2));

        // meta block
        QCOMPARE(doc2.docTypeStr(),   QString("Rechnung"));
        QCOMPARE(doc2.ident(),        QString("RT-2024-001"));
        QCOMPARE(doc2.whiteboard(),   QString("roundtrip whiteboard"));
        QCOMPARE(doc2.date(),         QDate(2024, 6, 15));
        QCOMPARE(doc2.predecessor(),  QString("prev-id"));
        QCOMPARE(doc2.fullTax(),      19.0);
        QCOMPARE(doc2.reducedTax(),   7.0);
        QVERIFY(!doc2.uuid().isEmpty());

        // client block
        QCOMPARE(doc2.address(),    doc.address());
        QCOMPARE(doc2.addressUid(), QString("uid-mustermann"));

        // header block
        QCOMPARE(doc2.projectLabel(),                QString("Musterprojekt"));
        // the time of supply survives with the time of day
        QCOMPARE(doc2.timeOfSupplyStart(), QDateTime(QDate(2024, 6, 10), QTime(8, 30)));
        QCOMPARE(doc2.timeOfSupplyEnd(),   QDateTime(QDate(2024, 6, 12), QTime(16, 45)));
        QCOMPARE(doc2.salut(),                       QString("Sehr geehrter Herr Mustermann,"));
        QCOMPARE(doc2.preTextRaw(),                  doc.preTextRaw());

        // footer block
        QCOMPARE(doc2.postTextRaw(), QString("Bitte überweisen Sie den Betrag bis zum DUE_DATE."));
        QCOMPARE(doc2.goodbye(),     QString("Mit freundlichen Grüßen"));
        QCOMPARE(doc2.dueDate(),     QDate(2024, 7, 6));
        QCOMPARE(doc2.buyerRef(),    QString("04011000-1234512345-06"));

        // items
        DocPositionList items = doc2.positions();
        QCOMPARE(items.count(), 2);

        DocPosition *r1 = items[0];
        QCOMPARE(r1->text(),                  QString("Arbeitsleistung"));
        QCOMPARE(r1->amount(),                8.0);
        QCOMPARE(r1->unit().einheitSingular(), QString("Hour"));
        QCOMPARE(r1->unitPrice().toDouble(),  85.0);
        QCOMPARE(r1->taxType(),               DocPosition::Tax::Full);
        QVERIFY(r1->hasTag("Work"));

        DocPosition *r2 = items[1];
        QCOMPARE(r2->text(),                  QString("Material"));
        QCOMPARE(r2->amount(),                3.0);
        QCOMPARE(r2->unit().einheitSingular(), QString("sm"));
        QCOMPARE(r2->unitPrice().toDouble(),  12.5);
        QCOMPARE(r2->taxType(),               DocPosition::Tax::Reduced);
        QVERIFY(r2->hasTag("Material"));

        // totals survive the round-trip
        QCOMPARE(doc2.nettoSum().toDouble(),   doc.nettoSum().toDouble());
        QCOMPARE(doc2.bruttoSum().toDouble(),  doc.bruttoSum().toDouble());
    }

    // if the document file is locked by somebody else, saving fails and the
    // document is left unchanged, so that it can be saved again later
    void saveFailsOnLockedFile_data()
    {
        QTest::addColumn<int>("state");
        QTest::addColumn<QString>("ident");
        QTest::newRow("new") << int(KraftDocState::State::New) << QString();
        QTest::newRow("converted") << int(KraftDocState::State::Converted) << QStringLiteral("CONV-1");
    }

    void saveFailsOnLockedFile()
    {
        QFETCH(int, state);
        QFETCH(QString, ident);

        DocumentSaverXML xmlSaver;
        KraftDoc doc;
        doc.setDate(QDate(2024, 8, 1));
        doc.setDocType("Rechnung");
        doc.setUuid(QUuid::createUuid().toString(QUuid::WithoutBraces));
        doc.setIdent(ident);
        doc.state().setState(static_cast<KraftDocState::State>(state));
        const QDateTime lastModified = doc.lastModified();

        QLockFile other(DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::XmlDocs) + "/" + doc.uuid() + ".xml.lock");
        QVERIFY(other.tryLock(0));

        QVERIFY(!xmlSaver.saveDocument(&doc));
        QCOMPARE(int(doc.state().state()), state);
        QCOMPARE(doc.ident(), ident);
        QCOMPARE(doc.lastModified(), lastModified);
        QVERIFY(xmlSaver.lastError().contains("being saved by another user"));

        other.unlock();
        QVERIFY(xmlSaver.saveDocument(&doc));
        QVERIFY(xmlSaver.lastError().isEmpty());
    }

    // the index has the state as written to the file, the caller still sees New
    void newDocIsIndexedAsDraft()
    {
        DocumentSaverXML xmlSaver;
        KraftDoc doc;
        doc.setDate(QDate(2024, 9, 1));
        doc.setDocType("Rechnung");
        QVERIFY(xmlSaver.saveDocument(&doc));
        QVERIFY(doc.state().isNew());

        XmlIndexDb indx;
        QCOMPARE(indx.findDigest("2024", doc.uuid()).state().state(), KraftDocState::State::Draft);
    }

    // two users open the same draft, one finalizes it (and moves it to another month):
    // the stale copy of the other one must not overwrite it
    void staleSaveIsRejected_data()
    {
        QTest::addColumn<QDate>("newDate");
        QTest::newRow("same month") << QDate(2024, 1, 15);
        QTest::newRow("moved") << QDate(2024, 2, 15);
    }

    void staleSaveIsRejected()
    {
        QFETCH(QDate, newDate);

        DocumentSaverXML xmlSaver;
        KraftDoc doc;
        doc.setDate(QDate(2024, 1, 15));
        doc.setDocType("Rechnung");
        QVERIFY(xmlSaver.saveDocument(&doc));
        const QString uuid = doc.uuid();
        const QString firstFile = xmlSaver.lastSavedFileName();

        KraftDoc mine, stale;
        QVERIFY(xmlSaver.loadByUuid(uuid, &mine));
        QVERIFY(xmlSaver.loadByUuid(uuid, &stale));

        mine.setDate(newDate);
        mine.setIdent("FINAL-1");
        mine.state().setState(KraftDocState::State::Final);
        QVERIFY(xmlSaver.saveDocument(&mine));
        const QString finalFile = xmlSaver.lastSavedFileName();
        QCOMPARE(QFileInfo::exists(firstFile), firstFile == finalFile);

        stale.setWhiteboard("stale");
        QVERIFY(!xmlSaver.saveDocument(&stale));
        QVERIFY(xmlSaver.lastError().contains("changed or removed by another user"));
        QCOMPARE(QFileInfo::exists(firstFile), firstFile == finalFile);

        KraftDoc check;
        QVERIFY(xmlSaver.loadByUuid(uuid, &check));
        QCOMPARE(check.ident(), QString("FINAL-1"));
        QCOMPARE(check.state().state(), KraftDocState::State::Final);

        // the one who saved last can save again
        mine.setWhiteboard("again");
        QVERIFY(xmlSaver.saveDocument(&mine));

        // a removed document is not recreated by a stale copy
        QVERIFY(QFile::remove(finalFile));
        QVERIFY(!xmlSaver.saveDocument(&mine));
        QVERIFY(!QFileInfo::exists(finalFile));
    }

    // a date change to another month moves the document. The lock of the document is the
    // same for both months, and the old xml and pdf are only removed after saving.
    void monthChangeMovesDocument()
    {
        DocumentSaverXML xmlSaver;
        KraftDoc doc;
        doc.setDate(QDate(2024, 1, 20));
        doc.setDocType("Rechnung");
        QVERIFY(xmlSaver.saveDocument(&doc));
        const QString oldXml = xmlSaver.lastSavedFileName();

        KraftDoc moved;
        QVERIFY(xmlSaver.loadByUuid(doc.uuid(), &moved));

        XmlIndexDb indx;
        const QString oldPdf = indx.pdfPathByUuid(doc.uuid()).filePath();
        QVERIFY(QDir().mkpath(QFileInfo(oldPdf).absolutePath()));
        QFile pdf(oldPdf);
        QVERIFY(pdf.open(QIODevice::WriteOnly));
        pdf.close();

        // somebody else is saving the January version
        QLockFile other(DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::XmlDocs) + "/" + doc.uuid() + ".xml.lock");
        QVERIFY(other.tryLock(0));

        moved.setDate(QDate(2024, 2, 20));
        const QString newXml = xmlSaver.xmlDocFileName(&moved);
        QVERIFY(newXml != oldXml);
        QVERIFY(!xmlSaver.saveDocument(&moved));
        QVERIFY(QFileInfo::exists(oldXml));
        QVERIFY(QFileInfo::exists(oldPdf));
        QVERIFY(!QFileInfo::exists(newXml));

        other.unlock();
        QVERIFY(xmlSaver.saveDocument(&moved));
        QVERIFY(QFileInfo::exists(newXml));
        QVERIFY(!QFileInfo::exists(oldXml));
        QVERIFY(!QFileInfo::exists(oldPdf));
        QCOMPARE(indx.xmlPathByUuid(doc.uuid()).filePath(), newXml);
    }

    // a new document keeps the state New after saving. Saving the same object again
    // with a date in another month is no conflict, and moves the document.
    void monthChangeOfNewDocument()
    {
        DocumentSaverXML xmlSaver;
        KraftDoc doc;
        doc.setDate(QDate(2024, 3, 20));
        doc.setDocType("Rechnung");
        QVERIFY(xmlSaver.saveDocument(&doc));
        QVERIFY(doc.state().isNew());
        const QString oldXml = xmlSaver.lastSavedFileName();

        doc.setDate(QDate(2024, 4, 20));
        QVERIFY2(xmlSaver.saveDocument(&doc), qPrintable(xmlSaver.lastError()));
        QVERIFY(doc.state().isNew());
        const QString newXml = xmlSaver.lastSavedFileName();
        QVERIFY(newXml != oldXml);
        QVERIFY(QFileInfo::exists(newXml));
        QVERIFY(!QFileInfo::exists(oldXml));

        XmlIndexDb indx;
        QCOMPARE(indx.xmlPathByUuid(doc.uuid()).filePath(), newXml);
    }

    // Another user moved and finalized the document, but removing the old file failed. The index
    // still has the old file, which is unchanged. Saving must not win over the finalized version.
    void staleIndexDoesNotHideMovedDocument()
    {
        DocumentSaverXML xmlSaver;
        KraftDoc doc;
        doc.setDate(QDate(2024, 5, 20));
        doc.setDocType("Rechnung");
        QVERIFY(xmlSaver.saveDocument(&doc));
        const QString oldXml = xmlSaver.lastSavedFileName();

        KraftDoc stale;
        QVERIFY(xmlSaver.loadByUuid(doc.uuid(), &stale));

        // the version of the other user, written without updating the index of this user
        QFile file(oldXml);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QByteArray content = file.readAll();
        file.close();
        QVERIFY(content.contains("Draft"));
        content.replace("Draft", "Final").replace("2024-05-20", "2024-06-20");
        KraftDoc moved;
        moved.setUuid(doc.uuid());
        moved.setDate(QDate(2024, 6, 20));
        QFile movedFile(xmlSaver.xmlDocFileName(&moved));
        QTest::qSleep(20); // a newer modification time than the old file
        QVERIFY(movedFile.open(QIODevice::WriteOnly));
        QCOMPARE(movedFile.write(content), content.size());
        movedFile.close();

        QTest::qSleep(20);
        const bool saved = xmlSaver.saveDocument(&stale);

        XmlIndexDb indx;
        indx.refresh();
        QCOMPARE(indx.xmlPathByUuid(doc.uuid()).filePath(), movedFile.fileName());
        QVERIFY(!saved);
        QVERIFY(!xmlSaver.lastError().isEmpty());
    }

    // control characters, ie. from the old database, must not make a document unreadable
    void controlCharsAreDropped()
    {
        DocumentSaverXML xmlSaver;
        KraftDoc doc;
        doc.setDate(QDate(2024, 11, 1));
        doc.setDocType("Rechnung");
        const QString salut{"Sehr geehrte Frau Müller,"};
        doc.setSalut(QChar(0) + salut + QChar(3));
        doc.setAddress("Line 1\nLine 2");
        QVERIFY(xmlSaver.saveDocument(&doc));

        // written without them
        QFile file(xmlSaver.lastSavedFileName());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QByteArray content = file.readAll();
        file.close();
        QVERIFY(!content.contains('\0'));
        QVERIFY(!content.contains('\x03'));

        // a file that already has one can be loaded and saved
        content.insert(content.indexOf("<salut>") + 7, '\0');
        QVERIFY(content.contains('\0'));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(content), content.size());
        file.close();

        KraftDoc loaded;
        QVERIFY(xmlSaver.loadByUuid(doc.uuid(), &loaded));
        QCOMPARE(loaded.salut(), salut);
        QCOMPARE(loaded.address(), QString("Line 1\nLine 2"));
        QVERIFY(xmlSaver.saveDocument(&loaded));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains('\0'));
    }

    void writeErrorIsReported()
    {
        DocumentSaverXML xmlSaver;
        KraftDoc doc;
        doc.setDate(QDate(2024, 10, 1));
        doc.setDocType("Rechnung");
        doc.createUuid();
        // a directory in place of the file can not be written, also not by root
        const QString file = xmlSaver.xmlDocFileName(&doc);
        QVERIFY(QDir().mkpath(file));

        QVERIFY(!xmlSaver.saveDocument(&doc));
        QVERIFY(xmlSaver.lastError().contains(file));
        QVERIFY(QDir().rmdir(file));
    }

    void checkTotals()
    {
        DocumentSaverXML xmlSaver;

        KraftDoc doc;
        doc.setTaxValues(19.0, 7.0);
        QVERIFY(xmlSaver.loadByIdent(_docIdent, &doc));

        XML::Totals t = xmlSaver.getLastTotals();
        long brutto = doc.bruttoSum().toLong();
        long netto = doc.nettoSum().toLong();
        qDebug() << "document netto" << netto << "and brutto" << brutto;
        QCOMPARE(t._brutto.toLong(), doc.bruttoSum().toLong());
        QCOMPARE(t._netto.toLong(), doc.nettoSum().toLong());
    }


private:
    QString _docTypeName;
    // needs to be defined according the example document in $KRAFT_HOME/xml
    const QString _subdir {"/xmldoc/2011/01"};
    const QString _docIdent {"20110127"};
    const QString _docUuid{"f4deb784-6131-4e49-bd6d-92bd1355ea4d"};
    QTemporaryDir _dir;

};

QTEST_MAIN(T_XmlSaver)

#include "t_xmlsaver.moc"
