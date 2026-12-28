/***************************************************************************
                    XML Document Index in a SQLite database
                             -------------------
    begin                : Oct. 2026
    copyright            : (C) 2026 by Klaas Freitag
    email                : kraft@freisturz.de
 ***************************************************************************/

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/
#include <QDir>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QHash>
#include <QStandardPaths>
#include <QUuid>
#include <QJsonArray>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>

#include "xmlindexdb.h"
#include "kraftdoc.h"
#include "documentman.h"
#include "defaultprovider.h"
#include "docdigest.h"
#include "format.h"
#include "doctype.h"

const QString XmlIndexDb::ConnectionName = QStringLiteral("kraftXmlIndex");
const int XmlIndexDb::SchemaVersion = 3;

QMultiMap<QDate, QString> XmlIndexDb::_dateMap = QMultiMap<QDate, QString>();
qint64 XmlIndexDb::_dataVersion{0};

namespace {
const QString DocColumns = QStringLiteral("uuid, ident, docType, docDate, subPath, lastModified, clientUid, clientAddress, prjtLabel, state, whiteboard");


bool execOrWarn(QSqlQuery &q, const QString &sql = QString())
{
    const bool ok = sql.isEmpty() ? q.exec() : q.exec(sql);
    if (!ok) {
        qWarning() << "XmlIndexDb: SQL error" << q.lastError().text() << "in" << q.lastQuery();
    }
    return ok;
}
}

XmlIndexDb::XmlIndexDb()
{
    initIndex();
}

QSqlDatabase XmlIndexDb::db() const
{
    // returns an invalid database object if initIndex failed
    return QSqlDatabase::database(ConnectionName, false);
}

// The index database is a local cache of the XML files. It is kept in the users local
// data directory and not in the v2 dir, because the v2 dir might be shared with other
// users or synced, which does not work with a SQLite database.
// There is one index database per v2 dir, named after the current dir snippet of the
// v2 dir as stored in Kraft2.ini, which is the same for all users of a shared v2 dir.
// The snippet is short and stays the same in a copied data tree, so a hash of the path is added.
QString XmlIndexDb::indexDbFile()
{
    const QString currDir = DefaultProvider::self()->currentV2DirUniqueSnippet();

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir dir{dataDir};
    dir.mkpath(dataDir);

    const QString v2Root = QDir(DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::Root)).canonicalPath();
    const QString pathHash = QString::fromLatin1(QCryptographicHash::hash(v2Root.toUtf8(), QCryptographicHash::Sha1).toHex().left(12));

    return dir.absoluteFilePath(QStringLiteral("kraftindx-%1-%2.db").arg(currDir, pathHash));
}

void XmlIndexDb::initIndex()
{
    const QString dbFile = indexDbFile();
    // XmlIndexDb objects are short living, only open once per base dir
    if (db().isOpen() && db().databaseName() == dbFile) {
        return;
    }

    if (!openDb(dbFile)) {
        return;
    }

    // XML files might have been added, changed or removed by other users of the
    // v2 dir since the index was last used, ie. through syncing. Bring it up to date.
    QElapsedTimer timer;
    timer.start();
    updateIndexFromXml();
    qDebug() << "Updated the index database in" << timer.elapsed() << "msec";

    _dataVersion = dataVersion();
    buildDateMap();
}

// Changes whenever another connection, ie. a second Kraft process of the same user,
// has committed to the index database. Own commits do not change it.
qint64 XmlIndexDb::dataVersion() const
{
    QSqlQuery q(db());
    return execOrWarn(q, QStringLiteral("PRAGMA data_version")) && q.next() ? q.value(0).toLongLong() : 0;
}

// refreshes
bool XmlIndexDb::refresh()
{
    if (!db().isOpen()) {
        return false;
    }
    const int changed = updateIndexFromXml();
    const qint64 version = dataVersion();
    if (changed == 0 && version == _dataVersion) {
        return false;
    }
    _dataVersion = version;
    buildDateMap();
    return true;
}

