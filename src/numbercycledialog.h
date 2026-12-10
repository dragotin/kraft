/***************************************************************************
                   numbercycledialog.h  - edit number cycles
                             -------------------
    begin                : Jan 15 2009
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

#ifndef NUMBERCYCLEDIALOG_H
#define NUMBERCYCLEDIALOG_H

#include <QDialog>

#include <qmap.h>
#include <QLabel>

#include "dbids.h"
#include "numbercycle.h"
#include "ui_numbercycleseditbase.h"

class QLineEdit;
class QLabel;
class QPushButton;
class QComboBox;
class QCheckBox;


/**
 *  @author Klaas Freitag
 */

// ################################################################################

class NumberCycleDialog: public QDialog
{
  Q_OBJECT

public:
  NumberCycleDialog( QWidget *parent, const QString& initType = QString() );

public Q_SLOTS:

protected Q_SLOTS:

  void slotAddCycle();
  void slotRemoveCycle();
  void slotNumberCycleSelected( int );
  void slotTemplTextChanged( const QString& );
  void accept();
  void slotUpdateExample();

private:
  void updateField( int, const QString&, const QString& );
  void loadCycles();
  void updateCycleDataFromGUI();

  Ui::NumberCycleEditBase *mBaseWidget;
  QStringList mRemovedCycles;
  // the lister the cycles were loaded with. It is also used for saving, so that
  // changes done by other users while the dialog was open are detected.
  NumberCycles mNcs;
  XmlDirLister<NumberCycle>::Map mNumberCycles;
  QString mSelectedCycle;

  QPushButton *_okButton;
  
};

#endif
