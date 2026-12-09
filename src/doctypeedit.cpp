/***************************************************************************
                   doctypeedit.h  - the document type editor
                             -------------------
    begin                : Fri Jan 2 2009
    copyright            : (C) 2009 by Klaas Freitag
    email                : freitag@kde.org
 ***************************************************************************/

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include <QLayout>
#include <QLineEdit>
#include <QLabel>
#include <QPushButton>
#include <QComboBox>
#include <QCheckBox>
#include <QSpinBox>
#include <QListWidget>
#include <QLocale>
#include <QIcon>
#include <QMessageBox>
#include <QInputDialog>
#include <QSqlQuery>

#include <QDialog>
#include <QDebug>
#include <QFileDialog>

#include "prefsdialog.h"
#include "defaultprovider.h"
#include "doctype.h"
#include "doctypeedit.h"
#include "numbercycledialog.h"

// --------------------------------------------------------------------------------

DocTypeEdit::DocTypeEdit( QWidget *parent )
    : QWidget(parent), Ui::DocTypeEditBase( ),
      mExampleDocType(i18n("<document type>")),
      mExampleAddressUid(i18n("<address Id>"))
{
    setupUi( this );

    connect(mTypeListBox, &QListWidget::currentTextChanged,
            this,  &DocTypeEdit::slotDocTypeSelected);


    _dts = mDocTypes.map();
    QStringList types = _dts.keys();
    mTypeListBox->clear();
    mTypeListBox->addItems( types );

    fillNumberCycleCombo();

    mPbAdd->setIcon( DefaultProvider::self()->icon( "plus" ) );
    mPbEdit->setIcon( DefaultProvider::self()->icon( "pencil" ) );
    mPbRemove->setIcon( DefaultProvider::self()->icon( "minus" ) );

    const QIcon& icon = DefaultProvider::self()->icon("device-floppy");
    if (!icon.isNull() ) {
        tmplFileSelectButton->setIcon(icon);
        tmplFileSelectButton->setText("");
        watermarkSelectButton->setIcon(icon);
        watermarkSelectButton->setText("");
        appendSelectButton->setIcon(icon);
        appendSelectButton->setText("");
    }
    tmplFileSelectButton->setToolTip(i18n("Select template file from harddisk"));
    watermarkSelectButton->setToolTip(i18n("Select watermark file from harddisk"));
    appendSelectButton->setToolTip(i18n("Select PDF file to append to documents from harddisk"));

    connect(tmplFileSelectButton, &QPushButton::clicked, this, [this]() {
        QString file = QFileDialog::getOpenFileName(this,
                                                    i18n("Find Template File"), QDir::homePath(),
                                                    i18n("Kraft Templates (*.trml *.gtmpl)"));

        if (!file.isEmpty()) {
            mTemplateUrl->setText(file);
        }
    });
    connect(watermarkSelectButton, &QPushButton::clicked, this, [this]() {
        QString file = QFileDialog::getOpenFileName(this,
                                                    i18n("Find Watermark File"), QDir::homePath(),
                                                    i18n("PDF file (*.pdf)"));

        if (!file.isEmpty()) {
            mWatermarkUrl->setText(file);
        }
    });

    connect(appendSelectButton, &QPushButton::clicked, this, [this]() {
        QString file = QFileDialog::getOpenFileName(this,
                                                    i18n("Find Append PDF File"), QDir::homePath(),
                                                    i18n("PDF file (*.pdf)"));

        if (!file.isEmpty()) {
            mAppendUrl->setText(file);
        }
    });

    connect( mGBInvoice, &QGroupBox::toggled, this, &DocTypeEdit::slotInvoiceToggled);

    connect( mCbXRechnung, &QCheckBox::toggled, this, [this](bool newState) {
        DocType dt = currentDocType();
        dt.setXRechnungEnabled(newState);
        _dts.insert(dt.name(), dt);
    });

    connect( mCbArchiving, &QCheckBox::toggled, this, [this](bool newState){
        DocType dt = currentDocType();
        dt.setNeedsArchiving(newState);
        _dts.insert(dt.name(), dt);
    });

    connect( mCbAlternative, &QCheckBox::toggled, this, [this](bool newState){
        DocType dt = currentDocType();
        dt.setAllowAlternative(newState);
        _dts.insert(dt.name(), dt);
    });

    connect( mCbDemand, &QCheckBox::toggled, this, [this](bool newState){
        DocType dt = currentDocType();
        dt.setAllowDemand(newState);
        _dts.insert(dt.name(), dt);
    });

    connect( mCbPartialInvoice, &QCheckBox::toggled, this, [this](bool newState){
        DocType dt = currentDocType();
        dt.setPartialInvoice(newState);
        _dts.insert(dt.name(), dt);
    });

    connect( mPbAdd, &QPushButton::clicked, this, &DocTypeEdit::slotAddDocType);
    connect( mPbEdit, &QPushButton::clicked, this, &DocTypeEdit::slotEditDocType);
    connect( mPbRemove, &QPushButton::clicked, this, &DocTypeEdit::slotRemoveDocType);

    connect(mNumberCycleCombo, &QComboBox::currentTextChanged, this, &DocTypeEdit::slotNumberCycleChanged);

    connect( mPbEditCycles, &QPushButton::clicked, this, &DocTypeEdit::slotEditNumberCycles);

    connect( mWatermarkCombo, &QComboBox::activated, this, &DocTypeEdit::slotWatermarkModeChanged);

    connect( mWatermarkUrl, &QLineEdit::textChanged, this, &DocTypeEdit::slotWatermarkUrlChanged);
    connect( mTemplateUrl, &QLineEdit::textChanged, this, &DocTypeEdit::slotTemplateUrlChanged);

    connect( mAppendUrl, &QLineEdit::textChanged, this, &DocTypeEdit::slotAppendPDFUrlChanged );

    mTypeListBox->setCurrentRow(0);
}

