/***************************************************************************
            filelockbackend.cpp  - backends for locking files in the v2 dir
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

#include "filelockbackend.h"

const int LocalFileLockBackend::StaleLockTimeMs = 30000;

LocalFileLockBackend::LocalFileLockBackend(const QString &filePath)
    : FileLockBackend(filePath)
    , _lockFile(lockFilePath(filePath))
{
    _lockFile.setStaleLockTime(StaleLockTimeMs);
}

LocalFileLockBackend::~LocalFileLockBackend()
{
    unlock();
}

QString LocalFileLockBackend::lockFilePath(const QString &filePath)
{
    return filePath + QStringLiteral(".lock");
}

FileLockBackend::Result LocalFileLockBackend::lock(int timeoutMs)
{
    if (_lockFile.isLocked()) {
        return Result::Ok;
    }
    if (_lockFile.tryLock(timeoutMs)) {
        return Result::Ok;
    }
    return _lockFile.error() == QLockFile::LockFailedError ? Result::LockedByOther : Result::Error;
}

void LocalFileLockBackend::unlock()
{
    if (_lockFile.isLocked()) {
        _lockFile.unlock();
    }
}

bool LocalFileLockBackend::isLocked() const
{
    return _lockFile.isLocked();
}

QString LocalFileLockBackend::holder() const
{
    qint64 pid{0};
    QString host;
    QString app;
    if (_lockFile.getLockInfo(&pid, &host, &app)) {
        return QStringLiteral("%1 (pid %2)").arg(host).arg(pid);
    }
    return QString();
}

QString LocalFileLockBackend::errorString() const
{
    switch (_lockFile.error()) {
    case QLockFile::NoError:
        return QString();
    case QLockFile::LockFailedError:
        return QStringLiteral("Locked by %1").arg(holder());
    case QLockFile::PermissionError:
        return QStringLiteral("No permission to create the lock file %1").arg(lockFilePath(filePath()));
    case QLockFile::UnknownError:
        break;
    }
    return QStringLiteral("Unknown error with lock file %1").arg(lockFilePath(filePath()));
}
