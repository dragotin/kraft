/***************************************************************************
             DocumentSaverXML  - Save Documents as XML
                             -------------------
    begin                : Jan. 2021
    copyright            : (C) 2021 by Klaas Freitag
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

// include files for Qt
#include <QCryptographicHash>
#include <QDebug>
#include <QSqlQuery>
#include <QDir>
#include <QDomDocument>
#include <QFileDevice>
#include <QSaveFile>
#include <qelapsedtimer.h>

#include <KLocalizedString>

#include "models/docbasemodel.h"

#include "documentsaverxml.h"
#include "xmlfilelock.h"
#include "docposition.h"
#include "docdigest.h"
#include "kraftdoc.h"
#include "unitmanager.h"
#include "defaultprovider.h"
#include "kraftattrib.h"
#include "xmlindexdb.h"
#include "stringutil.h"

#include <algorithm>

using namespace KraftXml;

const QString DocumentSaverXML::TaxReducedStr = QStringLiteral("Reduced");
const QString DocumentSaverXML::TaxFullStr = QStringLiteral("Full");
const QString DocumentSaverXML::TaxNoneStr = QStringLiteral("None");

namespace {

// The time of day that is assumed for a time of supply that comes without one,
// ie. from a document that was written before the time of day was stored.
const QTime StartOfDay{0, 0, 0};
const QTime EndOfDay{23, 59, 59};

QByteArray contentHash(const QByteArray &content)
{
    return QCryptographicHash::hash(content, QCryptographicHash::Sha1);
}

// true if the file is not the version the document was loaded from anymore, or is gone.
// Must be called while holding the lock of the document.
bool changedOnDisk(KraftDoc *doc, const QString &fileName)
{
    if (doc->fileHash().isEmpty()) {
        return false; // not stored yet
    }
    QFile file(fileName);
    return !file.open(QIODevice::ReadOnly) || contentHash(file.readAll()) != doc->fileHash();
}

// The newest file of the document on disk. The index of this user does not know yet if another user moved
// the document, and the old file might still exist. Picks the same file as XmlIndexDb::updateIndexFromXml().
// Must be called while holding the lock of the document.
QFileInfo currentXmlFile(const QString &uuid, const QFileInfo &indexed)
{
    QFileInfo newest{indexed};
    const QDir::Filters filter{QDir::Dirs | QDir::NoDotAndDotDot};
    const QFileInfoList years = QDir(DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::XmlDocs)).entryInfoList(filter);
    for (const QFileInfo &year : years) {
        const QFileInfoList months = QDir(year.filePath()).entryInfoList(filter);
        for (const QFileInfo &month : months) {
            const QFileInfo fi(QDir(month.filePath()).filePath(uuid + ".xml"));
            if (fi.exists() && (!newest.exists() || fi.lastModified() > newest.lastModified())) {
                newest = fi;
            }
        }
    }
    return newest;
}

int xmlAppendItemsToGroup( QDomDocument& xmldoc, QDomElement itemGroupElem, KraftDoc *doc)
{
/*
    <type>Normal</type>
     <text>second item </text>
     <amount>4.40</amount>
     <unit>cbm</unit>
     <taxType>reduced</taxType>
     <unitprice>33.33</unitprice>
     <itemprice>146.65</itemprice>
     <tag>Pflanzen</tag>
     <tag>Work</tag>
*/
    int cnt {0};

    const auto positions = doc->positions();
    for (DocPosition *item : positions) {
        if (item->toDelete())
            continue;
        QDomElement itemType = xmldoc.createElement("item");

        itemType.appendChild(textElement(xmldoc, "type", item->typeStr()));
        itemType.appendChild(textElement(xmldoc, "text", item->text()));

        itemType.appendChild(textElement(xmldoc, "amount", QString::number(item->amount(), 'f', 2)));
        itemType.appendChild(textElement(xmldoc, "unit", item->unit().einheitSingular()));

        QString ttStr;
        DocPosition::Tax tt = item->taxType();
        // The Full Taxtype is default.
        if (tt == DocPosition::Tax::Full)
            ttStr = DocumentSaverXML::TaxFullStr;
        else if (tt == DocPosition::Tax::Reduced)
            ttStr = DocumentSaverXML::TaxReducedStr;
        else if (tt == DocPosition::Tax::None)
            ttStr = DocumentSaverXML::TaxNoneStr;
        else
            ttStr = QStringLiteral("Invalid");

        itemType.appendChild(textElement(xmldoc, "taxtype", ttStr));

        itemType.appendChild(textElement(xmldoc, "unitprice", QString::number(item->unitPrice().toDouble(), 'f', 2)));
        itemType.appendChild(textElement(xmldoc, "itemprice", QString::number(item->overallPrice().toDouble(), 'f', 2)));

        const QMap<QString, KraftAttrib> attribs = item->attributes();
        for(const auto &k : attribs) {
            QDomElement attribElem = xmldoc.createElement("attrib");
            itemType.appendChild(attribElem);
            attribElem.appendChild(textElement(xmldoc, "name", k.name()));
            attribElem.appendChild(textElement(xmldoc, "value", k.value().toString()));
            attribElem.appendChild(textElement(xmldoc, "type", k.typeString()));
        }

        const QStringList& tags = item->allTags();
        for(const QString& tag : tags) {
            itemType.appendChild(textElement(xmldoc, "tag", tag));
        }
        itemGroupElem.appendChild(itemType);
        cnt++;
    }
    return cnt;
}