bool XmlIndexDb::openDb(const QString &dbFile)
{
    QSqlDatabase database;
    if (QSqlDatabase::contains(ConnectionName)) {
        database = QSqlDatabase::database(ConnectionName, false);
        if (database.databaseName() != dbFile) {
            // the base dir changed, ie. in tests. Reopen with the new file.
            database.close();
            database.setDatabaseName(dbFile);
            _dateMap.clear();
        }
    } else {
        database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), ConnectionName);
        database.setDatabaseName(dbFile);
    }

    if (!database.isOpen() && !database.open()) {
        qWarning() << "XmlIndexDb: Can not open index database" << dbFile << database.lastError().text();
        return false;
    }

    // The index can always be rebuilt from the xml files, so trade durability for speed:
    // WAL with synchronous=NORMAL avoids an fsync for every single index update.
    QSqlQuery q(database);
    execOrWarn(q, QStringLiteral("PRAGMA journal_mode=WAL"));
    execOrWarn(q, QStringLiteral("PRAGMA synchronous=NORMAL"));

    return createSchema();
}

bool XmlIndexDb::createSchema()
{
    QSqlQuery q(db());

    bool ok = execOrWarn(q, QStringLiteral("CREATE TABLE IF NOT EXISTS meta ("
                                           "key   TEXT PRIMARY KEY,"
                                           "value TEXT)"));
    ok = ok && execOrWarn(q, QStringLiteral("CREATE TABLE IF NOT EXISTS docindex ("
                                            "uuid          TEXT PRIMARY KEY,"
                                            "ident         TEXT,"
                                            "docType       TEXT NOT NULL,"
                                            "docDate       TEXT,"
                                            "subPath       TEXT NOT NULL,"
                                            "lastModified  TEXT,"
                                            "clientUid     TEXT,"
                                            "clientAddress TEXT,"
                                            "prjtLabel     TEXT,"
                                            "state         TEXT,"
                                            "whiteboard    TEXT,"
                                            "fileMtime     INTEGER,"
                                            "fileSize      INTEGER)"));
    ok = ok && execOrWarn(q, QStringLiteral("CREATE INDEX IF NOT EXISTS docindex_ident ON docindex(ident)"));
    ok = ok && execOrWarn(q, QStringLiteral("CREATE INDEX IF NOT EXISTS docindex_date ON docindex(docDate)"));

    if (ok) {
        q.prepare(QStringLiteral("INSERT OR IGNORE INTO meta (key, value) VALUES ('schemaVersion', :v)"));
        q.bindValue(":v", QString::number(SchemaVersion));
        ok = execOrWarn(q);
    }

    // The index is only a cache: If the schema version differs, drop it and build it again.
    if (ok && execOrWarn(q, QStringLiteral("SELECT value FROM meta WHERE key = 'schemaVersion'")) && q.next()) {
        const int version = q.value(0).toInt();
        q.finish();
        if (version != SchemaVersion) {
            qDebug() << "Index schema version" << version << "differs from" << SchemaVersion << ", rebuilding";
            ok = execOrWarn(q, QStringLiteral("DROP TABLE docindex"));
            ok = ok && execOrWarn(q, QStringLiteral("DELETE FROM meta WHERE key = 'schemaVersion'"));
            ok = ok && createSchema();
        }
    }
    return ok;
}

const QFileInfo XmlIndexDb::fullPathWithExtension(const QString &subPath, const QString &extension)
{
    QFileInfo fi;
    if (subPath.isEmpty())
        return fi;

    QString re{subPath};
    if (!extension.isEmpty()) {
        if (!extension.startsWith('.')) {
            re.append('.');
        }
        re.append(extension);
    }

    Q_ASSERT(extension.endsWith("pdf") || extension.endsWith("xml"));

    const auto pathSelect{extension.endsWith("pdf", Qt::CaseInsensitive) ? DefaultProvider::KraftV2Dir::PdfDocs : DefaultProvider::KraftV2Dir::XmlDocs};
    const QString dir{DefaultProvider::self()->kraftV2Dir(pathSelect)};

    fi.setFile(QDir(dir), re);

    return fi;
}

