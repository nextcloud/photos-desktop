// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The item that shows the editor's picture (SPEC §7.15): the view model's CPU render or, with Qt Shader Tools and a
// GPU, the live GPU preview; or one of the filter thumbnails.

#pragma once

#include "EditorModel.h"

#include <QImage>
#include <QPointer>
#include <QQuickItem>
#include <QRectF>

#include <memory>

namespace ncp::ui {

/// Shows the editor's picture (or a filter thumbnail when `variant` is set), fitted into the item.
class EditorCanvas : public QQuickItem
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::ui::EditorModel *model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(QString variant READ variant WRITE setVariant NOTIFY variantChanged)
    /// Where the picture is drawn, in item coordinates.
    Q_PROPERTY(QRectF paintedRect READ paintedRect NOTIFY paintedRectChanged)
    /// Fill the item (cropped to it) instead of fitting into it (thumbnails).
    Q_PROPERTY(bool fill READ fill WRITE setFill NOTIFY variantChanged)

public:
    explicit EditorCanvas(QQuickItem *parent = nullptr);
    EditorModel *model() const { return m_model; }
    void setModel(EditorModel *model);
    QString variant() const { return m_variant; }
    void setVariant(const QString &variant);
    bool fill() const { return m_fill; }
    void setFill(bool fill);
    QRectF paintedRect() const { return m_painted; }

Q_SIGNALS:
    void modelChanged();
    void variantChanged();
    void paintedRectChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    void refresh();
    void updatePainted();
    QPointer<EditorModel> m_model;
    QString m_variant;
    bool m_fill = false;
    QImage m_image;
    bool m_dirty = true;
    QRectF m_painted;
    // edit2: GPU preview.
    bool m_gpu = false;
    quint64 m_gpuSourceVersion = 0;
    std::shared_ptr<const edit::EditGpuPlan> m_gpuPlanShown;
};

} // namespace ncp::ui