QDomDocument xmlDocument(KraftDoc *doc)
{
    QDomDocument xmldoc( "kraftdocument" );
    QDomProcessingInstruction instr = xmldoc.createProcessingInstruction("xml", "version=\"1.0\" encoding=\"utf-8\"");
    xmldoc.appendChild(instr);

    QDomElement root = xmldoc.createElement( "kraftdocument" );
    root.setAttribute("schemaVersion", "1");
    xmldoc.appendChild( root );

    QDomElement meta = xmldoc.createElement( "meta" );
    root.appendChild(meta);
    meta.appendChild(textElement(xmldoc, "docType", doc->docTypeStr()));
    meta.appendChild(textElement(xmldoc, "docDesc", doc->whiteboard()));
    meta.appendChild(textElement(xmldoc, "currency", DefaultProvider::self()->locale()->currencySymbol(QLocale::CurrencyIsoCode)));
    meta.appendChild(textElement(xmldoc, "country", DefaultProvider::self()->locale()->territoryToString(DefaultProvider::self()->locale()->territory())));
    meta.appendChild(textElement(xmldoc, "locale", DefaultProvider::self()->locale()->languageToString(DefaultProvider::self()->locale()->language())));
    meta.appendChild(textElement(xmldoc, "ident", doc->ident() ) );
    if (doc->uuid().isEmpty())
        doc->createUuid();
    meta.appendChild(textElement(xmldoc, "uuid", doc->uuid()));
    const QDate d = doc->date();
    meta.appendChild(textElement(xmldoc, "date", d.toString(Qt::ISODate)));
    meta.appendChild(textElement(xmldoc, "state", doc->state().stateString()));

    // -------- taxes
    QDomElement taxReduced = xmldoc.createElement("tax");
    meta.appendChild(taxReduced);
    taxReduced.appendChild(textElement(xmldoc, "type", DocumentSaverXML::TaxReducedStr));
    double t = UnitManager::self()->reducedTax(doc->date());
    taxReduced.appendChild(textElement(xmldoc, "percent", QString::number(t, 'f', 2)));

    QDomElement taxFull = xmldoc.createElement("tax");
    meta.appendChild(taxFull);
    taxFull.appendChild(textElement(xmldoc, "type", DocumentSaverXML::TaxFullStr));
    t = UnitManager::self()->tax(doc->date());
    taxFull.appendChild(textElement(xmldoc, "percent", QString::number(t, 'f', 2)));


    // -------- owner etc.
    QString owner = QString::fromLocal8Bit(qgetenv("USER"));
    if (owner.isEmpty())
        owner = QString::fromLocal8Bit(qgetenv("USERNAME"));
    if (!owner.isEmpty()) {
        meta.appendChild(textElement(xmldoc, "owner", owner));
    }

    QDateTime dt = doc->lastModified();
    if (!dt.isValid())
        dt = QDateTime::currentDateTime();
    meta.appendChild(textElement(xmldoc, "lastModified", dt.toString(Qt::ISODate)));

    // -------- predecessor
    const QString pred = doc->predecessor();
    if (!pred.isEmpty()) {
        meta.appendChild(textElement(xmldoc, "predecessor", pred));
    }

    // -------- doc attributes and tags future extensions
    const QMap<QString,KraftAttrib> attrs = doc->attributes();
    for (const auto &attr : attrs) {
        meta.appendChild(attr.toXml(xmldoc));
    }

    const auto allTags = doc->allTags();
    for (const QString& tag : allTags) {
        meta.appendChild(textElement(xmldoc, "tag", tag));
    }

    // **** Next toplevel: client
    QDomElement cust = xmldoc.createElement( "client" );
    root.appendChild( cust );
    cust.appendChild( textElement( xmldoc, "address", doc->address() ) );
    cust.appendChild( textElement( xmldoc, "clientId", doc->addressUid() ) );

    // **** Next toplevel: header
    QDomElement headerElem = xmldoc.createElement( "header" );
    root.appendChild( headerElem );

    const QString prjLabel = doc->projectLabel();
    if (!prjLabel.isEmpty()) {
        QDomElement projectElem = xmldoc.createElement( "project" );
        headerElem.appendChild( projectElem );
        projectElem.appendChild( textElement(xmldoc, "name", prjLabel));
    }

    // -------- time of supply, stored with the time of day
    const QDateTime tosStart = doc->timeOfSupplyStart();
    if (tosStart.isValid()) {
        QDateTime tosEnd = doc->timeOfSupplyEnd();
        QDomElement tos = xmldoc.createElement("timeOfSupply");
        headerElem.appendChild(tos);
        tos.appendChild(textElement(xmldoc, "start", tosStart.toString(Qt::ISODate)));
        if (!tosEnd.isValid())
            tosEnd = QDateTime(tosStart.date(), EndOfDay);
        tos.appendChild(textElement(xmldoc, "end", tosEnd.toString(Qt::ISODate)));
    }

    headerElem.appendChild( textElement( xmldoc, "salut", doc->salut()));
    headerElem.appendChild( textElement( xmldoc, "preText", doc->preTextRaw())); // with macros, expanded on output
    // FIXME: add Header attributes

    // **** Next toplevel: itemGroup, for now only one
    QDomElement itemGroupElem = xmldoc.createElement( "itemGroup" );
    root.appendChild( itemGroupElem );
    itemGroupElem.appendChild( textElement(xmldoc, "name", QStringLiteral("General")));
    itemGroupElem.appendChild( textElement(xmldoc, "collapsed", QStringLiteral("false")));

    auto cnt = xmlAppendItemsToGroup(xmldoc, itemGroupElem, doc);
    qDebug() << "Amount of items went to XML" << cnt;

    // **** Next toplevel: footer
    QDomElement itemGroupFooter = xmldoc.createElement("footer");
    root.appendChild(itemGroupFooter);
    itemGroupFooter.appendChild( textElement( xmldoc, "postText", doc->postTextRaw()));
    itemGroupFooter.appendChild( textElement( xmldoc, "goodbye", doc->goodbye()));
    if (doc->dueDate().isValid())
        itemGroupFooter.appendChild(textElement(xmldoc, "dueDate", doc->dueDateStrISO()));
    if (!doc->buyerRef().isEmpty())
        itemGroupFooter.appendChild(textElement(xmldoc, "buyerReference", doc->buyerRef()));

    // **** Next toplevel: totals
    QDomElement itemGroupTotals = xmldoc.createElement("totals");
    root.appendChild(itemGroupTotals);
    itemGroupTotals.appendChild( textElement(xmldoc, "netto", QString::number(doc->nettoSum().toDouble(), 'f', 2)));

    QDomElement taxSumReduced = xmldoc.createElement("taxsum");
    itemGroupTotals.appendChild(taxSumReduced);
    taxSumReduced.appendChild(textElement(xmldoc, "type", DocumentSaverXML::TaxReducedStr));
    t = doc->reducedTaxSum().toDouble();
    taxSumReduced.appendChild(textElement(xmldoc, "total", QString::number(t, 'f', 2)));

    QDomElement taxSumFull = xmldoc.createElement("taxsum");
    itemGroupTotals.appendChild(taxSumFull);
    taxSumFull.appendChild(textElement(xmldoc, "type", DocumentSaverXML::TaxFullStr));
    t = doc->fullTaxSum().toDouble();
    taxSumFull.appendChild(textElement(xmldoc, "total", QString::number(t, 'f', 2)));

    itemGroupTotals.appendChild( textElement(xmldoc, "brutto", QString::number(doc->bruttoSum().toDouble(), 'f', 2)));

    return xmldoc;
}