QString XmlIndexDb::subPathBy(const QString &column, const QString &value)
{
    if (value.isEmpty() || !db().isOpen()) {
        qDebug() << "WRN: Value is empty or db closed!";
        return QString();
    }

    // column is never user input, only "uuid" or "ident"
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT subPath FROM docindex WHERE %1 = :v").arg(column));
    q.bindValue(":v", value);
    if (execOrWarn(q) && q.next()) {
        return q.value(0).toString();
    }
    return QString();
}

const QFileInfo XmlIndexDb::xmlPathByUuid(const QString &uuid)
{
    return fullPathWithExtension(subPathBy(QStringLiteral("uuid"), uuid), ".xml");
}

const QFileInfo XmlIndexDb::xmlPathByIdent(const QString &ident)
{
    const QString sp = subPathBy(QStringLiteral("ident"), ident);
    return fullPathWithExtension(sp, ".xml");
}

// so far, for the pdf path, only the extension is changed from xml to pdf.
const QFileInfo XmlIndexDb::pdfPathByUuid(const QString &uuid)
{
    return fullPathWithExtension(subPathBy(QStringLiteral("uuid"), uuid), ".pdf");
}

const QFileInfo XmlIndexDb::pdfPathByIdent(const QString &ident)
{
    return fullPathWithExtension(subPathBy(QStringLiteral("ident"), ident), ".pdf");
}

bool XmlIndexDb::pdfOutdated(const QString &uuid)
{
    if (uuid.isEmpty())
        return false;

    const QFileInfo fiPdf = pdfPathByUuid(uuid);
    const QFileInfo fiXml = xmlPathByUuid(uuid);

    if (!fiPdf.exists())
        return true;

    return fiPdf.lastModified() < fiXml.lastModified();
}

const QMultiMap<QDate, QString> &XmlIndexDb::dateMap()
{
    return _dateMap;
}

void XmlIndexDb::buildDateMap()
{
    _dateMap.clear();
    QSqlQuery q(db());
    q.setForwardOnly(true);
    if (!execOrWarn(q, QStringLiteral("SELECT docDate, subPath FROM docindex"))) {
        return;
    }
    while (q.next()) {
        const QDate d = QDate::fromString(q.value(0).toString(), Qt::ISODate);
        if (d.isValid()) {
            _dateMap.insert(d, q.value(1).toString());
        }
    }
    qDebug() << "Date map contains" << _dateMap.size() << "documents";
}

DocDigest XmlIndexDb::findDigest(const QString &year, const QString &uuid)
{
    Q_UNUSED(year); // the uuid is unique, the year is not needed for the lookup

    // the uuid might be a sub path like 2025/05/<uuid> as stored in the dateMap
    const QString pureUuid = uuid.section('/', -1);

    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT %1 FROM docindex WHERE uuid = :uuid").arg(DocColumns));
    q.bindValue(":uuid", pureUuid);
    if (execOrWarn(q) && q.next()) {
        DocTypes docTypes;
        return toDocDigest(q, docTypes);
    }
    qDebug() << "Digest is empty for" << uuid;
    return DocDigest();
}

QList<DocDigest> XmlIndexDb::allDigests()
{
    QList<DocDigest> re;
    if (!db().isOpen())
        return re;

    QSqlQuery q(db());
    q.setForwardOnly(true);
    // DocTypes reads all doctype files from disk on first access, so use one instance for all digests
    DocTypes docTypes;
    if (execOrWarn(q, QStringLiteral("SELECT %1 FROM docindex ORDER BY docDate DESC, lastModified DESC").arg(DocColumns))) {
        while (q.next()) {
            re.append(toDocDigest(q, docTypes));
        }
    }
    return re;
}

