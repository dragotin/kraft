/***************************************************************************
                 xmlfilelock.cpp  - lock for files in the v2 data dir
                             -------------------
    begin                : Dec 2026
    copyright            : (C) 2026 by Klaas Freitag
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

#include <QDebug>
#include <QDir>

#include "defaultprovider.h"
#include "xmlfilelock.h"

const int XmlFileLock::DefaultTimeoutMs = 3000;

namespace
{
XmlFileLock::BackendFactory &backendFactory()
{
    static XmlFileLock::BackendFactory factory;
    return factory;
}
}

XmlFileLock::XmlFileLock(const QString &filePath)
{
    if (backendFactory()) {
        _backend = backendFactory()(filePath);
    }
    if (!_backend) {
        _backend = std::make_unique<LocalFileLockBackend>(filePath);
    }
}

XmlFileLock::~XmlFileLock()
{
    unlock();
}

void XmlFileLock::setBackendFactory(BackendFactory factory)
{
    backendFactory() = std::move(factory);
}

QString XmlFileLock::v2RelativePath(const QString &filePath)
{
    const QDir v2Root{DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::Root)};
    const QString rel = v2Root.relativeFilePath(filePath);
    if (rel.startsWith(QStringLiteral("../")) || QDir::isAbsolutePath(rel)) {
        return QString();
    }
    return rel;
}

bool XmlFileLock::lock(int timeoutMs)
{
    _lastResult = _backend->lock(timeoutMs);
    if (_lastResult != Result::Ok) {
        qWarning() << "Can not lock" << _backend->filePath() << ":" << _backend->errorString();
    }
    return _lastResult == Result::Ok;
}

void XmlFileLock::unlock()
{
    _backend->unlock();
}

bool XmlFileLock::isLocked() const
{
    return _backend->isLocked();
}

XmlFileLock::Result XmlFileLock::lastResult() const
{
    return _lastResult;
}

QString XmlFileLock::holder() const
{
    return _backend->holder();
}

QString XmlFileLock::errorString() const
{
    return _backend->errorString();
}