bool loadMetaBlock(const QDomDocument& domDoc, KraftDoc *doc)
{
    bool res {true};

    QDomElement kraftdocElem = domDoc.firstChildElement("kraftdocument");
    QDomElement metaElem = kraftdocElem.firstChildElement("meta");

    Q_ASSERT(!metaElem.isNull());

    QString t = childElemText(metaElem, "docType");
    doc->setDocType(t);

    t = childElemText(metaElem, "docDesc");
    doc->setWhiteboard(t);

    // Currently the locale of the docs is hardcoded to the locale Kraft is
    // running under. It can not be set into the document.
    t = childElemText(metaElem, "currency");
    t = childElemText(metaElem, "country");
    t = childElemText(metaElem, "locale");

    t = childElemText(metaElem, "ident");
    doc->setIdent(t);

    t = childElemText(metaElem, "uuid");
    doc->setUuid(t);

    QDate d = childElemDate(metaElem, "date");
    doc->setDate(d);

    t = childElemText(metaElem, "state");
    doc->state().setStateFromString(t);

    // Tax: Unused so far, as tax is taken from documentman,  which loads it according to the date of the doc.
    QDomElement taxElem = metaElem.firstChildElement("tax");
    double redTax{0}, fullTax{0};
    while (!taxElem.isNull()) {
        t = childElemText(taxElem, "type");
        double d = childElemDouble(taxElem, "percent");
        if (t == DocumentSaverXML::TaxFullStr)
            fullTax = d;
        else if(t == DocumentSaverXML::TaxReducedStr)
            redTax = d;
        taxElem = taxElem.nextSiblingElement("tax");
    }

    if (fullTax > 0) { // reduced tax might be fine to be zero
        doc->setTaxValues(fullTax, redTax);
    }

    // owner
    t = childElemText(metaElem, "owner");
    doc->setOwner(t);

    // last modified
    t = childElemText(metaElem, "lastModified");
    QDateTime dt = QDateTime::fromString(t, Qt::ISODate);
    doc->setLastModified(dt);

    t = childElemText(metaElem, "predecessor");
    doc->setPredecessor(t);

    QDomElement attrElem = metaElem.firstChildElement("attrib");
    while (!attrElem.isNull()) {
        doc->setAttribute(KraftAttrib(attrElem));
        attrElem = attrElem.nextSiblingElement("attrib");
    }

    // Tags for future fun
    QDomElement tagElem = metaElem.firstChildElement("tag");
    while (!tagElem.isNull()) {
        t = tagElem.text();
        doc->addTag(t);
        tagElem = tagElem.nextSiblingElement("tag");
    }

    return res;
}

