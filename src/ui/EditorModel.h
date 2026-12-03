// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The photo editor's state (SPEC §7.15, D5): the recipe being edited with its undo history, the live preview rendered
// on the CPU from the server's 4096 preview at screen resolution (smaller while a slider moves, full when it rests),
// the crop tool's frame, filter thumbnails, Copy/Paste Edits and Done/Cancel. `EditorCanvas` shows its pictures. Ported
// in spirit from photos-apple: PhotosAppUI/Advanced/EditorView.swift (EditorState), EditorPanels.swift.

#pragma once

#include "core/Session.h"
#include "edit/EditRecipe.h"
#include "edit/EditRenderer.h"
#include "edit/EditGpuPlan.h"

#include <QImage>
#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QRectF>
#include <QTimer>

#include <memory>

namespace ncp::ui {

class EditorModel : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(qint64 fileId READ fileId WRITE setFileId NOTIFY fileIdChanged)
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(bool rendering READ rendering NOTIFY renderingChanged)
    /// Grows with every change of the recipe (bindings of values depend on it).
    Q_PROPERTY(int revision READ revision NOTIFY recipeChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(QStringList history READ history NOTIFY historyChanged)
    Q_PROPERTY(int historyIndex READ historyIndex NOTIFY historyChanged)
    /// The recipe differs from the one the editor opened with.
    Q_PROPERTY(bool modified READ modified NOTIFY historyChanged)
    Q_PROPERTY(bool isOriginal READ isOriginal NOTIFY recipeChanged)
    /// The photo's recipe was written by a newer app version; saving replaces it.
    Q_PROPERTY(bool newerFormat READ newerFormat NOTIFY fileIdChanged)
    Q_PROPERTY(bool showOriginal READ showOriginal WRITE setShowOriginal NOTIFY showOriginalChanged)
    Q_PROPERTY(bool cropMode READ cropMode WRITE setCropMode NOTIFY cropModeChanged)
    /// The crop as fractions of the uncropped (straightened, turned, mirrored) picture.
    Q_PROPERTY(QRectF cropRect READ cropRect NOTIFY recipeChanged)
    Q_PROPERTY(QString aspect READ aspect NOTIFY recipeChanged)
    Q_PROPERTY(bool aspectLocked READ aspectLocked WRITE setAspectLocked NOTIFY recipeChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY recipeChanged)
    Q_PROPERTY(bool autoEnhance READ autoEnhance WRITE setAutoEnhance NOTIFY recipeChanged)
    /// Why masks of the recipe have no effect on this PC (empty when there are none or all can be found).
    Q_PROPERTY(QString maskNote READ maskNote NOTIFY recipeChanged)
    /// The canvas's size in device pixels: the preview is rendered for it.
    Q_PROPERTY(QSize viewportSize READ viewportSize WRITE setViewportSize NOTIFY viewportSizeChanged)
    Q_PROPERTY(QStringList filters READ filters CONSTANT)
    /// edit2: the live preview is drawn by the GPU renderer.
    Q_PROPERTY(bool gpuShowing READ gpuShowing NOTIFY gpuChanged)
    // edit2: masks, removed objects, RAW, Live Photo effects, presets (SPEC §7.15).
    /// The recipe's masks: {target, inverted, status} (status: "found", "none", "unavailable", "finding").
    Q_PROPERTY(QVariantList masks READ masks NOTIFY masksChanged)
    Q_PROPERTY(int removalCount READ removalCount NOTIFY recipeChanged)
    Q_PROPERTY(bool isRaw READ isRaw NOTIFY fileIdChanged)
    Q_PROPERTY(bool rawHighlightRecovery READ rawHighlightRecovery WRITE setRawHighlightRecovery NOTIFY recipeChanged)
    Q_PROPERTY(bool isLivePhoto READ isLivePhoto NOTIFY fileIdChanged)
    /// live, loop, bounce or longExposure.
    Q_PROPERTY(QString liveEffect READ liveEffect WRITE setLiveEffect NOTIFY recipeChanged)
    /// The long exposure is being computed from the motion (frames done, 0…1).
    Q_PROPERTY(double liveProgress READ liveProgress NOTIFY liveProgressChanged)

public:
    explicit EditorModel(QObject *parent = nullptr);
    ~EditorModel() override;

    core::Session *session() const { return m_session; }
    void setSession(core::Session *session);
    qint64 fileId() const { return m_fileId; }
    void setFileId(qint64 fileId);
    bool ready() const { return m_full != nullptr; }
    bool rendering() const { return m_running; }
    int revision() const { return m_revision; }
    bool canUndo() const { return m_index > 0; }
    bool canRedo() const { return m_index + 1 < int(m_states.size()); }
    QStringList history() const;
    int historyIndex() const { return m_index; }
    bool modified() const;
    bool isOriginal() const { return m_current.isIdentity(); }
    bool newerFormat() const { return m_newerFormat; }
    bool showOriginal() const { return m_showOriginal; }
    void setShowOriginal(bool value);
    bool cropMode() const { return m_cropMode; }
    void setCropMode(bool value);
    QRectF cropRect() const;
    QString aspect() const { return edit::aspectName(m_current.edits.aspect); }
    bool aspectLocked() const { return m_current.edits.aspectLocked; }
    void setAspectLocked(bool locked);
    QString filter() const { return edit::filterName(m_current.edits.filter); }
    void setFilter(const QString &name);
    bool autoEnhance() const { return m_current.edits.autoEnhance; }
    void setAutoEnhance(bool value);
    QString maskNote() const;
    QSize viewportSize() const { return m_viewport; }
    void setViewportSize(QSize size);
    QStringList filters() const;

    /// What the canvas shows (the edited preview, or the original while comparing).
    QImage displayImage() const;
    /// A filter's thumbnail: the photo as edited with that filter.
    QImage thumbnail(const QString &filter) const
    {
        // edit2: `preset:<id>` is a preset's thumbnail.
        return filter.startsWith(u"preset:") ? m_presetThumbnails.value(filter.mid(7)) : m_thumbnails.value(filter);
    }

    // edit2: the GPU preview (SPEC §7.15). The canvas turns it on when its window can draw it; the model then renders
    // only the source stage on the CPU and gives the canvas a plan per change.
    bool gpuActive() const { return m_gpuActive; }
    void setGpuActive(bool active);
    /// The GPU's source picture (EditGpuPlan::sourceStage as a texture image) and a number that changes with it.
    QImage gpuSource() const { return m_gpuSource; }
    quint64 gpuSourceVersion() const { return m_gpuSourceVersion; }
    std::shared_ptr<const edit::EditGpuPlan> gpuPlan() const { return m_gpuPlan; }
    /// The GPU shows the current recipe (a source is ready, at most four masks, not comparing with the original).
    bool gpuShowing() const;

    /// Adjustments by their recipe names, `straighten`, and `mixer.<range>.<hue|saturation|luminance>`.
    Q_INVOKABLE double value(const QString &name) const;
    /// Changes a value live (no history step until `endChange`).
    Q_INVOKABLE void setValue(const QString &name, double value);
    /// A drag starts: previews are rendered smaller until `endChange`.
    Q_INVOKABLE void beginChange();
    /// A drag ended: one history step named `label` (nothing when nothing changed).
    Q_INVOKABLE void endChange(const QString &label);
    /// Resets one value to "unchanged" as a history step.
    Q_INVOKABLE void resetValue(const QString &name, const QString &label);

    Q_INVOKABLE void rotate(bool clockwise);
    Q_INVOKABLE void flip();
    Q_INVOKABLE void setAspect(const QString &name);
    Q_INVOKABLE void resetGeometry();
    /// Moves a crop handle (0 top left … 7 left, 8 the whole frame) by fractions of the uncropped picture, from the
    /// frame at `beginChange`.
    Q_INVOKABLE void dragCrop(int handle, double dx, double dy);
    /// The uncropped picture's aspect (width / height), for the crop overlay.
    Q_INVOKABLE double uncroppedAspect() const;

    Q_INVOKABLE QVariantList curvePoints(int channel) const;
    Q_INVOKABLE QVariantList curveSamples(int channel, int count) const;
    Q_INVOKABLE int addCurvePoint(int channel, double x, double y);
    Q_INVOKABLE void moveCurvePoint(int channel, int index, double x, double y);
    Q_INVOKABLE void removeCurvePoint(int channel, int index);
    Q_INVOKABLE void resetCurve(int channel);
    Q_INVOKABLE bool mixerBandChanged(int band) const;
    Q_INVOKABLE void resetMixer();
    Q_INVOKABLE void resetAdjustments();

    // edit2: masks (EDIT-FORMAT §4.6). Values of a mask are `mask.<index>.<adjustment>` for value/setValue/resetValue.
    QVariantList masks() const;
    /// Adds a mask of `target` (subject, background, sky, people) with a visible change to start from.
    Q_INVOKABLE void addMask(const QString &target);
    Q_INVOKABLE void removeMask(int index);
    Q_INVOKABLE void setMaskInverted(int index, bool inverted);
    /// This computer can look for masks of `target` at all.
    Q_INVOKABLE bool canFindMask(const QString &target) const;

    // edit2: removed objects (EDIT-FORMAT §4.9): a brush paints a mask, stored as a bitmap ("area") stroke.
    int removalCount() const { return int(m_current.retouch.size()); }
    /// A brush stroke starts at `point` (fractions of the canvas's picture as shown) with a radius in fractions of
    /// the picture's shorter side.
    Q_INVOKABLE void beginRemoval(QPointF point, double radius);
    Q_INVOKABLE void extendRemoval(QPointF point);
    Q_INVOKABLE void endRemoval();
    Q_INVOKABLE void clearRemovals();

    // edit2: RAW development (values `raw.<name>`: exposure, temperature, tint, shadowBoost, noiseReduction,
    // colorNoiseReduction, detail).
    bool isRaw() const;
    bool rawHighlightRecovery() const { return m_current.raw && m_current.raw->highlightRecovery; }
    void setRawHighlightRecovery(bool value);
    /// A RAW setting is set (not the camera's own).
    Q_INVOKABLE bool rawValueSet(const QString &name) const;

    // edit2: Live Photo effects (EDIT-FORMAT §3.2 `live`).
    bool isLivePhoto() const { return m_item.isLivePhoto(); }
    QString liveEffect() const { return m_current.live ? m_current.live->effect : QStringLiteral("live"); }
    void setLiveEffect(const QString &effect);
    double liveProgress() const { return m_liveProgress; }

    // edit2: presets.
    Q_INVOKABLE void applyPreset(const QString &id);
    /// Saves the current look as a preset; returns its id.
    Q_INVOKABLE QString saveLookAsPreset(const QString &name);
    /// A small rendition of the photo with a preset's look (empty until rendered).
    QImage presetThumbnail(const QString &id) const { return m_presetThumbnails.value(id); }
    Q_INVOKABLE void renderPresetThumbnails();

    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void jumpTo(int index);
    /// Every edit removed (a history step; Done then deletes the recipe).
    Q_INVOKABLE void revertToOriginal();
    Q_INVOKABLE void copyEdits();
    Q_INVOKABLE bool canPaste() const;
    Q_INVOKABLE void pasteEdits();
    /// Done: saves the recipe (optimistically) or deletes it when nothing is left.
    Q_INVOKABLE void save();
    Q_INVOKABLE QString recipeJson() const { return QString::fromUtf8(m_current.toJson()); }

Q_SIGNALS:
    void sessionChanged();
    void fileIdChanged();
    void readyChanged();
    void renderingChanged();
    void recipeChanged();
    void historyChanged();
    void showOriginalChanged();
    void cropModeChanged();
    void viewportSizeChanged();
    void imageChanged();
    void thumbnailsChanged();
    void saved();
    void gpuChanged();
    void masksChanged();
    void liveProgressChanged();
    void presetThumbnailsChanged();

private:
    void load();
    void onPreviewLoaded(const QString &cacheKey, ncp::FileId fileId, int bucket);
    void setBase(const QImage &image);
    void rebuildProxies();
    void changed(bool commitLabelled = false);
    void commit(const QString &label);
    void scheduleRender();
    void startRender(bool draft);
    void renderThumbnails();
    QSize uncroppedSize() const;
    void updateGpu();
    void startGpuSource();
    void findMasks();
    void startLongExposure();
    void dropLongExposure(); // testdata
    QPointF sourcePoint(QPointF shown) const;

    QPointer<core::Session> m_session;
    qint64 m_fileId = 0;
    MediaItem m_item;
    bool m_newerFormat = false;
    QMetaObject::Connection m_loadedConnection;
    int m_baseBucket = 0;
    QImage m_base;
    /// The preview for the canvas (screen resolution) and the small one while dragging, removed objects filled in.
    std::shared_ptr<const edit::FloatImage> m_full;
    std::shared_ptr<const edit::FloatImage> m_draft;
    std::shared_ptr<const edit::FloatImage> m_thumbBase;
    QImage m_original;
    QImage m_display;
    QHash<QString, QImage> m_thumbnails;
    edit::EditRecipe m_opened;
    edit::EditRecipe m_current;
    edit::EditRecipe m_atBegin;
    std::vector<edit::EditRecipe> m_states;
    QStringList m_labels;
    int m_index = 0;
    int m_revision = 0;
    bool m_dragging = false;
    bool m_showOriginal = false;
    bool m_cropMode = false;
    QSize m_viewport{1600, 1200};
    QTimer m_idle;
    QTimer m_thumbTimer;
    bool m_running = false;
    bool m_pending = false;
    bool m_pendingDraft = false;
    quint64 m_generation = 0;
    quint64 m_proxyGeneration = 0;
    // edit2: GPU preview.
    bool m_gpuActive = false;
    QImage m_gpuSource;
    quint64 m_gpuSourceVersion = 0;
    edit::EditRecipe m_gpuSourceRecipe;
    bool m_gpuSourceRunning = false;
    bool m_gpuSourcePending = false;
    std::shared_ptr<const edit::EditGpuPlan> m_gpuPlan;
    std::shared_ptr<edit::MaskProvider> m_gpuMasks;
    // edit2: masks found on this photo (by target name) and the brush stroke being painted.
    QHash<QString, QString> m_maskStatus;
    quint64 m_maskGeneration = 0;
    std::vector<edit::CurvePoint> m_removalPoints;
    double m_removalRadius = 0;
    // edit2: the long-exposure still (averaged motion frames) and its progress.
    QImage m_longExposure;
    double m_liveProgress = 0;
    QPointer<QObject> m_liveFrames;
    QMetaObject::Connection m_originalConnection;
    QHash<QString, QImage> m_presetThumbnails;
};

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
