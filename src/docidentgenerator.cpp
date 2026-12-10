/***************************************************************************
                docidentgenerator - Async doc ident generator
                             -------------------
    begin                : 12/2023
    copyright            : (C) 2023 by Klaas Freitag
    email                : opensource@freisturz.de
 ***************************************************************************/

/***************************************************************************
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 ***************************************************************************/

#include "docidentgenerator.h"
#include "doctype.h"
#include "numbercycle.h"
#include "kraftdoc.h"

#include <KLocalizedString>


DocIdentGenerator::DocIdentGenerator(QObject *parent)
    : QObject{parent}
{

}

bool DocIdentGenerator::generate(KraftDoc *doc)
{
    _error.clear();
    if (doc == nullptr) {
        _error = i18n("Ident Generator: Called with empty doc object");
        return false;
    }

    const QString dtName = doc->docTypeStr();
    DocTypes dts;
    const DocType dt = dts.get(dtName);
    const QString ncName = dt.numberCycleName();

    NumberCycles ncs;
    const QString ident = ncs.generateIdent(ncName, dt.name(), doc->date(), doc->addressUid());

    if (ident.isEmpty()) {
        switch (ncs.lastResult()) {
        case NumberCycles::SaveResult::Locked:
            _error = i18n("The number cycle %1 is currently in use by another user. Please try again.", ncName);
            break;
        case NumberCycles::SaveResult::NameFail:
            _error = i18n("The document type %1 has no valid number cycle.", dtName);
            break;
        default:
            _error = i18n("The number cycle %1 could not be updated, no document number was generated.", ncName);
            break;
        }
    }

    Q_EMIT newIdent(ident);
    return true;
}

QString DocIdentGenerator::errorStr() const
{
    return _error;
}