bool loadClientBlock(const QDomDocument& domDoc, KraftDoc *doc)
{
    bool res {true};

    QDomElement kraftdocElem = domDoc.firstChildElement("kraftdocument");
    QDomElement clientElem = kraftdocElem.firstChildElement("client");

    Q_ASSERT(!clientElem.isNull());

    const QString t = childElemText(clientElem, "address");
    doc->setAddress(t);
    const QString id = childElemText(clientElem, "clientId");
    doc->setAddressUid(id);

    return res;
}

bool loadHeaderBlock(const QDomDocument& domDoc, KraftDoc *doc)
{
    bool res {true};

    QDomElement kraftdocElem = domDoc.firstChildElement("kraftdocument");
    QDomElement headerElem = kraftdocElem.firstChildElement("header");;

    QDomElement prjElem = headerElem.firstChildElement("project");
    QString t = childElemText(prjElem, "name");
    doc->setProjectLabel(t);
    // TODO: There can also be a project ID

    const QDomElement tosElem = headerElem.firstChildElement("timeOfSupply");
    if (!tosElem.isNull()) {
        // Older documents only store the date, the time of day is added then.
        const QDateTime start = childElemDateTime(tosElem, "start", StartOfDay);
        const QDateTime end = childElemDateTime(tosElem, "end", EndOfDay);
        doc->setTimeOfSupply(start, end);
    }

    t = childElemText(headerElem, "salut");
    doc->setSalut(t);

    t = childElemText(headerElem, "preText");
    doc->setPreTextRaw(t);

    QDomElement customElem = headerElem.firstChildElement("attrib");
    while (!customElem.isNull()) {
        t = childElemText(customElem, "name");
        t = childElemText(customElem, "value");
        t = childElemText(customElem, "type");
        customElem = customElem.nextSiblingElement("attrib");
    }

    return res;
}

