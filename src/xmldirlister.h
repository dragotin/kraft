/***************************************************************************
                 lister.h  - template class for xml based items
                             -------------------
    begin                : Feb 2026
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

#ifndef XMLDIRLISTER_H
#define XMLDIRLISTER_H

#include "defaultprovider.h"
#include "xmlfilelock.h"
#include <QCryptographicHash>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QSaveFile>

#include <functional>


/**
 * XmlDirLister - manages a directory of XML files in the v2 data dir, one
 * file per item, named after the item name.
 *
 * The v2 dir might be shared between several users. Thus all writes are done
 * while holding an XmlFileLock on the file. In addition, the lister remembers
 * the content of each file as it was loaded. If a file was changed on disk by
 * somebody else in the meantime, save() refuses to overwrite it and returns
 * SaveResult::Conflict, so that a stale copy can not overwrite newer data
 * (for example an outdated number cycle counter).
 *
 * For read-modify-write cycles such as increasing a counter, use modify(),
 * which re-reads the file from disk while holding the lock.
 */
template<typename T>
class XmlDirLister {
public:
    enum class SaveResult {
        SaveOk,
        OpenFail,
        NameFail,
        Locked,
        PartialFail,
        RemoveFail,
        Conflict,
        Unchanged   // modify(): the function decided not to change the item, nothing was written
    };

    using Map = QMap<QString, T>;

    XmlDirLister() = default;

    T get(const QString& key) const {
        ensureLoaded();
        auto it = _map.find(key);
        if (it != _map.end()) {
            return it.value();
        }
        return {};
    }

    void insert(QString key, T value) {
        ensureLoaded();
        _map[std::move(key)] = std::move(value);
    }

    void remove(const QString& key) {
        ensureLoaded();
        _map.remove(key);
    }

    Map map() const {
        ensureLoaded();
        return _map;
    }

    // Saves the item to its file. If baseDir is empty, the file in the current
    // v2 dir is written and the save fails with Conflict if the file was changed
    // on disk since it was loaded by this lister.
    SaveResult save(const T& t, const QString& baseDir = QString()) {
        if (t.name().isEmpty()) {
            qDebug() << "Can not save without name";
            return SaveResult::NameFail;
        }
        ensureLoaded();

        const QString fileName = filePath(t.name(), baseDir);
        XmlFileLock lock(fileName);
        if (!lock.lock()) {
            return SaveResult::Locked;
        }
        if (baseDir.isEmpty() && changedOnDisk(t.name(), fileName)) {
            qDebug() << "File was changed on disk since it was loaded:" << fileName;
            return SaveResult::Conflict;
        }
        return writeFile(t, fileName);
    }

    // Read-modify-write of one item: Locks the file, reads the current version
    // from disk, calls func on it and writes the result back. The written item
    // is returned in result.
    // If func returns false, nothing is written and Unchanged is returned. In that
    // case, result contains the current version as read from disk, without the
    // changes func might have done before returning false.
    // If no file exists yet, func is called on the item known to this lister. If the
    // file was removed since it was loaded, Conflict is returned.
    SaveResult modify(const QString& key, const std::function<bool(T&)>& func, T* result = nullptr) {
        if (key.isEmpty()) {
            return SaveResult::NameFail;
        }
        ensureLoaded();

        const QString fileName = filePath(key);
        XmlFileLock lock(fileName);
        if (!lock.lock()) {
            return SaveResult::Locked;
        }

        T t;
        QByteArray content;
        if (QFileInfo::exists(fileName)) {
            if (!readFile(fileName, t, content)) {
                return SaveResult::OpenFail;
            }
        } else if (_hashes.contains(key)) {
            // somebody else removed or renamed the file, the cached item is outdated
            return SaveResult::Conflict;
        } else {
            t = _map.value(key);
        }
        if (t.isEmpty()) {
            return SaveResult::NameFail;
        }

        const T current = t;
        if (!func(t)) {
            if (!content.isEmpty()) {
                // what was read from disk is the most recent version, remember it
                _map.insert(key, current);
                _hashes.insert(key, hash(content));
            }
            if (result) {
                *result = current;
            }
            return SaveResult::Unchanged;
        }
        const SaveResult res = writeFile(t, fileName);
        if (res == SaveResult::SaveOk && result) {
            *result = t;
        }
        return res;
    }

