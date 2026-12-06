// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// View models against a real session (not started: no network) and its account database: the grid's MediaModel with
// its filters and how it follows the index, AlbumModel and PlaceModel, the search screen's SearchModel with a smart
// album saved from it, and the grid's badges.

#include "core/Session.h"
#include "ui/AlbumModel.h"
#include "ui/MediaModel.h"
#include "ui/PhotoGrid.h"
#include "ui/PhotoGridBadges.h"
#include "ui/PlaceModel.h"
#include "ui/PreviewUrl.h"
#include "ui/SearchModel.h"
#include "ui/SessionBound.h"
#include "ui/SmartAlbumModel.h"

#include <QQuickWindow>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

using namespace ncp;
using namespace Qt::StringLiterals;

static MediaItem item(FileId id, const QString &path, double time, MediaKind kind = MediaKind::Image)
{
    MediaItem m;
    m.fileId = id;
    m.path = path;
    m.name = path.section(u'/', -1);
    m.mimeType = kind == MediaKind::Video ? u"video/mp4"_s : u"image/jpeg"_s;
    m.kind = kind;
    m.etag = u"e"_s + QString::number(id);
    m.capturedAt = time;
    m.modifiedAt = time;
    m.uploadedAt = time;
    m.permissions.raw = u"RGDNVW"_s;
    return m;
}

/// A view model as `ui::SessionBound` wants it, noting what is called when.
class BoundProbe : public QObject, public ui::SessionBound
{
    Q_OBJECT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
public:
    QStringList calls;
    QList<core::Session *> seen;

Q_SIGNALS:
    void sessionChanged();

private:
    void note(const QString &what)
    {
        calls.append(what);
        seen.append(session());
    }
    void emitSessionChanged() override
    {
        note(u"signal"_s);
        Q_EMIT sessionChanged();
    }
    void sessionAboutToChange() override { note(u"aboutToChange"_s); }
    void sessionAssigned() override { note(u"assigned"_s); }
    void sessionBound() override { note(u"bound"_s); }
};

class TestUiModels : public QObject
{
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<core::Session> m_session;