bool loadItems(const QDomDocument& domDoc, KraftDoc *doc)
{
    bool res {true};

    QDomElement kraftdocElem = domDoc.firstChildElement("kraftdocument");

    // TODO: There should be more than one item Groups
    QDomElement groupElem = kraftdocElem.firstChildElement("itemGroup");
    // TODO: itemGroup name and attribs.
    int itemCnt = 0;
    while( !groupElem.isNull()) {
        QDomElement itemElem = groupElem.firstChildElement("item");
        while (!itemElem.isNull()) {
            QString t = childElemText(itemElem, "type");
            DocPosition::Type itemType = DocPosition::typeStrToType(t);

            DocPosition *item = doc->createPosition(itemType);
            item->setPositionNumber(++itemCnt);
            t = childElemText(itemElem, "text");
            item->setText(t);

            t = childElemText(itemElem, "amount");
            double a = t.toDouble();
            item->setAmount(a);
            t = childElemText(itemElem, "unit");
            item->setUnit(UnitManager::self()->getUnit(t));

            t = childElemText(itemElem, "taxtype");
            item->setTaxType(t);

            t = childElemText(itemElem, "unitprice");
            item->setUnitPrice(Geld(t.toDouble()));
            t = childElemText(itemElem, "itemprice");

            Geld g(item->overallPrice());
            // qDebug() << "Geld" << g.toLocaleString() << t.toDouble();
            if (itemType == DocPosition::Type::Position)
                Q_ASSERT(!(g != Geld(t.toDouble())));

            QDomElement attrElem = itemElem.firstChildElement("attrib");
            while (!attrElem.isNull()) {
                const KraftAttrib attr(attrElem);
                item->setAttribute(attr);
                attrElem = attrElem.nextSiblingElement("attrib");
            }

            QDomElement tagElem = itemElem.firstChildElement("tag");
            QStringList tags;
            while (!tagElem.isNull()) {
                tags.append(tagElem.text());
                tagElem = tagElem.nextSiblingElement("tag");
            }
            if (tags.size() > 0) {
                item->wipeAndSetTags(tags);
            }

            // Go to next item
            itemElem = itemElem.nextSiblingElement("item");
        }
        groupElem = groupElem.nextSiblingElement("itemGroup");
    }

    return res;
}