DocDigest XmlIndexDb::toDocDigest(const QSqlQuery &q, const DocTypes &docTypes)
{
    DocDigest dd;

    const QString t{q.value("docType").toString()};
    Q_ASSERT(!t.isEmpty());
    dd.setType(docTypes.get(t));
    dd.setClientId(q.value("clientUid").toString());
    dd.setClientAddress(q.value("clientAddress").toString());
    dd.setDate(QDate::fromString(q.value("docDate").toString(), Qt::ISODate));
    dd.setIdent(q.value("ident").toString());
    KraftDocState state;
    state.setStateFromString(q.value("state").toString());
    dd.setState(state);
    dd.setUuid(q.value("uuid").toString());
    dd.setProjectLabel(q.value("prjtLabel").toString());
    dd.setLastModified(QDateTime::fromString(q.value("lastModified").toString(), Qt::ISODate));
    dd.setWhiteboard(q.value("whiteboard").toString());

    return dd;
}

// Kept for interface compatibility with XmlDocIndex
DocDigest XmlIndexDb::toDocDigest(QJsonObject obj)
{
    DocDigest dd;

    if (obj.isEmpty()) {
        qDebug() << "Digest is empty";
    } else {
        const QString t{obj["docType"].toString()};
        Q_ASSERT(!t.isEmpty());
        dd.setType(t);
        if (obj.contains("clientUid")) {
            dd.setClientId(obj["clientUid"].toString());
        }
        dd.setClientAddress(obj["clientAddress"].toString());
        dd.setDate(QDate::fromString(obj["date"].toString(), Qt::ISODate));
        dd.setIdent(obj["ident"].toString());
        KraftDocState state;
        state.setStateFromString(obj["state"].toString());
        dd.setState(state);
        dd.setUuid(obj["uuid"].toString());
        dd.setProjectLabel(obj["prjtLabel"].toString());
        dd.setLastModified(QDateTime::fromString(obj["lastModified"].toString(), Qt::ISODate));
        dd.setWhiteboard(obj["whiteboard"].toString());
    }
    return dd;
}

QString XmlIndexDb::subPathForDoc(KraftDoc *doc)
{
    const QDate d = doc->date();
    return QString("%1/%2/%3").arg(d.year(), 4, 10, QLatin1Char('0')).arg(d.month(), 2, 10, QLatin1Char('0')).arg(doc->uuid());
}

// The modification time alone is not reliable to detect a changed file: Some file
// systems (SMB, FAT) have a resolution of 1-2 seconds, NFS caches attributes and sync
// clients set the mtime of the originating machine. The size is compared as well, which
// catches most changes with an unchanged mtime. As the index is only a cache, that is
// considered good enough, compared to reading all files on every refresh.
XmlIndexDb::FileStamp XmlIndexDb::fileStamp(const QFileInfo &fi)
{
    FileStamp stamp;
    if (fi.exists()) {
        stamp.mtime = fi.lastModified().toMSecsSinceEpoch();
        stamp.size = fi.size();
    }
    return stamp;
}

