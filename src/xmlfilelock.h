/***************************************************************************
                 xmlfilelock.h  - lock for files in the v2 data dir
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

#ifndef XMLFILELOCK_H
#define XMLFILELOCK_H

#include <QString>

#include <functional>
#include <memory>

#include "filelockbackend.h"

/**
 * @brief XmlFileLock - an exclusive lock on a data file in the Kraft v2 directory.
 *
 * The v2 directory may be shared between several users, either on a shared
 * file system or synced with a file sync service. All read-modify-write cycles
 * on files in there have to be done while holding this lock.
 *
 * The locking itself is done by a FileLockBackend, which is created by the
 * backend factory. By default, that is a LocalFileLockBackend, which works with
 * lock files and is suitable for local disks and NFS or SMB shares. For a v2 dir
 * that is synced with a sync client, a backend that locks on the server can be
 * installed with setBackendFactory(), without changes to the users of this class.
 *
 * Locks are meant to be held only for a short time, ie. while a file is
 * read and written. The lock is released when the object is destroyed.
 */
class XmlFileLock
{
public:
    using Result = FileLockBackend::Result;
    using BackendFactory = std::function<std::unique_ptr<FileLockBackend>(const QString &filePath)>;

    explicit XmlFileLock(const QString &filePath);
    ~XmlFileLock();

    XmlFileLock(const XmlFileLock &) = delete;
    XmlFileLock &operator=(const XmlFileLock &) = delete;

    // tries to get the lock, waits at most timeoutMs milliseconds
    bool lock(int timeoutMs = DefaultTimeoutMs);
    void unlock();
    bool isLocked() const;

    // the detailed result of the last lock() call
    Result lastResult() const;

    // A human readable description of who holds the lock, ie. "host (pid 1234)".
    // Useful for error messages after lock() failed. Empty if unknown.
    QString holder() const;
    QString errorString() const;

    // Sets the factory that creates the lock backend for new XmlFileLock objects.
    // An empty factory resets to the default, the LocalFileLockBackend.
    static void setBackendFactory(BackendFactory factory);

    // The path of a file relative to the v2 root dir, ie. "numbercycles/default.xml".
    // Empty if the file is not within the v2 dir. Useful for backends that map the
    // local file to a remote resource.
    static QString v2RelativePath(const QString &filePath);

    static const int DefaultTimeoutMs;

private:
    std::unique_ptr<FileLockBackend> _backend;
    Result _lastResult{Result::Ok};
};

#endif // XMLFILELOCK_H