bool loadFooter(const QDomDocument& domDoc, KraftDoc *doc)
{
    bool res {true};

    QDomElement kraftdocElem = domDoc.firstChildElement("kraftdocument");
    QDomElement footerElem = kraftdocElem.firstChildElement("footer");

    QString t = childElemText(footerElem, "postText");
    doc->setPostTextRaw(t);
    t = childElemText(footerElem, "goodbye");
    doc->setGoodbye(t);
    // Invalid, ie. unset, if the element is missing.
    doc->setDueDate(QDate::fromString(childElemText(footerElem, "dueDate"), Qt::ISODate));
    doc->setBuyerRef(childElemText(footerElem, "buyerReference"));

    return res;
}

bool loadTotals(const QDomDocument& domDoc, XML::Totals& totals)
{
    bool res {true};

    QDomElement kraftdocElem = domDoc.firstChildElement("kraftdocument");
    QDomElement totalsElem = kraftdocElem.firstChildElement("totals");

    QString t = childElemText(totalsElem, "netto");
    totals._netto = Geld(t.toDouble());
    t = childElemText(totalsElem, "brutto");
    totals._brutto = Geld(t.toDouble());

    QDomElement taxSumElem = totalsElem.firstChildElement("taxSum");
    for( int i = 0; i < 2; i++) {
        t = childElemText(taxSumElem, "type");
        QString sum = childElemText(taxSumElem, "value");
        Geld g(sum.toDouble());
        if (t == DocumentSaverXML::TaxReducedStr) {
            totals._redTax = g;
        }
        if (t == DocumentSaverXML::TaxFullStr) {
            totals._fullTax = g;
        }
        taxSumElem = taxSumElem.nextSiblingElement("taxSum");
    }
    return res;
}

} // namespace end

void DocumentSaverXML::setArchiveMode(bool am)
{
    _archiveMode = am;
}

QString DocumentSaverXML::xmlDocFileName(KraftDoc *doc)
{
    const QDate d = doc->date();

    QString path{DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::XmlDocs)};

    path.append(QString("/%1/%2/").arg(d.year(), 4, 10, QLatin1Char('0')).arg(d.month(), 2, 10, QLatin1Char('0')));
    QDir dir(path);
    if (!dir.exists()) {
        dir.mkpath(path);
    }

    const QString file = QString("%1.xml").arg(doc->uuid());

    return dir.filePath(file);
}

QString DocumentSaverXML::xmlDocFileNameFromIdent(const QString& id)
{
    XmlIndexDb indx;

    const QFileInfo p = indx.xmlPathByIdent(id);

    return  p.filePath();
}

DocumentSaverXML::DocumentSaverXML()
    : DocumentSaverBase(),
      _archiveMode(false)
{

}

bool DocumentSaverXML::verifyXmlFile(const QUrl& schemaFile, const QString& xmlFile)
{
    Q_UNUSED(schemaFile)
    Q_UNUSED(xmlFile)

    // FIXME implement a verification
    return true;
}

QString DocumentSaverXML::lastSavedFileName() const
{
    return _lastSaveFile;
}

XML::Totals DocumentSaverXML::getLastTotals() const
{
    return _totals;
}

