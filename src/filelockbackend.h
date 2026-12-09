/***************************************************************************
            filelockbackend.h  - backends for locking files in the v2 dir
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

#ifndef FILELOCKBACKEND_H
#define FILELOCKBACKEND_H

#include <QLockFile>
#include <QString>

/**
 * @brief FileLockBackend - interface for the mechanism that locks one file
 * of the v2 dir. XmlFileLock delegates to an implementation of it.
 *
 * One backend object locks exactly one file, the one it was created for.
 * It is created through the factory set in XmlFileLock::setBackendFactory().
 *
 * Implementations:
 *  - LocalFileLockBackend: a lock file next to the locked file. Works on a
 *    local disk and on shared file systems like NFS or SMB.
 *  - planned: a WebDAV backend that issues WebDAV LOCK/UNLOCK requests on the
 *    server the v2 dir is synced with. Lock files do not work with sync clients,
 *    because they are only transported with a delay or not at all.
 *
 * Notes for implementors:
 *  - lock() is called synchronously from the save code and has to block until
 *    the lock is acquired, refused or timeoutMs has passed. A network backend
 *    has to wait for its reply, ie. with a local event loop and a timer.
 *  - The file path is the absolute local path. A network backend maps it to its
 *    remote resource by the path relative to the v2 root dir, see
 *    XmlFileLock::v2RelativePath().
 *  - unlock() is called from the destructor of XmlFileLock as well and must
 *    be safe to call if the lock is not held. A backend that needs a lock token
 *    for unlocking (WebDAV) keeps it in its own object.
 *  - Locks are short living, they are only held while a file is read and written.
 *    A backend should still ask for a timeout on the server side so that the lock
 *    of a crashed client expires.
 */
class FileLockBackend
{
public:
    enum class Result {
        Ok,            // the lock is held
        LockedByOther, // somebody else holds the lock, see holder()
        Error          // the lock could not be checked, ie. no permission or network error
    };

    explicit FileLockBackend(const QString &filePath)
        : _filePath(filePath)
    {
    }
    virtual ~FileLockBackend() = default;

    FileLockBackend(const FileLockBackend &) = delete;
    FileLockBackend &operator=(const FileLockBackend &) = delete;

    // tries to get the lock, waits at most timeoutMs milliseconds.
    // Returns Ok if the lock is already held by this object.
    virtual Result lock(int timeoutMs) = 0;
    virtual void unlock() = 0;
    virtual bool isLocked() const = 0;

    // human readable description of who holds the lock, after lock() returned LockedByOther
    virtual QString holder() const = 0;
    // human readable description of the error, after lock() returned Error
    virtual QString errorString() const = 0;

    QString filePath() const
    {
        return _filePath;
    }

private:
    QString _filePath;
};

/**
 * @brief LocalFileLockBackend - locks with a lock file named <file>.lock next to
 * the locked file, using QLockFile.
 *
 * A lock that is older than StaleLockTimeMs is considered stale and can be taken
 * over, even if it was created on another host where the owning process can not
 * be verified.
 */
class LocalFileLockBackend : public FileLockBackend
{
public:
    explicit LocalFileLockBackend(const QString &filePath);
    ~LocalFileLockBackend() override;

    Result lock(int timeoutMs) override;
    void unlock() override;
    bool isLocked() const override;
    QString holder() const override;
    QString errorString() const override;

    static QString lockFilePath(const QString &filePath);

    static const int StaleLockTimeMs;

private:
    QLockFile _lockFile;
};

#endif // FILELOCKBACKEND_H