void DocTypeEdit::fillNumberCycleCombo()
{
    NumberCycles ncs;

    const QStringList cycles = ncs.map().keys();
    mNumberCycleCombo->clear();
    mNumberCycleCombo->addItems(cycles);
}

void DocTypeEdit::slotAddDocType()
{
    // qDebug () << "Adding a doctype!";

    QString newName = QInputDialog::getText( this, i18n( "Add Document Type" ),
                                             i18n( "Enter the name of a new document type" ) );
    if ( newName.isEmpty() ) return;
    // qDebug () << "New Name to add: " << newName;

    if ( _dts.keys().contains(newName)) {
        // qDebug () << "New Name already exists";
    } else {
        mTypeListBox->addItem( newName );
        DocType newDt;
        newDt.setName(newName);
        _dts.insert(newName, newDt);
    }
}

void DocTypeEdit::slotInvoiceToggled(bool newState)
{
    qDebug() << "set Invoice state:" << newState;

    mCbXRechnung->setEnabled(newState);
    if (newState) {
        // if it is an invoice, set alternative and demand to false
        mCbAlternative->setCheckState(Qt::CheckState::Unchecked);
        mCbDemand->setCheckState(Qt::CheckState::Unchecked);
    }
    // if it is an invoice, alternative and demand is not possible
    mCbAlternative->setEnabled(!newState);
    mCbDemand->setEnabled(!newState);

    DocType dt = currentDocType();

    if ( newState != dt.isInvoice() ) {
        dt.setIsInvoice(newState);
        _dts.insert(dt.name(), dt);
    }
}

void DocTypeEdit::slotEditDocType()
{
    // qDebug () << "Editing a doctype!";

    QString currName = mTypeListBox->currentItem()->text();
    DocType oldDt = currentDocType();

    if ( currName.isEmpty() ) return;

    QString newName = QInputDialog::getText( this,
                                             i18n( "Edit Document Type" ),
                                             i18n( "Edit the name of a document type" ),
                                             QLineEdit::Normal,
                                             currName );
    if ( newName.isEmpty() || newName == currName) {
        return;
    }
    // qDebug () << "edit: " << currName << " became " << newName;

    mTypeListBox->currentItem()->setText(newName);

    Q_ASSERT(_dts.keys().contains(currName));

    DocType dt = _dts[currName];
    dt.setName(newName);
    _dts.insert(newName, dt);
    _dts.remove(currName);
    mRemovedTypes.append(currName);

}

void DocTypeEdit::slotRemoveDocType()
{
    // qDebug () << "Removing a doctype!";

    QListWidgetItem *currItem = mTypeListBox->currentItem();

    if ( !currItem || currItem->text().isEmpty() ) {
        // qDebug () << "No current Item, return";
        return;
    }
    QString currName = currItem->text();

    Q_ASSERT(_dts.keys().contains(currName));
    const DocType dt = _dts[currName];
    _dts.remove(currName);
    mRemovedTypes.append(currName);
    delete currItem;

}

