/***************************************************************************
             exporterXRechnung  - Save Documents as XRechnung
                             -------------------
    begin                : Feb. 2022
    copyright            : (C) 2022 by Klaas Freitag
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
#include <QDebug>
#include <QDir>
#include <QTemporaryFile>
#include <QRegularExpression>

#include "exportxrechnung.h"
#include "documentman.h"
#include "docposition.h"
#include "kraftdoc.h"
#include "kraftdb.h"
#include "doctype.h"
#include "format.h"
#include "documenttemplate.h"
#include "myidentity.h"

#include <KLocalizedString>

using namespace Qt::StringLiterals;

ExporterXRechnung::ExporterXRechnung(QObject *parent)
    : QObject(parent),
      _validateWithSchema {false},
      _customer {nullptr}
{

}

QString ExporterXRechnung::templateFile() const
{
    Q_ASSERT(!_docTypeStr.isEmpty());
    DocTypes dts;
    DocType dt = dts.get(_docTypeStr);

    const QString re = dt.xRechnungTemplate();

    return re;
}

bool ExporterXRechnung::exportDocument(const QString& uuid)
{
    _uuid = uuid;
    _error.clear();
    KraftDoc *doc = DocumentMan::self()->openDocumentByUuid(uuid);
    if (doc == nullptr) {
        qDebug() << "Unable to open export doc" << uuid;
        // Reported like any other export error, through the finished signal.
        _error = i18n("The document could not be opened, its file might be missing.");
        Q_EMIT xRechnungTmpFile(QString());
        return false;
    }
    _docTypeStr = doc->docTypeStr();
    // A draft has no final number yet, its ident is only a placeholder.
    _docIdent = doc->isDraftState() || doc->ident().isEmpty() ? u"draft"_s : doc->ident();
    _buyerRef = doc->buyerRef();
    _dueDate = doc->dueDate();

    // The customer of the document, with the Kraft data Kraft has about it.
    delete _customer; // from a previous export
    _customer = new KraftContact(doc->addressUid(), this);
    delete doc;
    _customer->load();

    connect(_customer, &KraftContact::addresseeLoaded,
            this, &ExporterXRechnung::slotAddresseeFound);
    // Continues in slotAddresseeFound(), which is reached in any case.
    _customer->lookupAddressee();

    return true;
}

/* Check the seller data that the receiver of the invoice will reject it for if
 * missing. Without this, an incomplete configuration results in an XRechnung
 * that looks fine but gets refused by the validator of the recipient.
 */
QStringList ExporterXRechnung::missingSellerData(const KContacts::Addressee& myContact,
                                                 const QMap<QString, QString>& own) const
{
    QStringList re;

    if (myContact.organization().isEmpty() && myContact.realName().isEmpty())
        re << i18n("Company name (BT-27)");
    if (myContact.realName().isEmpty())
        re << i18n("Contact name (BT-41)");
    // BT-42 is required, the template falls back to the mobile if there is no work phone.
    if (myContact.phoneNumber(KContacts::PhoneNumber::Work).number().isEmpty() &&
        myContact.phoneNumber(KContacts::PhoneNumber::Cell).number().isEmpty())
        re << i18n("Contact phone number (BT-42)");
    // The email is both the contact address and the electronic address BT-34.
    if (myContact.preferredEmail().isEmpty())
        re << i18n("Contact email address (BT-43/BT-34)");
    // Either of the two is enough, both on a german invoice (§14 UStG) and for the
    // EN16931 rule BR-S-02.
    const QString vatId = own.value(QStringLiteral("VATID"));
    if (vatId.isEmpty() && own.value(QStringLiteral("TAXNUMBER")).isEmpty())
        re << i18n("VAT identifier or tax number (BT-31/BT-32)");

    // BR-CO-9: the VAT identifier has to start with the country code, ie. DE123456789.
    if (!vatId.isEmpty() &&
        !QRegularExpression(QStringLiteral("^[A-Z]{2}[A-Z0-9]+$")).match(vatId).hasMatch())
        re << i18n("VAT identifier with a leading country code, ie. DE123456789 (BT-31)");
    if (own.value(QStringLiteral("IBAN")).isEmpty())
        re << i18n("Bank account IBAN (BT-84)");

    KContacts::Address addr = myContact.address(KContacts::Address::Pref);
    if (addr.isEmpty())
        addr = myContact.address(KContacts::Address::Work);
    if (addr.isEmpty())
        addr = myContact.address(KContacts::Address::Home);
    if (addr.isEmpty())
        addr = myContact.address(KContacts::Address::Postal);

    if (addr.street().isEmpty())
        re << i18n("Street of the address (BT-35)");
    if (addr.locality().isEmpty())
        re << i18n("City of the address (BT-37)");
    if (addr.postalCode().isEmpty())
        re << i18n("Post code of the address (BT-38)");
    if (own.value(QStringLiteral("COUNTRYCODE")).isEmpty())
        re << i18n("Country of the address, as a country name Kraft knows (BT-40)");

    return re;
}

/* The customer side of the invoice. The electronic address BT-49 is mandatory for
 * an XRechnung and has no sensible default, so an export without it has to fail
 * rather than produce an invoice the recipient rejects.
 */