bool XmlIndexDb::writeEntry(KraftDoc *doc, const QString &subPath, const FileStamp &stamp)
{
    if (doc == nullptr) {
        return false;
    }

    QSqlQuery q(db());
    q.prepare(QStringLiteral("INSERT OR REPLACE INTO docindex (%1) VALUES "
                             "(:uuid, :ident, :docType, :docDate, :subPath, :lastModified, :clientUid, :clientAddress, :prjtLabel, :state, :whiteboard, :fileMtime, :fileSize)")
                  .arg(DocColumns + QStringLiteral(", fileMtime, fileSize")));

    q.bindValue(":uuid", doc->uuid());
    q.bindValue(":ident", doc->ident());
    q.bindValue(":docType", doc->docTypeStr());
    q.bindValue(":docDate", doc->dateStrISO());
    q.bindValue(":subPath", subPath);
    q.bindValue(":lastModified", doc->lastModified());
    q.bindValue(":clientUid", doc->addressUid());
    q.bindValue(":clientAddress", doc->address());
    q.bindValue(":prjtLabel", doc->projectLabel());
    q.bindValue(":state", doc->state().stateString());
    q.bindValue(":whiteboard", doc->whiteboard());
    q.bindValue(":fileMtime", stamp.mtime);
    q.bindValue(":fileSize", stamp.size);

    return execOrWarn(q);
}

// Add a new document to the index database.
// The stored path is relative to the xml base dir, without extension because the pdf
// path lookup uses the same index
void XmlIndexDb::addEntry(KraftDoc *doc)
{
    if (!doc)
        return;
    Q_ASSERT(!doc->uuid().isEmpty());

    const QString entry = subPathForDoc(doc);
    const FileStamp stamp = fileStamp(fullPathWithExtension(entry, ".xml"));
    if (writeEntry(doc, entry, stamp) && doc->date().isValid()) {
        _dateMap.insert(doc->date(), entry);
    }
}

void XmlIndexDb::updateEntry(KraftDoc *doc)
{
    if (!doc)
        return;

    // The sub path follows the date, the saver moves the file to the new month folder
    const QString entry = subPathForDoc(doc);
    QString oldEntry;
    QDate oldDate;
    QSqlQuery q(db());
    q.prepare(QStringLiteral("SELECT subPath, docDate FROM docindex WHERE uuid = :uuid"));
    q.bindValue(":uuid", doc->uuid());
    if (execOrWarn(q) && q.next()) {
        oldEntry = q.value(0).toString();
        oldDate = QDate::fromString(q.value(1).toString(), Qt::ISODate);
    }

    const FileStamp stamp = fileStamp(fullPathWithExtension(entry, ".xml"));
    if (writeEntry(doc, entry, stamp)) {
        // the date might have changed. Only look at the entries of the old date
        // instead of iterating the whole map, which is slow for bulk updates.
        if (!oldEntry.isEmpty() && oldDate.isValid()) {
            auto it = _dateMap.find(oldDate);
            while (it != _dateMap.end() && it.key() == oldDate) {
                if (it.value() == oldEntry) {
                    _dateMap.erase(it);
                    break;
                }
                ++it;
            }
        }
        if (doc->date().isValid()) {
            _dateMap.insert(doc->date(), entry);
        }
    }
}