bool DocumentSaverXML::saveDocument(KraftDoc *doc)
{
    bool result = false;
    _lastError.clear();
    if( ! doc ) return result;

    QDateTime saveLastModified = doc->lastModified();
    if (!_archiveMode) {
        doc->setLastModified(QDateTime::currentDateTime());
    }

    // remember what is changed below, to restore it if saving fails
    const KraftDocState::State saveState = doc->state().state();
    const QString saveIdent = doc->ident();

    bool newState{false};
    if (doc->state().isNew()) {
        qDebug() << "Saving a new document!";
        newState = true; //
        // set document state to draft now for creating the save doc
        doc->state().setState(KraftDocState::State::Draft);
    } else if (!_archiveMode && doc->state().is(KraftDocState::State::Converted)) {
        // set a converted doc that was changed to Draft
        doc->state().setState(KraftDocState::State::Draft);
        // delete the current ident
        doc->setIdent(QString());
    }
    doc->createUuid(); // create a UUID just in case...

    QDomDocument xmldoc = xmlDocument(doc);
    const QByteArray xml = xmldoc.toString().toUtf8();
    const QString xmlFile = xmlDocFileName(doc);

    XmlIndexDb indx;
    QFileInfo oldXml, oldPdf;

    qDebug () << "Storing XML to " << xmlFile;

    // The v2 dir might be shared with other users, lock the file while writing.
    // The lock is held until the index is updated, so that the index gets the
    // file stamp of this version and not of a version written by somebody else.
    // The lock is named after the uuid only, because the path changes with the document date.
    bool re{false};
    XmlFileLock lock(QDir(DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::XmlDocs)).filePath(doc->uuid() + ".xml"));
    if (lock.lock()) {
        // remember the indexed files, the date might have moved the doc to another month folder
        oldXml = indx.xmlPathByUuid(doc->uuid());
        if (!doc->fileHash().isEmpty()) {
            oldXml = currentXmlFile(doc->uuid(), oldXml);
        }
        oldPdf = indx.pdfPathByUuid(doc->uuid());

        QSaveFile file( xmlFile );
        if (changedOnDisk(doc, oldXml.filePath().isEmpty() ? xmlFile : oldXml.filePath())) {
            qWarning() << "Document was changed by somebody else since it was loaded:" << doc->uuid();
            _lastError = i18n("The document was changed or removed by another user since you opened it.");
        } else if (file.open( QIODevice::WriteOnly | QIODevice::Text) ) {
            re = file.write(xml) == xml.size();

            if (re) {
                re = file.commit();
            }
        }
        if (!re && _lastError.isEmpty()) {
            _lastError = i18n("The file %1 could not be written: %2", xmlFile, file.errorString());
        }
    } else if (lock.lastResult() == XmlFileLock::Result::LockedByOther) {
        qWarning() << "Document file is locked by" << lock.holder();
        _lastError = i18n("The document is currently being saved by another user. Please try again.");
    } else {
        _lastError = i18n("The document could not be locked for saving: %1", lock.errorString());
    }
    if (!re) {
        qWarning() << "Saving failed:" << _lastError;
        doc->setLastModified(saveLastModified);
        doc->state().setState(saveState);
        doc->setIdent(saveIdent);
        return false;
    }

    _lastSaveFile = xmlFile;
    doc->setFileHash(contentHash(xml));

    // index the state that was written to the file, before the caller gets New back
    indx.updateEntry(doc);
    // the new file is written and indexed, now drop the old files. The pdf shows the old date and gets regenerated.
    if (!oldXml.filePath().isEmpty() && oldXml.absoluteFilePath() != QFileInfo(xmlFile).absoluteFilePath()) {
        for (const QString &fileName : {oldXml.absoluteFilePath(), oldPdf.absoluteFilePath()}) {
            QFile oldFile(fileName);
            if (oldFile.exists() && !oldFile.remove()) {
                qWarning() << "Could not remove the old file" << fileName << oldFile.errorString();
            }
        }
    }
    if (newState) {
        // the state is set to Draft for saving
        doc->state().setState(KraftDocState::State::New);
    }

    lock.unlock();
    // qDebug () << "Saved document no " << doc->docID().toString() << endl;

    // Verify the xml file against the XML schema
    const QUrl schemaFile = QUrl::fromLocalFile(DefaultProvider::self()->locateFile("xml/kraftdoc.xsd"));
    result = verifyXmlFile(schemaFile, xmlFile);

    return result;
}

