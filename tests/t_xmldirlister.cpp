#include <QTest>
#include <QTemporaryDir>
#include <QDomDocument>
#include <QLockFile>

#include "defaultprovider.h"
#include "xmldirlister.h"

using namespace Qt::StringLiterals;

// Minimal type satisfying the XmlDirLister<T> contract.
class Item {
public:
    Item() : _modified(true) {}

    QString name() const { return _name; }
    void setName(const QString& n) { _name = n; _modified = true; }

    QString value() const { return _value; }
    void setValue(const QString& v) { _value = v; _modified = true; }

    bool modified() const { return _modified; }

    void parseXml(QDomDocument& doc) {
        const QDomElement root = doc.firstChildElement("item");
        _name  = root.firstChildElement("name").text();
        _value = root.firstChildElement("value").text();
        _modified = false;
    }

    const QString toXml() const {
        QDomDocument doc("item");
        QDomProcessingInstruction instr =
            doc.createProcessingInstruction("xml", "version=\"1.0\" encoding=\"utf-8\"");
        doc.appendChild(instr);

        QDomElement root = doc.createElement("item");
        doc.appendChild(root);

        auto textElem = [&](const QString& tag, const QString& text) {
            QDomElement e = doc.createElement(tag);
            e.appendChild(doc.createTextNode(text));
            return e;
        };
        root.appendChild(textElem("name", _name));
        root.appendChild(textElem("value", _value));
        return doc.toString();
    }

    bool isEmpty() {
        return _name.isEmpty();
    }

private:
    QString _name;
    QString _value;
    bool    _modified;
};

class Items : public XmlDirLister<Item> {};

template<>
DefaultProvider::KraftV2Dir XmlDirLister<Item>::v2SubDir()
{
    return DefaultProvider::KraftV2Dir::Tests;
}