QStringList ExporterXRechnung::missingBuyerData(const KContacts::Addressee& customer) const
{
    QStringList re;

    if (customer.isEmpty()) {
        // No contact at all, ie. the document was written with a manually typed
        // address. Naming every single field would not help here.
        re << i18n("the whole customer address. The document has no contact from the "
                   "address book assigned");
        return re;
    }

    if (customer.realName().isEmpty() && customer.organization().isEmpty())
        re << i18n("Customer name (BT-44)");
    // BT-49, mandatory for an XRechnung.
    if (customer.preferredEmail().isEmpty())
        re << i18n("Customer email address, used as the electronic address (BT-49)");

    KContacts::Address addr = customer.address(KContacts::Address::Pref);
    if (addr.isEmpty())
        addr = customer.address(KContacts::Address::Work);
    if (addr.isEmpty())
        addr = customer.address(KContacts::Address::Home);
    if (addr.isEmpty())
        addr = customer.address(KContacts::Address::Postal);

    if (addr.street().isEmpty())
        re << i18n("Customer street (BT-50)");
    if (addr.locality().isEmpty())
        re << i18n("Customer city (BT-52)");
    if (addr.postalCode().isEmpty())
        re << i18n("Customer post code (BT-53)");
    if (_customer->countryCode().isEmpty())
        re << i18n("Customer country, as a country name Kraft knows (BT-55)");

    return re;
}

void ExporterXRechnung::slotAddresseeFound(const QString& uid, const KContacts::Addressee& contact)
{
    Q_UNUSED(uid)
    KraftContact *me = MyIdentity::ownContact();
    if (!me) {
        _error = i18n("Own identity could not be found.");
        Q_EMIT xRechnungTmpFile(QString());
        return;
    }
    const KContacts::Addressee myContact = me->addressee();
    // now the three pillars archDoc, me and _customer are defined.

    // The raw values, so the checks below see what the user actually entered.
    const QMap<QString, QString> own = me->businessData(); // MyIdentity::ownBusinessData();

    const QStringList missing = missingSellerData(myContact, own);
    if (!missing.isEmpty()) {
        _error = i18n("The own identity is incomplete for an XRechnung. Please add the "
                      "following in the Own Identity page of the Kraft settings: %1",
                      missing.join(QStringLiteral(", ")));
        Q_EMIT xRechnungTmpFile(QString());
        return;
    }

    // A small business must not charge VAT, the invoice says category E throughout.
    if (!own.value(KraftContact::SmallBusiness).isEmpty()) {
        KraftDoc *doc = DocumentMan::self()->openDocumentByUuid(_uuid);
        // The same condition the template uses to write the E subtotal.
        const bool taxed = doc && !doc->noTaxesDocument();
        delete doc;
        if (taxed) {
            _error = i18n("The own company is set up as a small business (§19 UStG), but the "
                          "document has items with VAT. Please remove the VAT from the items.");
            Q_EMIT xRechnungTmpFile(QString());
            return;
        }
    }

    const QStringList missingBuyer = missingBuyerData(contact);
    if (!missingBuyer.isEmpty()) {
        _error = i18n("The customer data is incomplete for an XRechnung. Please add the "
                      "following to the address book contact of the customer: %1",
                      missingBuyer.join(QStringLiteral(", ")));
        Q_EMIT xRechnungTmpFile(QString());
        return;
    }

    // BR-DE-15: the buyer reference BT-10 is mandatory for an XRechnung.
    if (_buyerRef.isEmpty()) {
        _error = i18n("The buyer reference (BT-10) is missing, ie. the Leitweg-ID of an authority. "
                      "Please enter it in the footer of the document.");
        Q_EMIT xRechnungTmpFile(QString());
        return;
    }
    // The template writes the due date BT-9, it is the payment term of the invoice.
    if (!_dueDate.isValid()) {
        _error = i18n("The due date is missing. Please set it in the footer of the document.");
        Q_EMIT xRechnungTmpFile(QString());
        return;
    }

    QScopedPointer<DocumentTemplate> templateEngine;

    const QString tmplFile = templateFile();
    if (tmplFile.isEmpty()) {
        qDebug() << "Empty template file -> exit!";
        _error = i18n("Could not find the XRechnung template file");
    } else {
        qDebug() << "Using this XRechnung Template:" << tmplFile;
    }
    templateEngine.reset(new GrantleeDocumentTemplate(tmplFile));

    const QString expanded = templateEngine->expand(_uuid, me, _customer);

    if (expanded.isEmpty()) {
        // Q_EMIT failure(i18n("The template expansion failed."));
        qDebug() << "Expansion failed, empty result" << templateEngine->error();
        _error = templateEngine->error();
    }

    QTemporaryFile tempFile("/tmp/xrech_XXXXXX");
    tempFile.setAutoRemove(false);

    if (!tempFile.open()) {
        _error = i18n("A temporary file could not be created");
    }
    QString fName;
    if (_error.isEmpty()) {
        fName = tempFile.fileName();
        qDebug() << "########## XRechnung written to" << fName;

        QTextStream outStream(&tempFile);
        outStream << expanded;
        tempFile.close();
#if 0
        if (_validateWithSchema && _schema.isValid()) {
            QFile file(fName);
            file.open(QIODevice::ReadOnly);
            QXmlSchemaValidator validator(_schema);
            if (validator.validate(&file, QUrl::fromLocalFile(file.fileName())))
                qDebug() << "instance document is valid";
            else
                qDebug() << "instance document is invalid";
        }
#endif
    }
    Q_EMIT xRechnungTmpFile(fName);
}

ExporterXRechnung::~ExporterXRechnung( )
{

}

/* END */