bool DocumentSaverXML::loadByUuid(const QString& uuid, KraftDoc *doc)
{
    if (uuid.isEmpty()) {
        qDebug() << "LoadByUuid: UUID to load is empty!";
        return false;
    }

    XmlIndexDb indx;
    const QFileInfo xmlFile = indx.xmlPathByUuid(uuid);

    return loadFromFile(xmlFile, doc);
}

bool DocumentSaverXML::loadByIdent(const QString& id, KraftDoc *doc)
{
    if (id.isEmpty()) {
        qDebug() << "Document Id to load is empty!";
        return false;
    }

    const QFileInfo xmlFile{xmlDocFileNameFromIdent(id)};

    return loadFromFile(xmlFile, doc);
}

bool DocumentSaverXML::loadFromFile(const QFileInfo& xmlFile, KraftDoc *doc, bool onlyMeta)
{
    if (!xmlFile.exists()) {
        qDebug() << "File to load does not exist" << xmlFile.filePath();
        return false;
    }

    if (!xmlFile.isReadable()) {
        qDebug() << "File to load not readable" << xmlFile.filePath();
        return false;
    }

    QFile file(xmlFile.filePath());
    if (!file.open(QIODevice::ReadOnly)) {
        qDebug() << "Unable to open xml document file";
        return false;
    }

    QDomDocument _domDoc;

    const QByteArray arr = file.readAll();
    // Documents converted from the database by older versions can contain control characters,
    // which are invalid in XML. Dropping these bytes is safe, they never are part of an UTF-8 sequence.
    QByteArray content{arr};
    content.erase(std::remove_if(content.begin(), content.end(),
                                 [](char c) {
                                     const uchar u = static_cast<uchar>(c);
                                     return u < 0x20 && c != '\t' && c != '\n' && c != '\r';
                                 }),
                  content.end());
    QDomDocument::ParseResult pe = _domDoc.setContent(content);
    if (!pe) {
        qWarning() << "Unable to set file content as xml:" << xmlFile.filePath() << pe.errorMessage << "in line" << pe.errorLine;
        file.close();
        return false;
    }
    file.close();

    bool ok;

    ok = loadMetaBlock(_domDoc, doc);
    if (ok) {
        ok = loadClientBlock(_domDoc, doc);
    }

    if (!onlyMeta) {
        if (ok) {
            ok = loadHeaderBlock(_domDoc, doc);
        }
        if (ok) {
            ok = loadItems(_domDoc, doc);
        }
        if (ok) {
            ok = loadFooter(_domDoc, doc);
        }
        if (ok) {
            ok = loadTotals(_domDoc, _totals);
        }
    }

    if (ok) {
        doc->setFileHash(contentHash(arr));
        qDebug() << "*** Kraft document" << xmlFile << "successfully loaded";
    }
    return ok;
}

int DocumentSaverXML::addDigestsToModel(DocBaseModel *model)
{
    int cnt{0};
    XmlIndexDb indx;

    QElapsedTimer ti;
    ti.start();

    // digests come sorted by date, newest first
    const QList<DocDigest> digests = indx.allDigests();

    qDebug() << "Created list of allDigests: " << ti.elapsed();
    for (const DocDigest &dd : digests) {
        // Do not load deleted documents
        if (dd.state().state() != KraftDocState::State::Deleted) {
            model->addData(dd);
            cnt++;
        }
    }
    qDebug() << "Added" << cnt << "digests to" << model->objectName() << "in" << ti.elapsed() << "msec";

    return cnt;
}

DocumentSaverXML::~DocumentSaverXML( )
{

}

/* END */