class T_XmlDirLister : public QObject {
    Q_OBJECT

private Q_SLOTS:
    void initTestCase() {
        _baseDir = DefaultProvider::self()->createV2BaseDir(_dir.path());
        QVERIFY(!_baseDir.isEmpty());

        // createV2BaseDir does not create the tests/ subdir — do it here
        const QString testsSubdir = DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::Tests);
        QVERIFY(QDir().mkpath(testsSubdir));
    }

    // get() on an empty lister returns a default-constructed T
    void getMiss() {
        const Item i = _items.get("nonexistent");
        QVERIFY(i.name().isEmpty());
    }

    // save() writes to disk and makes the item visible in the same instance
    void saveAndGet() {
        Item a;
        a.setName("Alpha");
        a.setValue("alpha-value");
        QCOMPARE(_items.save(a), Items::SaveResult::SaveOk);

        const Item found = _items.get("Alpha");
        QCOMPARE(found.name(), u"Alpha"_s);
        QCOMPARE(found.value(), u"alpha-value"_s);
    }

    // A fresh instance loads from disk what the previous instance saved
    void freshInstanceSeesFile() {
        Items fresh;
        const Item found = fresh.get("Alpha");
        QCOMPARE(found.name(), u"Alpha"_s);
        QCOMPARE(found.value(), u"alpha-value"_s);
    }

    // map() returns all items known to this instance
    void mapContainsAll() {
        const auto m = _items.map();
        QVERIFY(m.contains("Alpha"));
        QCOMPARE(m.size(), 1);
    }

    // save() with an empty name returns NameFail and does not write a file
    void saveEmptyNameFails() {
        Item unnamed;
        QCOMPARE(_items.save(unnamed), Items::SaveResult::NameFail);
        QCOMPARE(_items.map().size(), 1);
    }

    // insert() updates this instance's in-memory map without touching disk
    void insertInMemoryOnly() {
        Item b;
        b.setName("Beta");
        b.setValue("beta-value");
        _items.insert("Beta", b);

        QCOMPARE(_items.get("Beta").name(), u"Beta"_s);
        QCOMPARE(_items.map().size(), 2);

        // A fresh instance loaded from disk must not see Beta (never saved)
        Items fresh;
        QVERIFY(fresh.get("Beta").name().isEmpty());
        QCOMPARE(fresh.map().size(), 1);
    }

    void isEmpty() {
        Item b;
        b.setName("Beta");
        b.setValue("beta-value");
        QVERIFY(!b.isEmpty());

        Item c;
        QVERIFY(c.isEmpty());
    }

    // remove() hides an item from this instance without deleting the disk file
    void removeHidesFromInstance() {
        // Save Beta so it exists on disk, then remove it from _items
        Item b;
        b.setName("Beta");
        b.setValue("beta-value");
        _items.save(b);
        QCOMPARE(_items.map().size(), 2);

        _items.remove("Beta");
        QVERIFY(_items.get("Beta").name().isEmpty());
        QCOMPARE(_items.map().size(), 1);

        // The file is still on disk — a fresh instance will find it
        Items fresh;
        QCOMPARE(fresh.get("Beta").name(), u"Beta"_s);
    }

    // saveAll() writes modified items, skips unmodified ones, and
    // replaces this instance's in-memory map with the given map
    void saveAll() {
        // Start from what's on disk (Alpha + Beta)
        Items items;
        XmlDirLister<Item>::Map m = items.map();
        QCOMPARE(m.size(), 2);

        Item g;
        g.setName("Gamma");
        g.setValue("gamma-value");
        m["Gamma"] = g; // modified() == true

        QCOMPARE(items.saveAll(m), Items::SaveResult::SaveOk);

        // This instance's map reflects the new state
        const auto result = items.map();
        QCOMPARE(result.size(), 3);
        QVERIFY(result.contains("Gamma"));

        // A fresh instance loads from disk and sees all three
        Items fresh;
        QCOMPARE(fresh.map().size(), 3);
        QCOMPARE(fresh.get("Gamma").value(), u"gamma-value"_s);
    }

    // saveAll() with no modified items does not change the disk but still
    // updates this instance's in-memory map to the given map
    void saveAllSkipsUnmodified() {
        // Load from disk — parseXml sets modified() = false for all items
        Items items;
        const XmlDirLister<Item>::Map m = items.map();
        QCOMPARE(m.size(), 3);

        // None of the loaded items are modified; saveAll should be a no-op on disk
        QCOMPARE(items.saveAll(m), Items::SaveResult::SaveOk);

        // A fresh instance must still see exactly the same count
        Items fresh;
        QCOMPARE(fresh.map().size(), 3);
    }

    // saveAll() with a subset deletes files for removed items — a fresh
    // instance must not see them either
    void saveAllSubsetDeletesFiles() {
        Items items;
        XmlDirLister<Item>::Map m = items.map();
        QCOMPARE(m.size(), 3);

        m.remove("Gamma");
        QCOMPARE(items.saveAll(m), Items::SaveResult::SaveOk);

        // This instance now reports only 2
        QCOMPARE(items.map().size(), 2);
        QVERIFY(!items.map().contains("Gamma"));

        // Fresh instance loads from disk and must not find the deleted file
        Items fresh;
        QCOMPARE(fresh.map().size(), 2);
        QVERIFY(!fresh.map().contains("Gamma"));
    }

    // Two listers load the same item. The first one saves, the second one has a
    // stale copy and must not overwrite the newer file.
    void staleSaveConflicts() {
        Items first;
        Items second;
        Item a1 = first.get("Alpha");
        Item a2 = second.get("Alpha");
        QCOMPARE(a2.name(), u"Alpha"_s);

        a1.setValue("first-value");
        QCOMPARE(first.save(a1), Items::SaveResult::SaveOk);

        a2.setValue("second-value");
        QCOMPARE(second.save(a2), Items::SaveResult::Conflict);

        Items fresh;
        QCOMPARE(fresh.get("Alpha").value(), u"first-value"_s);

        // the first lister knows the current state and can save again
        a1.setValue("alpha-value");
        QCOMPARE(first.save(a1), Items::SaveResult::SaveOk);
    }

    // a new item must not overwrite a file that someone else created meanwhile
    void newItemConflicts() {
        Items first;
        Items second;
        QCOMPARE(first.map().size(), second.map().size());

        Item d;
        d.setName("Delta");
        d.setValue("first");
        QCOMPARE(first.save(d), Items::SaveResult::SaveOk);

        d.setValue("second");
        QCOMPARE(second.save(d), Items::SaveResult::Conflict);
        QCOMPARE(Items().get("Delta").value(), u"first"_s);
    }

    // modify() works on the version on disk, not on the stale copy of the lister
    void modifyReadsFromDisk() {
        Items stale;
        QCOMPARE(stale.get("Alpha").value(), u"alpha-value"_s);

        Items other;
        Item a = other.get("Alpha");
        a.setValue("v1");
        QCOMPARE(other.save(a), Items::SaveResult::SaveOk);

        Item result;
        const auto res = stale.modify("Alpha", [](Item &i) {
            i.setValue(i.value() + "+v2");
            return true;
        }, &result);
        QCOMPARE(res, Items::SaveResult::SaveOk);
        QCOMPARE(result.value(), u"v1+v2"_s);
        QCOMPARE(stale.get("Alpha").value(), u"v1+v2"_s);
        QCOMPARE(Items().get("Alpha").value(), u"v1+v2"_s);

        // after modify, the lister is up to date and can save
        a = stale.get("Alpha");
        a.setValue("alpha-value");
        QCOMPARE(stale.save(a), Items::SaveResult::SaveOk);
    }

    // if the function refuses to change the item, nothing is written and the
    // current version from disk is returned, not the partly changed one
    void modifyUnchanged() {
        Items stale;
        QCOMPARE(stale.get("Alpha").value(), u"alpha-value"_s);

        Items other;
        Item a = other.get("Alpha");
        a.setValue("from-other");
        QCOMPARE(other.save(a), Items::SaveResult::SaveOk);

        Item result;
        const auto res = stale.modify("Alpha", [](Item &i) {
            i.setValue("partly-changed");
            return false;
        }, &result);
        QCOMPARE(res, Items::SaveResult::Unchanged);
        QCOMPARE(result.value(), u"from-other"_s);
        QCOMPARE(Items().get("Alpha").value(), u"from-other"_s);

        // the lister has picked up the version from disk and can save again
        QCOMPARE(stale.get("Alpha").value(), u"from-other"_s);
        a = stale.get("Alpha");
        a.setValue("alpha-value");
        QCOMPARE(stale.save(a), Items::SaveResult::SaveOk);
    }

    // a file locked by somebody else can not be written
    void lockedFileIsNotWritten() {
        const QString file = DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::Tests) + "/Alpha.xml";
        QLockFile other(LocalFileLockBackend::lockFilePath(file));
        QVERIFY(other.tryLock(0));

        Items items;
        Item a = items.get("Alpha");
        a.setValue("locked");
        QCOMPARE(items.save(a), Items::SaveResult::Locked);
        other.unlock();

        QCOMPARE(items.save(a), Items::SaveResult::SaveOk);
        QCOMPARE(Items().get("Alpha").value(), u"locked"_s);
    }

    // A dialog loads the items, another user changes and creates items, then the
    // dialog saves with the same lister: the changed item is reported as conflict
    // and not overwritten, the newly created item is not deleted.
    void saveAllKeepsChangesOfOthers() {
        Items dialog;
        XmlDirLister<Item>::Map m = dialog.map();
        QVERIFY(m.contains("Alpha"));
        QVERIFY(!m.contains("Epsilon"));

        Items other;
        Item a = other.get("Alpha");
        a.setValue("from-other");
        QCOMPARE(other.save(a), Items::SaveResult::SaveOk);
        Item e;
        e.setName("Epsilon");
        e.setValue("created-by-other");
        QCOMPARE(other.save(e), Items::SaveResult::SaveOk);

        // the dialog changes Alpha based on its outdated copy
        m["Alpha"].setValue("from-dialog");
        QCOMPARE(dialog.saveAll(m), Items::SaveResult::Conflict);

        Items fresh;
        QCOMPARE(fresh.get("Alpha").value(), u"from-other"_s);
        QCOMPARE(fresh.get("Epsilon").value(), u"created-by-other"_s);

        // cleanup for the following tests
        a = fresh.get("Alpha");
        a.setValue("alpha-value");
        QCOMPARE(fresh.save(a), Items::SaveResult::SaveOk);
        XmlDirLister<Item>::Map fm = fresh.map();
        fm.remove("Epsilon");
        QCOMPARE(fresh.saveAll(fm), Items::SaveResult::SaveOk);
    }

    // after a conflict, the lister keeps the version it loaded for the refused item,
    // not the unsaved one. A deleted item whose removal was refused stays known.
    void saveAllConflictKeepsLoadedVersion() {
        Items dialog;
        XmlDirLister<Item>::Map m = dialog.map();
        QVERIFY(m.contains("Alpha"));
        QVERIFY(m.contains("Beta"));

        Items other;
        Item a = other.get("Alpha");
        a.setValue("alpha-other");
        QCOMPARE(other.save(a), Items::SaveResult::SaveOk);
        Item b = other.get("Beta");
        b.setValue("beta-other");
        QCOMPARE(other.save(b), Items::SaveResult::SaveOk);

        m["Alpha"].setValue("alpha-dialog");
        m.remove("Beta");
        QCOMPARE(dialog.saveAll(m), Items::SaveResult::Conflict);

        QCOMPARE(dialog.get("Alpha").value(), u"alpha-value"_s);
        QVERIFY(dialog.map().contains("Beta"));
        // a second attempt is still refused
        QCOMPARE(dialog.saveAll(m), Items::SaveResult::Conflict);

        Items fresh;
        QCOMPARE(fresh.get("Alpha").value(), u"alpha-other"_s);
        QCOMPARE(fresh.get("Beta").value(), u"beta-other"_s);

        // cleanup
        a = fresh.get("Alpha");
        a.setValue("alpha-value");
        QCOMPARE(fresh.save(a), Items::SaveResult::SaveOk);
        b = fresh.get("Beta");
        b.setValue("beta-value");
        QCOMPARE(fresh.save(b), Items::SaveResult::SaveOk);
    }

    // a file that was loaded and then removed by others is not recreated from the cache
    void removedFileConflicts() {
        Items first;
        Item z;
        z.setName("Zeta");
        z.setValue("1");
        QCOMPARE(first.save(z), Items::SaveResult::SaveOk);

        Items stale;
        XmlDirLister<Item>::Map m = stale.map();
        QVERIFY(m.contains("Zeta"));

        XmlDirLister<Item>::Map fm = first.map();
        fm.remove("Zeta");
        QCOMPARE(first.saveAll(fm), Items::SaveResult::SaveOk);

        const auto change = [](Item &i) { i.setValue("2"); return true; };
        QCOMPARE(stale.modify("Zeta", change), Items::SaveResult::Conflict);
        z.setValue("2");
        QCOMPARE(stale.save(z), Items::SaveResult::Conflict);
        QVERIFY(!Items().map().contains("Zeta"));

        // removing it as well is no conflict, and then it can be created again
        m.remove("Zeta");
        QCOMPARE(stale.saveAll(m), Items::SaveResult::SaveOk);
        QCOMPARE(stale.save(z), Items::SaveResult::SaveOk);
        QCOMPARE(stale.saveAll(m), Items::SaveResult::SaveOk);
    }

    // the lock backend can be replaced, ie. by one that locks on a WebDAV server
    void customLockBackend() {
        int created{0};
        QString lockedPath;
        XmlFileLock::setBackendFactory([&](const QString &filePath) -> std::unique_ptr<FileLockBackend> {
            created++;
            lockedPath = filePath;
            return std::make_unique<RefusingLockBackend>(filePath);
        });

        Items items;
        Item a = items.get("Alpha");
        a.setValue("refused");
        QCOMPARE(items.save(a), Items::SaveResult::Locked);
        QCOMPARE(created, 1);
        QCOMPARE(XmlFileLock::v2RelativePath(lockedPath), u"tests/Alpha.xml"_s);

        // reset to the default backend
        XmlFileLock::setBackendFactory({});
        QCOMPARE(items.save(a), Items::SaveResult::SaveOk);
        QCOMPARE(created, 1);
        QCOMPARE(Items().get("Alpha").value(), u"refused"_s);
    }

    void v2RelativePath() {
        const QString root = DefaultProvider::self()->kraftV2Dir(DefaultProvider::KraftV2Dir::Root);
        QCOMPARE(XmlFileLock::v2RelativePath(root + "/numbercycles/default.xml"), u"numbercycles/default.xml"_s);
        QVERIFY(XmlFileLock::v2RelativePath("/somewhere/else.xml").isEmpty());
    }

private:
    // a lock backend that always reports the file as locked by someone else
    class RefusingLockBackend : public FileLockBackend {
    public:
        using FileLockBackend::FileLockBackend;
        Result lock(int) override { return Result::LockedByOther; }
        void unlock() override {}
        bool isLocked() const override { return false; }
        QString holder() const override { return u"tester"_s; }
        QString errorString() const override { return u"refused by test backend"_s; }
    };

    QTemporaryDir _dir;
    QString _baseDir;
    Items _items;
};

QTEST_MAIN(T_XmlDirLister)

#include "t_xmldirlister.moc"