    static QList<qint64> ids(const ui::MediaModel &model)
    {
        QList<qint64> result;
        for (int i = 0; i < model.count(); ++i)
            result.append(model.fileIdAt(i));
        return result;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"ncp-test"_s);
        QCoreApplication::setApplicationName(u"test_ui_models"_s);
    }
    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        Account account;
        account.serverUrl = u"http://127.0.0.1:9"_s; // nothing is asked: the session is not started
        account.userId = account.loginName = u"alice"_s;
        m_session =
            std::make_unique<core::Session>(account, u"x"_s, m_dir->filePath(u"data"_s), m_dir->filePath(u"cache"_s));
        auto lisbon = item(1, u"/Photos/a.jpg"_s, 1000);
        lisbon.place = u"Lisbon"_s;
        lisbon.isFavorite = true;
        auto rome = item(2, u"/Photos/b.jpg"_s, 2000);
        rome.place = u"Rome"_s;
        auto video = item(3, u"/Photos/c.mp4"_s, 3000, MediaKind::Video);
        video.place = u"Lisbon"_s;
        video.duration = 12;
        auto archived = item(4, u"/.archive/d.jpg"_s, 4000);
        archived.isArchived = true;
        m_session->store().upsert({lisbon, rome, video, archived});
    }
    void cleanup()
    {
        m_session->shutdown();
        m_session.reset();
        m_dir.reset();
    }

    void sessionBoundSwitchesInOrder()
    {
        BoundProbe probe;
        QSignalSpy changed(&probe, &BoundProbe::sessionChanged);
        QVERIFY(!probe.session());
        probe.setSession(nullptr); // the same: nothing
        QVERIFY(probe.calls.isEmpty());
        probe.setSession(m_session.get());
        QCOMPARE(probe.calls, (QStringList{u"aboutToChange"_s, u"assigned"_s, u"signal"_s, u"bound"_s}));
        // The previous session until the pointer is set, the new one from then on.
        QCOMPARE(probe.seen, (QList<core::Session *>{nullptr, m_session.get(), m_session.get(), m_session.get()}));
        QCOMPARE(changed.count(), 1);
        probe.setSession(m_session.get());
        QCOMPARE(changed.count(), 1);
        // As QML sets it.
        QVERIFY(probe.setProperty("session", QVariant::fromValue<core::Session *>(nullptr)));
        QCOMPARE(changed.count(), 2);
        QCOMPARE(probe.property("session").value<core::Session *>(), nullptr);
        QCOMPARE(probe.seen.value(4), m_session.get());
        // A session that goes away is not left dangling.
        probe.setSession(m_session.get());
        m_session->shutdown();
        m_session.reset();
        QVERIFY(!probe.session());
        init(); // for cleanup()
    }

    void mediaModelTimeline()
    {
        ui::MediaModel model;
        QVERIFY(!model.loaded());
        QCOMPARE(model.rowCount(), 0);
        QSignalSpy replaced(&model, &ui::MediaModel::itemsReplaced);
        model.setSession(m_session.get());
        QTRY_VERIFY(model.loaded());
        // Newest first; the archived photo is not in the timeline.
        QCOMPARE(ids(model), (QList<qint64>{3, 2, 1}));
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(model.photoCount(), 2);
        QCOMPARE(model.videoCount(), 1);
        QVERIFY(replaced.count() >= 1);
        // Roles as QML reads them.
        const auto roles = model.roleNames();
        QCOMPARE(roles.value(ui::MediaModel::FileIdRole), QByteArray("fileId"));
        QCOMPARE(model.data(model.index(0), ui::MediaModel::FileIdRole).toLongLong(), 3);
        QCOMPARE(model.data(model.index(0), ui::MediaModel::IsVideoRole).toBool(), true);
        QCOMPARE(model.data(model.index(2), ui::MediaModel::IsFavoriteRole).toBool(), true);
        QCOMPARE(model.data(model.index(1), ui::MediaModel::EtagRole).toString(), u"e2"_s);
        QVERIFY(!model.data(model.index(7), ui::MediaModel::FileIdRole).isValid());
        // Lookups.
        QCOMPARE(model.indexOf(2), 1);
        QCOMPARE(model.indexOf(99), -1);
        QCOMPARE(model.fileIds({0, 2}), (QVariantList{qint64(3), qint64(1)}));
        QCOMPARE(model.get(1).value(u"fileId"_s).toLongLong(), 2);
        QVERIFY(model.get(9).isEmpty());
        const QUrl preview(model.previewSource(1, 256));
        QCOMPARE(preview.scheme(), u"image"_s);
        QCOMPARE(preview.host(), u"photos"_s);
        QCOMPARE(preview.path(), u"/2/256"_s);
        QCOMPARE(QUrlQuery(preview).queryItemValue(u"etag"_s), u"e2"_s);
    }

    void mediaModelFiltersAndFollowsTheIndex()
    {
        ui::MediaModel model;
        model.setSession(m_session.get());
        QTRY_VERIFY(model.loaded());
        QSignalSpy filterChanged(&model, &ui::MediaModel::filterChanged);
        model.setKind(u"videos"_s);
        QCOMPARE(filterChanged.count(), 1);
        model.setKind(u"videos"_s); // no change
        QCOMPARE(filterChanged.count(), 1);
        QTRY_COMPARE(ids(model), (QList<qint64>{3}));
        model.setKind(u"all"_s);
        model.setFavoritesOnly(true);
        QTRY_COMPARE(ids(model), (QList<qint64>{1}));
        // A favourite made elsewhere shows without asking: the model follows the database's changes.
        m_session->setFavorite({qint64(2)}, true);
        QTRY_COMPARE(ids(model), (QList<qint64>{2, 1}));
        model.setFavoritesOnly(false);
        // The archive, and deleting from the index.
        model.setSource(u"archive"_s);
        QTRY_COMPARE(ids(model), (QList<qint64>{4}));
        model.setSource(u"timeline"_s);
        QTRY_COMPARE(model.count(), 3);
        m_session->store().removeItems({3});
        QTRY_COMPARE(ids(model), (QList<qint64>{2, 1}));
        // Ids in the key's order ("Show Similar").
        model.setSource(u"ids"_s);
        model.setKeepOrder(true);
        model.setKey(u"1,2"_s);
        QTRY_COMPARE(ids(model), (QList<qint64>{1, 2}));
        QCOMPARE(model.filter().ids, (QList<FileId>{1, 2}));
    }

    void albumAndPlaceModels()
    {
        ui::AlbumModel albums;
        albums.setSession(m_session.get());
        QTest::qWait(50);
        QCOMPARE(albums.rowCount(), 0);
        const QString id = m_session->createAlbum(u"Trip"_s);
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE(albums.rowCount(), 1);
        QCOMPARE(albums.get(0).value(u"albumId"_s).toString(), id);
        QCOMPARE(albums.get(0).value(u"title"_s).toString(), u"Trip"_s);
        m_session->addToAlbum(id, {qint64(1), qint64(2)});
        QTRY_COMPARE(albums.data(albums.index(0), ui::AlbumModel::ItemCountRole).toInt(), 2);
        // The album's photos in the grid model.
        ui::MediaModel media;
        media.setSource(u"album"_s);
        media.setKey(id);
        media.setSession(m_session.get());
        QTRY_COMPARE(media.count(), 2);
        m_session->deleteAlbum(id);
        QTRY_COMPARE(albums.rowCount(), 0);

        ui::PlaceModel places;
        places.setSession(m_session.get());
        m_session->store().replacePlaces({Place{u"Lisbon"_s, u"PT"_s, 2, {}}, Place{u"Rome"_s, u"IT"_s, 1, {}}});
        QTRY_COMPARE(places.rowCount(), 2);
    }

    void searchModel()
    {
        ui::SearchModel search;
        QSignalSpy suggestionsChanged(&search, &ui::SearchModel::suggestionsChanged);
        search.setSession(m_session.get());
        QVERIFY(!search.hasQuery());
        // The vocabulary (places, …) is read off the GUI thread.
        QTRY_VERIFY(suggestionsChanged.count() >= 1);
        search.setText(u"lis"_s);
        QVERIFY(search.hasQuery());
        auto suggested = [&] {
            for (const auto &entry : search.suggestions()) {
                if (entry.toMap().value(u"label"_s).toString() == u"Lisbon")
                    return true;
            }
            return false;
        };
        QTRY_VERIFY(suggested());
        int index = -1;
        const auto suggestions = search.suggestions();
        for (int i = 0; i < suggestions.size(); ++i) {
            if (suggestions[i].toMap().value(u"label"_s).toString() == u"Lisbon")
                index = i;
        }
        QSignalSpy consumed(&search, &ui::SearchModel::textConsumed);
        QSignalSpy chipsChanged(&search, &ui::SearchModel::chipsChanged);
        search.addSuggestion(index);
        QCOMPARE(consumed.count(), 1);
        QCOMPARE(chipsChanged.count(), 1);
        QCOMPARE(search.chips().size(), 1);
        QCOMPARE(search.chips().first().toMap().value(u"label"_s).toString(), u"Lisbon"_s);
        QCOMPARE(search.filters().size(), 1);
        QVERIFY(search.hasQuery());
        QCOMPARE(search.suggestedName(), u"Lisbon"_s);
        // A chip is not suggested again.
        search.setText(u"lis"_s);
        QVERIFY(!suggested());
        search.setText(QString());

        // The grid shows the query's photos.
        ui::MediaModel media;
        media.setSource(u"query"_s);
        media.setKey(search.queryKey());
        media.setSession(m_session.get());
        QTRY_COMPARE(ids(media), (QList<qint64>{3, 1}));

        // Saved as a smart album on this device.
        ui::SmartAlbumModel smart;
        smart.setSession(m_session.get());
        const QString id = search.saveSmartAlbum(u"Lisbon"_s);
        QVERIFY(!id.isEmpty());
        QTRY_COMPARE(smart.rowCount(), 1);
        const auto saved = smart.get(id);
        QCOMPARE(saved.value(u"name"_s).toString(), u"Lisbon"_s);
        // Its chips come back into a search.
        ui::SearchModel again;
        again.setSession(m_session.get());
        again.setFiltersJson(saved.value(u"filtersJson"_s).toString());
        QCOMPARE(again.chips().size(), 1);
        QCOMPARE(again.queryKey(), search.queryKey());

        search.removeChip(0);
        QVERIFY(!search.hasQuery());
        search.removeChip(5); // out of range: nothing
        again.clear();
        QVERIFY(again.chips().isEmpty());
        smart.remove(id);
        QTRY_COMPARE(smart.rowCount(), 0);
    }

    void photoGridDrawsWithTheSoftwareRenderer()
    {
        // The software scene graph (the offscreen platform this test runs on, a PC without a GPU) reads a node the
        // moment it is added: the grid's image nodes were added before they had their texture, and the first frame
        // with a section header crashed (the app's --self-test with an account, too).
        QQuickWindow window;
        if (window.rendererInterface()->graphicsApi() != QSGRendererInterface::Software)
            QSKIP("not the software renderer");
        window.resize(640, 480);
        ui::MediaModel model;
        model.setSession(m_session.get());
        QTRY_VERIFY(model.loaded());
        auto *grid = new ui::PhotoGrid(window.contentItem());
        grid->setSize(QSizeF(640, 480));
        grid->setSectionHeaders(true);
        grid->setModel(&model);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        // Headers (text pictures) and placeholders are drawn; a frame is rendered.
        const QImage frame = window.grabWindow();
        QVERIFY(!frame.isNull());
        QVERIFY(grid->contentHeight() > 0);
        // And again after the rows changed (nodes are reused or dropped).
        m_session->store().removeItems({3});
        QTRY_COMPARE(model.count(), 2);
        QVERIFY(!window.grabWindow().isNull());
        delete grid;
    }

    void photoGridAtItsTopStaysThereOnAWidthChange()
    {
        // A new width lays the grid out anew and keeps the photo in the middle of the view where it was. At the very
        // top that asked for a scroll of a few pixels, which cut off the first date header.
        std::vector<MediaItem> many;
        for (int i = 0; i < 400; ++i)
            many.push_back(item(100 + i, u"/Photos/m%1.jpg"_s.arg(i), 10'000 + i * 86'400.0));
        m_session->store().upsert(many);
        ui::MediaModel model;
        model.setSession(m_session.get());
        QTRY_COMPARE(model.count(), 403);
        ui::PhotoGrid grid;
        grid.setSize(QSizeF(640, 480));
        grid.setSectionHeaders(true);
        grid.setTopMargin(120);
        grid.setModel(&model);
        QVERIFY(grid.contentHeight() > 2000);
        QSignalSpy scrolls(&grid, &ui::PhotoGrid::scrollRequested);
        QSignalSpy layouts(&grid, &ui::PhotoGrid::layoutChanged);
        // At the top, and with only the room above the grid (the memories strip) scrolled: no scroll is asked for.
        for (const double y : {0.0, 60.0, 120.0}) {
            grid.setContentY(y);
            for (const double width : {655.0, 801.0, 640.0}) {
                grid.setWidth(width);
                QCOMPARE(scrolls.count(), 0);
            }
        }
        QVERIFY(layouts.count() >= 9);
        // Scrolled into the grid: the photo in the middle is kept where it was.
        grid.setContentY(1500);
        grid.setWidth(801);
        QCOMPARE(scrolls.count(), 1);
        QVERIFY(scrolls.first().first().toDouble() > 120);
    }

    void previewUrls()
    {
        const QUrl plain(ui::previewUrl(7, u"abc"_s, 512));
        QCOMPARE(plain.path(), u"/7/512"_s);
        QCOMPARE(QUrlQuery(plain).queryItemValue(u"etag"_s), u"abc"_s);
        QVERIFY(!QUrlQuery(plain).hasQueryItem(u"mime"_s));
        const QUrl full(
            ui::previewUrl(7, u"a b"_s, 256, u"image/heic"_s, u"/photos/x/albums/y/7-a.heic"_s, false, u"r3"_s));
        const QUrlQuery query(full);
        QCOMPARE(query.queryItemValue(u"etag"_s, QUrl::FullyDecoded), u"a b"_s);
        QCOMPARE(query.queryItemValue(u"mime"_s, QUrl::FullyDecoded), u"image/heic"_s);
        QCOMPARE(query.queryItemValue(u"path"_s, QUrl::FullyDecoded), u"/photos/x/albums/y/7-a.heic"_s);
        QCOMPARE(query.queryItemValue(u"nopreview"_s), u"1"_s);
        QCOMPARE(query.queryItemValue(u"edit"_s), u"r3"_s);
    }

    void gridBadges()
    {
        const QColor accent(0, 130, 201);
        for (const auto &name :
             {u"heart"_s, u"check"_s, u"live"_s, u"offline"_s, u"backup-none"_s, u"duration:1:05"_s}) {
            const QImage one = ui::PhotoGridBadges::draw(name, 1.0, accent);
            const QImage two = ui::PhotoGridBadges::draw(name, 2.0, accent);
            QVERIFY2(!one.isNull(), qPrintable(name));
            // Sharp on a high-density screen: twice the pixels, the same size in points.
            QCOMPARE(two.devicePixelRatio(), 2.0);
            QVERIFY(two.width() >= one.width() * 2 - 1);
            // Something is drawn.
            bool any = false;
            for (int y = 0; y < one.height() && !any; ++y) {
                for (int x = 0; x < one.width() && !any; ++x)
                    any = qAlpha(one.pixel(x, y)) > 0;
            }
            QVERIFY2(any, qPrintable(name));
        }
        QVERIFY(ui::PhotoGridBadges::draw(u"no-such-badge"_s, 1.0, accent).isNull());
    }
};

QTEST_MAIN(TestUiModels)
#include "test_ui_models.moc"
