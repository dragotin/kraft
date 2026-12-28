/***************************************************************************
             documentsaverbase  - Base class of a document save class
                             -------------------
    begin                : 2006-02-21
    copyright            : (C) 2005 by Klaas Freitag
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

#ifndef _DOCUMENTSAVERBASE_H
#define _DOCUMENTSAVERBASE_H

// include files
#include <qobject.h>
#include <QString>

/**
 *
 */
class KraftDoc;
class dbID;
class QAbstractItemModel;
class DocBaseModel;

class DocumentSaverBase : public QObject
{
    Q_OBJECT

public:

    DocumentSaverBase();
    virtual ~DocumentSaverBase();

    virtual bool saveDocument( KraftDoc* ) = 0;
    virtual bool loadByIdent(const QString&, KraftDoc*) = 0;
    virtual bool loadByUuid(const QString&, KraftDoc*) = 0;

    // methods needed by the document view models
    virtual int addDigestsToModel(DocBaseModel* model) = 0;

    // translated reason why the last saveDocument() failed, empty if it succeeded
    QString lastError() const { return _lastError; }

protected:
    QString _lastError;
};

#endif

/* END */