void DocTypeEdit::slotDocTypeSelected( const QString& newValue )
{
    // qDebug () << "docTypeSelected: " << newValue << " and previous: " << mPreviousType;

    NumberCycles ncs;

    Q_ASSERT(_dts.keys().contains(newValue));
    const DocType dt = _dts[newValue];

    qDebug () << "Selected doc type " << newValue;
    const QString& ncn = dt.numberCycleName();
    NumberCycle nc = ncs.get(ncn);

    mIdent->setText(nc.getTemplate());
    const QString nextNum = nc.exampleIdent(dt.name(), QDate::currentDate(), QStringLiteral("<addressId>"));
    mCounter->setText(nextNum);
    mNumberCycleCombo->setCurrentIndex(mNumberCycleCombo->findText( dt.numberCycleName() ));
    // mHeader->setText( i18n( "Details for %1:", dt.name() ) );

    mExampleId->setText( nc.exampleIdent(newValue,
                                         QDate::currentDate(),
                                         mExampleAddressUid) );

    mTemplateUrl->setText( dt.templateFile() );

    mWatermarkUrl->setText( dt.watermarkFile() );
    int mergeIdent = dt.mergeIdent();
    mWatermarkCombo->setCurrentIndex( mergeIdent );
    mWatermarkUrl->setEnabled( mergeIdent > 0 );
    mAppendUrl->setText(dt.appendPDF());

    bool invoice = dt.isInvoice();
    mGBInvoice->setChecked(invoice);
    slotInvoiceToggled(invoice);

    auto scs = [](QCheckBox *cb, bool s) {
        cb->setCheckState(s ? Qt::Checked : Qt::Unchecked);
    };

    bool archive = dt.needsArchiving();
    scs(mCbArchiving, archive);

    bool xre = dt.isXRechnungEnabled();
    scs(mCbXRechnung, xre);

    bool demand = dt.allowDemand();
    scs(mCbDemand, demand);

    bool alter = dt.allowDemand();
    scs(mCbAlternative, alter);

    bool partial = dt.partialInvoice();
    scs(mCbPartialInvoice, partial);
}

void DocTypeEdit::slotEditNumberCycles()
{
    saveDocTypes();
    NumberCycles ncs;

    QString currNumbercycle = mNumberCycleCombo->currentText();
    NumberCycleDialog dia( this, currNumbercycle );

    if ( dia.exec() == QDialog::Accepted ) {
        fillNumberCycleCombo();
        mNumberCycleCombo->setCurrentIndex(mNumberCycleCombo->findText( currNumbercycle ));
        NumberCycle nc = ncs.get(currNumbercycle);

        // only the numbercycle has changed - refresh the display
        mIdent->setText(nc.getTemplate());
        int nextNum = nc.counter();
        mCounter->setText( QString::number( nextNum ) );
        const QString docType = mTypeListBox->currentItem()->text();
        mExampleId->setText( nc.exampleIdent( docType,
                                              QDate::currentDate(),
                                              mExampleAddressUid) );
    }
}

DocType DocTypeEdit::currentDocType()
{
    QString docType = mTypeListBox->currentItem()->text();
    Q_ASSERT(!docType.isEmpty() && _dts.contains(docType));
    const DocType dt = _dts[docType];

    return dt;
}

void DocTypeEdit::slotWatermarkModeChanged( int newMode )
{
    DocType dt = currentDocType();

    if ( newMode != dt.mergeIdent() ) {
        dt.setMergeIdent( newMode );
        _dts.insert(dt.name(), dt);
    }

    bool state = newMode != 0;
    mWatermarkUrl->setEnabled( state );
}

void DocTypeEdit::slotAppendPDFUrlChanged(const QString& newUrl)
{
    DocType dt = currentDocType();

    if (newUrl != dt.appendPDF()) {
        dt.setAppendPDFFile(newUrl);
        _dts.insert(dt.name(), dt);
    }
}

void DocTypeEdit::slotTemplateUrlChanged( const QString& newUrl )
{
    DocType dt = currentDocType();

    if (newUrl != dt.templateFile()) {
        dt.setTemplateFile(newUrl);
        _dts.insert(dt.name(), dt);
    }
}

void DocTypeEdit::slotWatermarkUrlChanged( const QString& newUrl )
{
    DocType dt = currentDocType();

    if (newUrl != dt.watermarkFile()) {
        dt.setWatermarkFile(newUrl);
        _dts.insert(dt.name(), dt);
    }
}

void DocTypeEdit::slotNumberCycleChanged( const QString& newCycle )
{
    DocType dt = currentDocType();
    if (dt.numberCycleName() == newCycle) {
        return;
    }
    dt.setNumberCycleName( newCycle );
    _dts.insert(dt.name(), dt);

    NumberCycles ncs;
    NumberCycle nc = ncs.get(newCycle);
    // qDebug () << "Changing the cycle name of " << docTypeName << " to " << newCycle;

    mIdent->setText( nc.getTemplate() );
    int nextNum = nc.counter();
    mCounter->setText( QString::number( nextNum ) );
    mExampleId->setText( nc.exampleIdent(newCycle,
                                         QDate::currentDate(),
                                         mExampleAddressUid) );
}

void DocTypeEdit::saveDocTypes()
{
    const auto res = mDocTypes.saveAll(_dts);
    for (const auto &rf : mRemovedTypes) {
        mDocTypes.remove(rf);
    }

    if (res == DocTypes::SaveResult::Conflict) {
        QMessageBox::warning(this, i18n("Document Types"),
                             i18n("The document types were changed by another user in the meantime. "
                                  "Not all changes could be saved. Please open the settings again and check the values."));
    } else if (res == DocTypes::SaveResult::Locked) {
        QMessageBox::warning(this, i18n("Document Types"),
                             i18n("The document types are currently in use by another user. Not all changes could be saved."));
    } else if (res != DocTypes::SaveResult::SaveOk) {
        qDebug() << "Saving document types failed";
    }
}