// Scans all xml documents and syncs the index database with them:
// Files that are new or have a different modification time or size than recorded in
// the index are (re-)read, entries without file are removed. On an empty
// index, that builds the whole index.
// Returns the number of changed index entries.
int XmlIndexDb::updateIndexFromXml()
{
    QElapsedTimer et;
    et.start();
    const QString dir{DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::XmlDocs)};

    QFileInfo fi(dir);
    if (!(fi.exists() && fi.isDir())) {
        qDebug() << "Base path is not valid:" << dir;
        return 0;
    }

    QSqlDatabase database = db();

    // what the index knows: uuid -> (subPath, file stamp)
    QHash<QString, QPair<QString, FileStamp>> known;
    {
        QSqlQuery q(database);
        q.setForwardOnly(true);
        if (execOrWarn(q, QStringLiteral("SELECT uuid, subPath, fileMtime, fileSize FROM docindex"))) {
            while (q.next()) {
                FileStamp stamp;
                stamp.mtime = q.value(2).toLongLong();
                stamp.size = q.value(3).isNull() ? -1 : q.value(3).toLongLong();
                known.insert(q.value(0).toString(), {q.value(1).toString(), stamp});
            }
        }
    }

    database.transaction();

    // First collect all document files. The same uuid might exist in more than one
    // month folder, ie. if removing the old file after a date change failed or while
    // a sync client is not finished. Then the newest file is used, otherwise the
    // index would flip between the files on every scan.
    struct Candidate {
        QString subPath;
        QFileInfo fileInfo;
        FileStamp stamp;
    };
    QHash<QString, Candidate> candidates;

    const QDir::Filters filter{QDir::Dirs | QDir::NoDotAndDotDot};
    const QFileInfoList years = QDir(dir).entryInfoList(filter, QDir::Name);

    for (const QFileInfo &yearFi : years) {
        const QFileInfoList monthEntries = QDir(yearFi.absoluteFilePath()).entryInfoList(filter, QDir::Name);

        for (const QFileInfo &mFi : monthEntries) {
            const QFileInfoList docEntries = QDir(mFi.absoluteFilePath()).entryInfoList({"*.xml"}, QDir::Files, QDir::NoSort);

            for (const QFileInfo &docFi : docEntries) {
                // Document files are named <uuid>.xml. Skip everything else, for example
                // conflict copies created by sync clients.
                const QString uuid = docFi.completeBaseName();
                if (QUuid::fromString(uuid).toString(QUuid::WithoutBraces) != uuid.toLower()) {
                    qWarning() << "Ignoring file in document tree:" << docFi.absoluteFilePath();
                    continue;
                }
                Candidate c{QString("%1/%2/%3").arg(yearFi.fileName(), mFi.fileName(), uuid), docFi, fileStamp(docFi)};

                auto it = candidates.find(uuid);
                if (it == candidates.end()) {
                    candidates.insert(uuid, c);
                    continue;
                }
                qWarning() << "Document" << uuid << "exists more than once:" << it->subPath << c.subPath;
                const auto knownIt = known.constFind(uuid);
                const bool cIsKnown = knownIt != known.constEnd() && knownIt->first == c.subPath;
                if (c.stamp.mtime > it->stamp.mtime || (c.stamp.mtime == it->stamp.mtime && cIsKnown)) {
                    *it = c;
                }
            }
        }
    }

    int cntUpdated{0};
    int cntRemoved{0};
    QSet<QString> seen;

    for (auto cit = candidates.constBegin(); cit != candidates.constEnd(); ++cit) {
        const QString &uuid = cit.key();
        const Candidate &c = cit.value();
        seen.insert(uuid);

        const auto it = known.constFind(uuid);
        if (it != known.constEnd() && it->first == c.subPath && it->second == c.stamp) {
            continue; // unchanged
        }

        KraftDoc doc;
        if (DocumentMan::self()->loadMetaFromFilename(c.fileInfo.absoluteFilePath(), &doc)) {
            if (doc.uuid() != uuid) {
                qWarning() << "Document uuid" << doc.uuid() << "does not match the file name" << c.fileInfo.absoluteFilePath();
                seen.remove(uuid);
                continue;
            }
            // use the real location of the file as sub path
            if (writeEntry(&doc, c.subPath, c.stamp)) {
                cntUpdated++;
            }
        } else {
            qDebug() << "Unable to load meta data from file for" << c.fileInfo.absoluteFilePath();
        }
    }

    // remove the entries of files that disappeared
    QSqlQuery del(database);
    del.prepare(QStringLiteral("DELETE FROM docindex WHERE uuid = :uuid"));
    for (auto it = known.constBegin(); it != known.constEnd(); ++it) {
        if (!seen.contains(it.key())) {
            del.bindValue(":uuid", it.key());
            if (execOrWarn(del)) {
                cntRemoved++;
            }
        }
    }

    database.commit();
    qDebug() << "Index update: Read" << cntUpdated << "xml files, removed" << cntRemoved << "entries, total" << seen.size() << ", duration" << et.elapsed()<< "msec";
    return cntUpdated + cntRemoved;
}
