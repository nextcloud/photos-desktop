// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The collage and card editor (Apple §15.8.3, Apple §15.8.3): 1–12 photos (from a selection, an album or a memory,
// chosen by CollagePicker when there are more), the four layouts, four themes, four formats, the desktop's spacing,
// corner radius and background colour, title and subtitle; swap, remove, shuffle. The preview and the export are
// drawn by the same code (QPainter); the export is a JPEG or PNG (3000 px on the long edge) saved to a folder or
// uploaded into the account's upload folder as "Collage <date time>.jpg".

#pragma once

#include "core/Session.h"
#include "domain/CollageLayout.h"
#include "SessionBound.h"

#include <QColor>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QPainter>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariant>

namespace ncp::ui {

class CollageModel : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    /// The photos in their order (file ids); more than 12 are narrowed down by the picker.
    Q_PROPERTY(QVariantList fileIds READ fileIds WRITE setFileIds NOTIFY layoutChanged)
    Q_PROPERTY(QString style READ style WRITE setStyle NOTIFY layoutChanged)
    /// square, portrait (4:5), landscape (3:2), story (9:16).
    Q_PROPERTY(QString format READ format WRITE setFormat NOTIFY layoutChanged)
    /// classic, night, paper, ocean.
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY layoutChanged)
    /// Space between photos, in % of the short side (the margin follows it).
    Q_PROPERTY(double spacing READ spacing WRITE setSpacing NOTIFY layoutChanged)
    /// Corner radius of the photos, in % of the short side.
    Q_PROPERTY(double cornerRadius READ cornerRadius WRITE setCornerRadius NOTIFY layoutChanged)
    Q_PROPERTY(QColor background READ background WRITE setBackground NOTIFY layoutChanged)
    Q_PROPERTY(QString title READ title WRITE setTitle NOTIFY layoutChanged)
    Q_PROPERTY(QString subtitle READ subtitle WRITE setSubtitle NOTIFY layoutChanged)
    /// Canvas width / height.
    Q_PROPERTY(double aspect READ aspect NOTIFY layoutChanged)
    /// [{index, fileId, x, y, w, h, rotation}], the cells in canvas fractions (for picking and highlighting).
    Q_PROPERTY(QVariantList cells READ cells NOTIFY layoutChanged)
    Q_PROPERTY(QString previewSource READ previewSource NOTIFY previewChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY previewChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int maxPhotos READ maxPhotos NOTIFY layoutChanged)
    // create-finish: a one-page PDF at print size, and printing (where Qt Print Support is there).
    /// "8 × 10 in": the PDF's page for the format.
    Q_PROPERTY(QString printSize READ printSize NOTIFY layoutChanged)
    Q_PROPERTY(bool canPrint READ canPrint CONSTANT)

public:
    explicit CollageModel(QObject *parent = nullptr);
    ~CollageModel() override;

    QVariantList fileIds() const;
    void setFileIds(const QVariantList &ids);
    QString style() const { return domain::collageStyleName(m_style); }
    void setStyle(const QString &style);
    QString format() const { return m_format; }
    void setFormat(const QString &format);
    QString theme() const { return m_theme; }
    void setTheme(const QString &theme);
    double spacing() const { return m_spacing; }
    void setSpacing(double value);
    double cornerRadius() const { return m_cornerRadius; }
    void setCornerRadius(double value);
    QColor background() const { return m_background; }
    void setBackground(const QColor &color);
    QString title() const { return m_title; }
    void setTitle(const QString &title);
    QString subtitle() const { return m_subtitle; }
    void setSubtitle(const QString &subtitle);
    double aspect() const;
    QVariantList cells() const { return m_cells; }
    QString previewSource() const { return m_previewSource; }
    bool loading() const { return m_loading; }
    bool busy() const { return m_busy; }
    int maxPhotos() const { return domain::collageMaxPhotos(m_style); }
    QString printSize() const;
    static bool canPrint();

    /// Starts from a memory or album: up to 6 photos chosen by the picker, with a title and dates.
    Q_INVOKABLE void startFrom(const QVariantList &ids, const QString &title, const QString &subtitle);
    /// The cell under a point of the preview (fractions of the canvas), -1 for none.
    Q_INVOKABLE int cellAt(double x, double y) const;
    Q_INVOKABLE void swap(int first, int second);
    Q_INVOKABLE void removeAt(int index);
    Q_INVOKABLE void shuffle();
    /// Writes the collage into `folderUrl` (a folder) as JPEG or PNG; `exported` reports the file.
    Q_INVOKABLE void exportTo(const QUrl &folderUrl, const QString &imageFormat);
    /// create-finish: writes the collage into `folderUrl` as a one-page PDF of its print size; `exported` reports it.
    Q_INVOKABLE void exportPdf(const QUrl &folderUrl);
    /// create-finish: the system's print dialog, then the collage on the chosen paper (as large as fits, centred).
    Q_INVOKABLE void print();
    /// Uploads the JPEG into the account's upload folder; `uploaded` reports the path.
    Q_INVOKABLE void saveToNextcloud();
    /// The rendered collage at a size (for tests and automation): saved to a local file, true on success.
    Q_INVOKABLE bool renderToFile(const QString &path, int longEdge = 3000);

    /// Canvas size in layout points for a format.
    static QSizeF canvasFor(const QString &format);
    struct Look
    {
        QColor background;
        QColor text;
        QColor secondary;
        QString fontFamily;
        bool serif = false;
    };
    static Look lookFor(const QString &theme);

    struct RenderInput
    {
        domain::CollageArrangement layout;
        QHash<qint64, QImage> images;
        QList<qint64> order;
        Look look;
        QColor background;
        double cornerRadius = 0; // canvas points
        QString title;
        QString subtitle;
    };
    /// Draws a collage at `longEdge` pixels (thread-safe; pure function of its input).
    static QImage render(const RenderInput &input, int longEdge);
    /// Draws a collage into `target` of a painter (background, photos, title); the image, the PDF and the printer use it.
    static void paint(QPainter &painter, const RenderInput &input, const QRectF &target);
    /// create-finish: the collage as a PDF page of its format's print size (thread-safe).
    static bool writePdf(const QString &path, const RenderInput &input, const QString &format, const QString &title);

Q_SIGNALS:
    void sessionChanged();
    void layoutChanged();
    void previewChanged();
    void busyChanged();
    void exported(const QString &path);
    void uploaded(const QString &path);
    void failed(const QString &message);

private:
    void relayout();
    void schedulePreview();
    void renderPreview();
    void loadImages();
    RenderInput input() const;
    QString fileName(const QString &extension) const;

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionAssigned() override;
    void sessionBound() override;
    QList<qint64> m_ids;
    QHash<qint64, double> m_aspects;
    QHash<qint64, QImage> m_images;
    domain::CollageStyle m_style = domain::CollageStyle::Grid;
    QString m_format = QStringLiteral("square");
    QString m_theme = QStringLiteral("classic");
    double m_spacing = 1.5;
    double m_cornerRadius = 0;
    QColor m_background = QColor(u"#ffffff");
    QString m_title;
    QString m_subtitle;
    quint64 m_seed = 0;
    domain::CollageArrangement m_layout;
    QVariantList m_cells;
    QString m_previewSource;
    bool m_loading = false;
    bool m_busy = false;
    QTimer m_previewTimer;
    quint64 m_renderGeneration = 0;
};

} // namespace ncp::ui