    // Saves all modified items of newMap and deletes the files of the items that
    // are known to this lister, but are not in newMap anymore.
    // newMap has to be derived from map() of this lister: Only items that were
    // loaded by this lister are deleted. Items that other users created on disk
    // in the meantime are unknown here and thus kept. Items that were changed on
    // disk since they were loaded are neither overwritten nor deleted, the result
    // is Conflict then.
    // Use the same lister object for loading and saving, ie. keep it as a member
    // of a dialog. A new lister would load the current disk state on save and
    // could not detect changes of others.
    SaveResult saveAll(Map newMap, const QString& baseDir = QString()) {
        ensureLoaded();
        SaveResult res{SaveResult::SaveOk};

        // What this lister knows after saving: The new map, except for the items
        // that could not be saved or deleted. For those, the previously loaded
        // version is kept, so that the lister still matches the disk state.
        Map result = newMap;

        // Delete files for items no longer present in the new map
        for (auto it = _map.cbegin(); it != _map.cend(); ++it) {
            if (!newMap.contains(it.key())) {
                const QString fname = filePath(it.key(), baseDir);
                SaveResult rres{SaveResult::SaveOk};
                XmlFileLock lock(fname);
                if (!lock.lock()) {
                    rres = SaveResult::Locked;
                } else if (baseDir.isEmpty() && QFile::exists(fname) && changedOnDisk(it.key(), fname)) {
                    rres = SaveResult::Conflict;
                } else if (QFile::exists(fname) && !QFile::remove(fname)) {
                    rres = SaveResult::RemoveFail;
                } else {
                    _hashes.remove(it.key());
                }
                if (rres != SaveResult::SaveOk) {
                    result.insert(it.key(), it.value());
                    if (res == SaveResult::SaveOk) {
                        res = rres;
                    }
                }
            }
        }

        // Write modified items to disk
        for (const T& t : std::as_const(newMap)) {
            if (t.modified()) {
                const SaveResult lres = save(t, baseDir);
                if (lres != SaveResult::SaveOk) {
                    if (_map.contains(t.name())) {
                        result.insert(t.name(), _map.value(t.name()));
                    } else {
                        result.remove(t.name());
                    }
                    if (res == SaveResult::SaveOk) {
                        res = lres;
                    }
                }
            }
        }

        _map = std::move(result);
        return res;
    }

protected:
    static DefaultProvider::KraftV2Dir v2SubDir(); // must be specialized per T

private:
    static QString filePath(const QString& name, const QString& baseDir = QString()) {
        QString saveName{name};
        if (!saveName.endsWith(".xml")) {
            saveName.append(".xml");
        }
        return v2Path(baseDir).absoluteFilePath(saveName);
    }

    static QByteArray hash(const QByteArray& content) {
        return QCryptographicHash::hash(content, QCryptographicHash::Sha1);
    }

    // true if the file content differs from what this lister has seen last.
    // Must be called while holding the lock of the file.
    //
    // This compares a hash of the content on purpose, not the file mtime:
    //  - some file systems (SMB, FAT) have an mtime resolution of 1-2 seconds, so
    //    two quick writes, ie. counter increments, can leave the same mtime.
    //  - NFS clients cache file attributes, a stat might return an outdated mtime,
    //    while reading the content after open is consistent (close-to-open).
    //  - sync clients set the mtime of the originating machine, with skewed clocks
    //    different versions can end up with the same mtime.
    // A missed change here means writing back stale data, ie. an outdated number
    // cycle counter, which results in duplicate document numbers. The files are
    // few and small and are read completely for parsing anyway, so the hash is cheap.
    bool changedOnDisk(const QString& key, const QString& fileName) const {
        QFile file(fileName);
        if (!file.exists()) {
            // removed by someone else if it was seen before, otherwise the item is new
            return _hashes.contains(key);
        }
        if (!file.open(QIODevice::ReadOnly)) {
            return true;
        }
        const auto it = _hashes.constFind(key);
        if (it == _hashes.constEnd()) {
            // a new item, but somebody else has created the file in the meantime
            return true;
        }
        return hash(file.readAll()) != it.value();
    }

    // writes the file, the caller must hold the lock
    SaveResult writeFile(const T& t, const QString& fileName) {
        const QByteArray content = t.toXml().toUtf8();
        bool re = false;
        QSaveFile file(fileName);
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            re = file.write(content) == content.size();
            if (re) {
                re = file.commit();
            }
        }

        if (re) {
            if (QFileInfo(fileName).absolutePath() == v2Path().absolutePath()) {
                _map.insert(t.name(), t);
                _hashes.insert(t.name(), hash(content));
            }
            return SaveResult::SaveOk;
        }
        return SaveResult::OpenFail;
    }

    static bool readFile(const QString& fileName, T& obj, QByteArray& content) {
        QFile file(fileName);
        if (!file.open(QIODevice::ReadOnly)) {
            qDebug() << "Unable to open xml file:" << fileName;
            return false;
        }
        content = file.readAll();
        file.close();
        QDomDocument domDoc;
        const QDomDocument::ParseResult pr = domDoc.setContent(content);
        if (!pr) {
            qDebug() << "Unable to set file content as xml:" << pr.errorMessage << "at line" << pr.errorLine;
            return false;
        }
        obj.parseXml(domDoc);
        if (obj.isEmpty()) {
            qDebug() << "Can not parse XML file" << fileName;
            return false;
        }
        return true;
    }

    static QDir v2Path(const QString& baseDir = QString()) {
        QString v2Dir{baseDir};
        if (baseDir.isEmpty()) {
            v2Dir = DefaultProvider::self()->kraftV2Dir();
        }
        QDir wdir(v2Dir);
        auto v2subDir = v2SubDir();
        const QString sub = DefaultProvider::self()->kraftV2Subdir(v2subDir);
        if (v2subDir != DefaultProvider::KraftV2Dir::Root) {
            if (!wdir.exists(sub)) {
                wdir.mkdir(sub);
            }
        }
        wdir.cd(DefaultProvider::self()->kraftV2Subdir(v2SubDir()));
        return wdir;
    }

    void load() const {
        const QDir wdir = v2Path();
        const QStringList entries = wdir.entryList({"*.xml"});
        _map.clear();
        _hashes.clear();
        for (const QString& xmlFileName : entries) {
            T obj;
            QByteArray content;
            if (readFile(wdir.absoluteFilePath(xmlFileName), obj, content)) {
                _map.insert(obj.name(), obj);
                _hashes.insert(obj.name(), hash(content));
            }
        }
    }

    void ensureLoaded() const {
        if (!_loaded) {
            load();
            _loaded = true;
        }
    }

    mutable Map  _map;
    mutable QMap<QString, QByteArray> _hashes; // content hash of the files as seen by this lister
    mutable bool _loaded{false};
};


#endif // LISTER_H
