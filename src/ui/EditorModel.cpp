// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "EditorModel.h"

#include "EditLiveFrames.h"
#include "edit/EditLibrary.h"
#include "edit/EditPresets.h"
#include "media/ImagePipeline.h"

#include <QPainter>
#include <QPainterPath>
#include <QQuickWindow>
#include <QSGImageNode>
#include <QtConcurrent/QtConcurrentRun>

#include <cmath>
#include <map>

#ifdef NCP_HAVE_EDIT_GPU
#include "edit/EditGpuNode.h"
#endif

using namespace Qt::StringLiterals;

namespace ncp::ui {

using edit::EditRecipe;
using edit::EditRenderer;
using edit::FloatImage;

namespace {
/// Long edge of the preview while a slider moves.
constexpr int draftEdge = 640;
constexpr int thumbnailEdge = 200;

/// Masks found once per photo on the editor's picture (the picture before any edit): moving sliders never looks again.
class EditorMaskCache : public edit::MaskProvider
{
public:
    std::optional<edit::GrayImage> mask(edit::MaskTarget target, const FloatImage &source) override
    {
        const int key = int(target);
        if (const auto it = m_found.find(key); it != m_found.end())
            return it->second;
        auto found = edit::DefaultMaskProvider::shared()->mask(target, source);
        m_found.emplace(key, found);
        return found;
    }
    bool canFind(edit::MaskTarget target) const override { return edit::DefaultMaskProvider::shared()->canFind(target); }

private:
    std::map<int, std::optional<edit::GrayImage>> m_found;
};

std::shared_ptr<const FloatImage> scaledTo(const FloatImage &image, int edge)
{
    const double scale = std::min(1.0, double(edge) / std::max(image.width, image.height));
    if (scale >= 1)
        return std::make_shared<const FloatImage>(image);
    return std::make_shared<const FloatImage>(
        image.scaled(std::max(1, int(std::round(image.width * scale))), std::max(1, int(std::round(image.height * scale)))));
}
} // namespace

EditorModel::EditorModel(QObject *parent)
    : QObject(parent)
{
    m_idle.setSingleShot(true);
    m_idle.setInterval(220);
    connect(&m_idle, &QTimer::timeout, this, [this] { startRender(false); });
    m_thumbTimer.setSingleShot(true);
    m_thumbTimer.setInterval(450);
    connect(&m_thumbTimer, &QTimer::timeout, this, &EditorModel::renderThumbnails);
}

EditorModel::~EditorModel() = default;

void EditorModel::setSession(core::Session *session)
{
    if (m_session == session)
        return;
    m_session = session;
    Q_EMIT sessionChanged();
    load();
}

void EditorModel::setFileId(qint64 fileId)
{
    if (m_fileId == fileId)
        return;
    m_fileId = fileId;
    load();
    Q_EMIT fileIdChanged();
}

void EditorModel::load()
{
    if (m_loadedConnection)
        disconnect(m_loadedConnection);
    m_base = {};
    m_baseBucket = 0;
    m_full.reset();
    m_gpuSource = {};
    m_gpuPlan.reset();
    if (m_gpuActive)
        m_gpuMasks = std::make_shared<EditorMaskCache>();
    m_draft.reset();
    m_thumbBase.reset();
    m_original = {};
    m_display = {};
    m_thumbnails.clear();
    m_showOriginal = false;
    m_cropMode = false;
    ++m_proxyGeneration;
    if (!m_session || m_fileId <= 0 || !m_session->edits())
        return;
    auto *library = m_session->edits();
    m_item = library->item(m_fileId).value_or(MediaItem());
    m_newerFormat = library->isNewerFormat(m_fileId);
    m_opened = m_newerFormat ? EditRecipe() : library->recipe(m_fileId).value_or(EditRecipe());
    m_current = m_opened;
    m_states = {m_opened};
    m_labels = {m_opened.isIdentity() ? tr("Original") : tr("Opened")};
    m_index = 0;
    ++m_revision;
    Q_EMIT recipeChanged();
    Q_EMIT historyChanged();
    Q_EMIT readyChanged();
    Q_EMIT imageChanged();

    auto *pipeline = m_session->pipeline();
    m_loadedConnection = connect(pipeline, &media::ImagePipeline::loaded, this, &EditorModel::onPreviewLoaded);
    // The 4096 preview (the 1024 one first when it is there already); never the edited rendition.
    for (const int bucket : {1024, 4096}) {
        media::ImageKey key;
        key.fileId = m_fileId;
        key.etag = m_item.etag;
        key.bucket = bucket;
        key.mimeType = m_item.mimeType;
        key.path = m_item.path;
        key.hasPreview = m_item.hasPreview;
        const QImage cached = pipeline->cached(key);
        if (!cached.isNull() && bucket > m_baseBucket) {
            m_baseBucket = bucket;
            m_base = cached;
        } else if (cached.isNull()) {
            pipeline->request(key, 3);
        }
    }
    if (!m_base.isNull())
        rebuildProxies();
}

void EditorModel::onPreviewLoaded(const QString &cacheKey, FileId fileId, int bucket)
{
    if (fileId != m_fileId || cacheKey.isEmpty() || bucket <= m_baseBucket || (bucket != 1024 && bucket != 4096))
        return;
    media::ImageKey key;
    key.fileId = m_fileId;
    key.etag = m_item.etag;
    key.bucket = bucket;
    if (cacheKey != key.cacheKey())
        return;
    const QImage image = m_session ? m_session->pipeline()->cached(key) : QImage();
    if (image.isNull())
        return;
    m_baseBucket = bucket;
    m_base = image;
    rebuildProxies();
}

void EditorModel::rebuildProxies()
{
    if (m_base.isNull())
        return;
    const int edge = std::clamp(std::max(m_viewport.width(), m_viewport.height()), 800, 2560);
    // edit2: a Live Photo's long exposure replaces the still (EDIT-FORMAT §4.1 step 1).
    const QImage base = liveEffect() == u"longExposure" && !m_longExposure.isNull() ? m_longExposure : m_base;
    const auto retouch = m_current.retouch;
    const quint64 generation = ++m_proxyGeneration;
    struct Proxies
    {
        std::shared_ptr<const FloatImage> full, draft, thumb;
        QImage original;
    };
    QtConcurrent::run([base, edge, retouch]() {
        const FloatImage source = FloatImage::fromImage(base);
        auto full = scaledTo(source, edge);
        Proxies proxies;
        proxies.original = full->toImage();
        // Removed objects are filled once; every change renders the rest.
        if (!retouch.empty()) {
            FloatImage filled = *full;
            EditRenderer::applyRetouch(filled, retouch);
            full = std::make_shared<const FloatImage>(std::move(filled));
        }
        proxies.full = full;
        proxies.draft = scaledTo(*full, draftEdge);
        proxies.thumb = scaledTo(*full, thumbnailEdge);
        return proxies;
    }).then(this, [this, generation](const Proxies &proxies) {
        if (generation != m_proxyGeneration)
            return;
        const bool wasReady = ready();
        m_full = proxies.full;
        m_draft = proxies.draft;
        // edit2: a new picture for the GPU preview, its masks found again.
        m_gpuSource = {};
        if (m_gpuActive)
            m_gpuMasks = std::make_shared<EditorMaskCache>();
        m_thumbBase = proxies.thumb;
        m_original = proxies.original;
        if (!wasReady)
            Q_EMIT readyChanged();
        startRender(false);
        m_thumbTimer.start(0);
        // edit2: masks are found on the new picture again.
        m_maskStatus.clear();
        findMasks();
    });
}

void EditorModel::setViewportSize(QSize size)
{
    if (size == m_viewport || size.isEmpty())
        return;
    const int before = std::max(m_viewport.width(), m_viewport.height());
    m_viewport = size;
    Q_EMIT viewportSizeChanged();
    if (ready() && std::max(size.width(), size.height()) > before * 1.2 && std::max(m_full->width, m_full->height) < 2560)
        rebuildProxies();
}

QStringList EditorModel::history() const
{
    return m_labels.mid(0, int(m_states.size()));
}

bool EditorModel::modified() const
{
    return !(m_current == m_opened);
}

QStringList EditorModel::filters() const
{
    QStringList list;
    for (const auto f : edit::allFilters)
        list.append(edit::filterName(f));
    return list;
}

QImage EditorModel::displayImage() const
{
    if (m_showOriginal || m_display.isNull())
        return m_original;
    return m_display;
}

void EditorModel::setShowOriginal(bool value)
{
    if (m_showOriginal == value)
        return;
    m_showOriginal = value;
    Q_EMIT showOriginalChanged();
    Q_EMIT imageChanged();
}

void EditorModel::setCropMode(bool value)
{
    if (m_cropMode == value)
        return;
    m_cropMode = value;
    Q_EMIT cropModeChanged();
    startRender(false);
}

QSize EditorModel::uncroppedSize() const
{
    const QSize base = m_full ? QSize(m_full->width, m_full->height) : (m_base.isNull() ? QSize(4000, 3000) : m_base.size());
    return edit::editedSize(m_current.edits, base, false);
}

double EditorModel::uncroppedAspect() const
{
    const QSize size = uncroppedSize();
    return size.height() > 0 ? double(size.width()) / size.height() : 1;
}

QRectF EditorModel::cropRect() const
{
    const QSize size = uncroppedSize();
    const auto area = edit::cropArea(m_current.edits, QSizeF(size)).value_or(edit::CropRect());
    return {area.x, area.y, area.width, area.height};
}

void EditorModel::setAspectLocked(bool locked)
{
    if (m_current.edits.aspectLocked == locked)
        return;
    m_current.edits.aspectLocked = locked;
    if (!locked) {
        // Unlocked, the frame is free: the preset no longer applies.
        if (!m_current.edits.crop)
            m_current.edits.crop = edit::cropArea(m_current.edits, QSizeF(uncroppedSize()));
        m_current.edits.aspect = edit::Aspect::Free;
    }
    changed();
    commit(locked ? tr("Lock Aspect Ratio") : tr("Unlock Aspect Ratio"));
}

void EditorModel::setFilter(const QString &name)
{
    const auto f = edit::filterFromName(name).value_or(edit::Filter::None);
    if (m_current.edits.filter == f)
        return;
    m_current.edits.filter = f;
    changed();
    commit(tr("Filter"));
}

void EditorModel::setAutoEnhance(bool value)
{
    if (m_current.edits.autoEnhance == value)
        return;
    m_current.edits.autoEnhance = value;
    changed();
    commit(tr("Auto-enhance"));
}

QString EditorModel::maskNote() const
{
    const auto provider = edit::DefaultMaskProvider::shared();
    int missing = 0;
    for (const auto &mask : m_current.edits.masks) {
        const auto target = mask.target == edit::MaskTarget::Background ? edit::MaskTarget::Subject : mask.target;
        if (!provider->canFind(target))
            ++missing;
    }
    if (missing == 0)
        return {};
    return tr("%n adjustment(s) of people or subjects have no effect on this computer: it cannot find them in photos. "
              "They stay in the edit and show on devices that can.",
              nullptr, missing);
}

// MARK: Values

double EditorModel::value(const QString &name) const
{
    if (name == u"straighten")
        return m_current.edits.straighten;
    // edit2: a mask's adjustments and the RAW settings.
    if (name.startsWith(u"mask.")) {
        const auto parts = name.split(u'.');
        const int index = parts.size() == 3 ? parts[1].toInt() : -1;
        if (index < 0 || index >= int(m_current.edits.masks.size()))
            return 0;
        return m_current.edits.masks[size_t(index)].adjustments.value(parts[2]);
    }
    if (name.startsWith(u"raw.")) {
        // Not value_or(): GCC 13 at -O3 warns (maybe-uninitialized) about the temporary's optional members.
        edit::RawAdjustments raw;
        if (m_current.raw)
            raw = *m_current.raw;
        const QStringView key = QStringView(name).mid(4);
        if (key == u"exposure")
            return raw.exposure;
        if (key == u"temperature")
            return raw.temperature.value_or(5500);
        if (key == u"tint")
            return raw.tint.value_or(0);
        if (key == u"shadowBoost")
            return raw.shadowBoost;
        if (key == u"noiseReduction")
            return raw.noiseReduction.value_or(0);
        if (key == u"colorNoiseReduction")
            return raw.colorNoiseReduction.value_or(0);
        if (key == u"detail")
            return raw.detail.value_or(0);
        return 0;
    }
    if (name.startsWith(u"mixer.")) {
        const auto parts = name.split(u'.');
        for (int band = 0; band < edit::ColorMixer::BandCount && parts.size() == 3; ++band) {
            if (edit::ColorMixer::bandName(band) != parts[1])
                continue;
            const auto &a = m_current.edits.colorMixer[band];
            return parts[2] == u"hue" ? a.hue : parts[2] == u"saturation" ? a.saturation : a.luminance;
        }
        return 0;
    }
    return m_current.edits.adjustments.value(name);
}

void EditorModel::setValue(const QString &name, double v)
{
    if (!std::isfinite(v))
        return;
    const bool discrete = !m_dragging;
    if (discrete)
        m_atBegin = m_current;
    if (name == u"straighten") {
        m_current.edits.straighten = std::clamp(v, -45.0, 45.0);
    } else if (name.startsWith(u"mask.")) {
        // edit2
        const auto parts = name.split(u'.');
        const int index = parts.size() == 3 ? parts[1].toInt() : -1;
        if (index >= 0 && index < int(m_current.edits.masks.size()))
            m_current.edits.masks[size_t(index)].adjustments.setValue(parts[2], v);
    } else if (name.startsWith(u"raw.")) {
        // edit2: ranges of EDIT-FORMAT §3.2.
        // Not value_or(): GCC 13 at -O3 warns (maybe-uninitialized) about the temporary's optional members.
        edit::RawAdjustments raw;
        if (m_current.raw)
            raw = *m_current.raw;
        const QStringView key = QStringView(name).mid(4);
        if (key == u"exposure")
            raw.exposure = std::clamp(v, -4.0, 4.0);
        else if (key == u"temperature")
            raw.temperature = std::clamp(v, 2000.0, 12000.0);
        else if (key == u"tint")
            raw.tint = std::clamp(v, -150.0, 150.0);
        else if (key == u"shadowBoost")
            raw.shadowBoost = std::clamp(v, 0.0, 1.0);
        else if (key == u"noiseReduction")
            raw.noiseReduction = std::clamp(v, 0.0, 1.0);
        else if (key == u"colorNoiseReduction")
            raw.colorNoiseReduction = std::clamp(v, 0.0, 1.0);
        else if (key == u"detail")
            raw.detail = std::clamp(v, 0.0, 1.0);
        m_current.raw = raw;
    } else if (name.startsWith(u"mixer.")) {
        const auto parts = name.split(u'.');
        for (int band = 0; band < edit::ColorMixer::BandCount && parts.size() == 3; ++band) {
            if (edit::ColorMixer::bandName(band) != parts[1])
                continue;
            auto &a = m_current.edits.colorMixer[band];
            const double clamped = std::clamp(v, -1.0, 1.0);
            if (parts[2] == u"hue")
                a.hue = clamped;
            else if (parts[2] == u"saturation")
                a.saturation = clamped;
            else
                a.luminance = clamped;
        }
    } else {
        m_current.edits.adjustments.setValue(name, v);
    }
    changed();
    if (discrete)
        commit(name);
}

void EditorModel::beginChange()
{
    m_dragging = true;
    m_atBegin = m_current;
}

void EditorModel::endChange(const QString &label)
{
    m_dragging = false;
    m_idle.stop();
    commit(label);
    startRender(false);
}

void EditorModel::resetValue(const QString &name, const QString &label)
{
    if (name == u"straighten") {
        m_current.edits.straighten = 0;
    } else if (name.startsWith(u"mask.")) {
        // edit2
        const auto parts = name.split(u'.');
        const int index = parts.size() == 3 ? parts[1].toInt() : -1;
        if (const auto *spec = edit::Adjustments::spec(parts.value(2)); spec && index >= 0 && index < int(m_current.edits.masks.size()))
            m_current.edits.masks[size_t(index)].adjustments.*spec->member = spec->neutral;
    } else if (name.startsWith(u"raw.") && m_current.raw) {
        // edit2: back to the camera's own.
        auto &raw = *m_current.raw;
        const QStringView key = QStringView(name).mid(4);
        if (key == u"exposure")
            raw.exposure = 0;
        else if (key == u"temperature")
            raw.temperature.reset();
        else if (key == u"tint")
            raw.tint.reset();
        else if (key == u"shadowBoost")
            raw.shadowBoost = 0;
        else if (key == u"noiseReduction")
            raw.noiseReduction.reset();
        else if (key == u"colorNoiseReduction")
            raw.colorNoiseReduction.reset();
        else if (key == u"detail")
            raw.detail.reset();
        if (raw.isIdentity())
            m_current.raw.reset();
    } else if (const auto *spec = edit::Adjustments::spec(name)) {
        m_current.edits.adjustments.*spec->member = spec->neutral;
    } else if (name.startsWith(u"mixer.")) {
        m_dragging = true;
        setValue(name, 0);
        m_dragging = false;
    }
    changed();
    commit(label);
}

// MARK: Geometry

void EditorModel::rotate(bool clockwise)
{
    m_current.edits.rotate(clockwise);
    changed();
    commit(clockwise ? tr("Rotate Right") : tr("Rotate Left"));
}

void EditorModel::flip()
{
    m_current.edits.flip();
    changed();
    commit(tr("Flip"));
}

void EditorModel::setAspect(const QString &name)
{
    const auto a = edit::aspectFromName(name);
    if (!a)
        return;
    auto &e = m_current.edits;
    if (*a == edit::Aspect::Free) {
        if (!e.crop)
            e.crop = edit::cropArea(e, QSizeF(uncroppedSize()));
        e.aspect = edit::Aspect::Free;
        e.aspectLocked = false;
    } else {
        // A preset: its ratio is locked and its largest area in the middle is the new crop.
        e.aspect = *a;
        e.aspectLocked = true;
        e.crop.reset();
    }
    changed();
    commit(tr("Aspect Ratio"));
}

void EditorModel::resetGeometry()
{
    auto &e = m_current.edits;
    e.rotation = 0;
    e.straighten = 0;
    e.flipped = false;
    e.aspect = edit::Aspect::Original;
    e.crop.reset();
    e.aspectLocked = false;
    changed();
    commit(tr("Reset Crop"));
}

void EditorModel::dragCrop(int handle, double dx, double dy)
{
    if (handle < 0 || handle > 8)
        return;
    const QSize size = uncroppedSize();
    const auto &begin = m_atBegin.edits;
    const auto start = edit::cropArea(begin, QSizeF(size)).value_or(edit::CropRect());
    std::optional<double> locked;
    if (begin.aspectLocked)
        locked = begin.aspect == edit::Aspect::Free ? start.pixelAspect(QSizeF(size)) : edit::aspectRatio(begin.aspect, QSizeF(size));
    const auto next = start.dragged(edit::CropRect::Handle(handle), dx, dy, locked, QSizeF(size));
    auto &e = m_current.edits;
    e.crop = next.isFull() ? std::nullopt : std::optional<edit::CropRect>(next);
    if (!begin.aspectLocked && handle != 8)
        e.aspect = e.crop ? edit::Aspect::Free : edit::Aspect::Original;
    else
        e.aspect = begin.aspect;
    changed();
}

// MARK: Curves and colour

QVariantList EditorModel::curvePoints(int channel) const
{
    QVariantList list;
    if (channel < 0 || channel > 3)
        return list;
    for (const auto &p : m_current.edits.curves[channel].points())
        list.append(QVariantMap{{u"x"_s, p.x}, {u"y"_s, p.y}});
    return list;
}

QVariantList EditorModel::curveSamples(int channel, int count) const
{
    QVariantList list;
    if (channel < 0 || channel > 3)
        return list;
    for (const double v : m_current.edits.curves[channel].table(std::clamp(count, 2, 1024)))
        list.append(v);
    return list;
}

int EditorModel::addCurvePoint(int channel, double x, double y)
{
    if (channel < 0 || channel > 3)
        return -1;
    auto &curve = m_current.edits.curves[channel];
    if (int(curve.points().size()) >= edit::ToneCurve::maximumPoints)
        return -1;
    curve = curve.adding({std::clamp(x, 0.0, 1.0), std::clamp(y, 0.0, 1.0)});
    changed();
    int best = -1;
    double distance = 2;
    for (int i = 0; i < int(curve.points().size()); ++i) {
        const double d = std::abs(curve.points()[size_t(i)].x - x);
        if (d < distance) {
            distance = d;
            best = i;
        }
    }
    return best;
}

void EditorModel::moveCurvePoint(int channel, int index, double x, double y)
{
    if (channel < 0 || channel > 3)
        return;
    auto &curve = m_current.edits.curves[channel];
    curve = curve.moving(index, {x, y});
    changed();
}

void EditorModel::removeCurvePoint(int channel, int index)
{
    if (channel < 0 || channel > 3)
        return;
    auto &curve = m_current.edits.curves[channel];
    curve = curve.removing(index);
    changed();
}

void EditorModel::resetCurve(int channel)
{
    if (channel < 0 || channel > 3)
        return;
    m_current.edits.curves[channel] = edit::ToneCurve();
    changed();
    commit(tr("Reset Curve"));
}

bool EditorModel::mixerBandChanged(int band) const
{
    return band >= 0 && band < edit::ColorMixer::BandCount && !m_current.edits.colorMixer[band].isIdentity();
}

void EditorModel::resetMixer()
{
    m_current.edits.colorMixer = edit::ColorMixer();
    changed();
    commit(tr("Reset Color"));
}

void EditorModel::resetAdjustments()
{
    m_current.edits.adjustments = edit::Adjustments();
    m_current.edits.autoEnhance = false;
    changed();
    commit(tr("Reset Adjustments"));
}

// MARK: History

void EditorModel::changed(bool)
{
    ++m_revision;
    Q_EMIT recipeChanged();
    if (m_dragging) {
        startRender(true);
        m_idle.start();
    } else {
        startRender(false);
    }
    m_thumbTimer.start();
}

void EditorModel::commit(const QString &label)
{
    if (m_index >= 0 && m_index < int(m_states.size()) && m_current == m_states[size_t(m_index)])
        return;
    m_states.resize(size_t(m_index) + 1);
    m_labels = m_labels.mid(0, m_index + 1);
    m_states.push_back(m_current);
    QString name = label;
    if (const auto *spec = edit::Adjustments::spec(label))
        name = QString::fromUtf16(spec->name);
    m_labels.append(name);
    m_index = int(m_states.size()) - 1;
    Q_EMIT historyChanged();
}

void EditorModel::jumpTo(int index)
{
    if (index < 0 || index >= int(m_states.size()) || index == m_index)
        return;
    m_index = index;
    const EditRecipe before = m_current;
    m_current = m_states[size_t(index)];
    ++m_revision;
    // edit2: removed objects are filled in the proxies; the long exposure is their picture.
    if (!(before.retouch == m_current.retouch) || (before.live != m_current.live && (liveEffect() == u"longExposure" ||
                                                                                     (before.live && before.live->effect == u"longExposure")))) {
        if (liveEffect() == u"longExposure" && m_longExposure.isNull())
            startLongExposure();
        rebuildProxies();
    }
    findMasks();
    Q_EMIT recipeChanged();
    Q_EMIT historyChanged();
    startRender(false);
    m_thumbTimer.start();
}

void EditorModel::undo()
{
    jumpTo(m_index - 1);
}

void EditorModel::redo()
{
    jumpTo(m_index + 1);
}

void EditorModel::revertToOriginal()
{
    // The geometry, the look and removed objects go; keys of other apps stay in the file until it is deleted.
    EditRecipe original = m_current;
    original.edits = edit::PhotoEdits();
    original.raw.reset();
    original.live.reset();
    original.retouch.clear();
    m_current = original;
    changed();
    commit(tr("Revert to Original"));
    if (!m_opened.retouch.empty())
        rebuildProxies();
}

void EditorModel::copyEdits()
{
    if (m_session && m_session->edits())
        m_session->edits()->copyLook(m_current);
}

bool EditorModel::canPaste() const
{
    return m_session && m_session->edits() && m_session->edits()->canPaste();
}

void EditorModel::pasteEdits()
{
    if (!canPaste())
        return;
    m_current.applyLook(*m_session->edits()->clipboard(), MimeTypes::isRaw(m_item.mimeType, m_item.name));
    changed();
    commit(tr("Paste Edits"));
}

void EditorModel::save()
{
    if (!m_session || !m_session->edits())
        return;
    auto *library = m_session->edits();
    if (modified() || m_newerFormat) {
        if (m_current.isIdentity())
            library->revert(m_fileId);
        else
            library->save(m_fileId, m_current);
    }
    Q_EMIT saved();
}

// MARK: Rendering

void EditorModel::startRender(bool draft)
{
    if (!m_full)
        return;
    if (m_gpuActive && edit::EditGpuPlan::supports(m_current)) {
        updateGpu();
        return;
    }
    if (m_running) {
        m_pending = true;
        m_pendingDraft = draft;
        return;
    }
    m_running = true;
    Q_EMIT renderingChanged();
    const auto input = draft && m_draft ? m_draft : m_full;
    const EditRecipe recipe = m_current;
    edit::RenderOptions options;
    options.crops = !m_cropMode;
    options.skipRetouch = true;
    const quint64 generation = ++m_generation;
    QtConcurrent::run([input, recipe, options]() { return EditRenderer::renderFloat(*input, recipe, options).toImage(); })
        .then(this, [this, generation, draft](const QImage &image) {
            m_running = false;
            if (generation == m_generation || !image.isNull()) {
                m_display = image;
                Q_EMIT imageChanged();
            }
            if (m_pending) {
                m_pending = false;
                startRender(m_pendingDraft);
            } else if (draft && !m_dragging) {
                startRender(false);
            } else {
                Q_EMIT renderingChanged();
            }
        });
}

void EditorModel::renderThumbnails()
{
    if (!m_thumbBase)
        return;
    const auto input = m_thumbBase;
    EditRecipe recipe = m_current;
    QtConcurrent::run([input, recipe]() mutable {
        QHash<QString, QImage> result;
        edit::RenderOptions options;
        options.skipRetouch = true;
        for (const auto f : edit::allFilters) {
            recipe.edits.filter = f;
            result.insert(edit::filterName(f), EditRenderer::renderFloat(*input, recipe, options).toImage());
        }
        return result;
    }).then(this, [this](const QHash<QString, QImage> &result) {
        m_thumbnails = result;
        Q_EMIT thumbnailsChanged();
    });
}

// MARK: Masks, removed objects, RAW, Live Photo, presets (edit2)

namespace {
QString targetName(edit::MaskTarget target)
{
    return edit::maskTargetName(target);
}
} // namespace

QVariantList EditorModel::masks() const
{
    QVariantList list;
    for (const auto &mask : m_current.edits.masks) {
        const QString target = targetName(mask.target);
        QString status = m_maskStatus.value(mask.target == edit::MaskTarget::Background ? u"subject"_s : target, u"finding"_s);
        // Without a subject the background is the whole picture.
        if (mask.target == edit::MaskTarget::Background && status == u"none")
            status = u"found"_s;
        list.append(QVariantMap{{u"target"_s, target}, {u"inverted"_s, mask.inverted}, {u"status"_s, status}});
    }
    return list;
}

bool EditorModel::canFindMask(const QString &target) const
{
    const auto parsed = edit::maskTargetFromName(target);
    if (!parsed)
        return false;
    const auto kind = *parsed == edit::MaskTarget::Background ? edit::MaskTarget::Subject : *parsed;
    return edit::DefaultMaskProvider::shared()->canFind(kind);
}

void EditorModel::findMasks()
{
    if (!m_full)
        return;
    QStringList wanted;
    for (const auto &mask : m_current.edits.masks) {
        const QString key = mask.target == edit::MaskTarget::Background ? u"subject"_s : targetName(mask.target);
        if (!m_maskStatus.contains(key) && !wanted.contains(key))
            wanted.append(key);
    }
    if (wanted.isEmpty()) {
        Q_EMIT masksChanged();
        return;
    }
    const auto input = m_full;
    const quint64 generation = ++m_maskGeneration;
    for (const QString &key : wanted) {
        if (!canFindMask(key)) {
            m_maskStatus.insert(key, u"unavailable"_s);
            continue;
        }
        m_maskStatus.insert(key, u"finding"_s);
        const auto target = *edit::maskTargetFromName(key);
        QtConcurrent::run([input, target]() { return edit::DefaultMaskProvider::shared()->mask(target, *input).has_value(); })
            .then(this, [this, key, generation](bool found) {
                if (generation <= m_maskGeneration && m_maskStatus.value(key) == u"finding")
                    m_maskStatus.insert(key, found ? u"found"_s : u"none"_s);
                Q_EMIT masksChanged();
            });
    }
    Q_EMIT masksChanged();
}

void EditorModel::addMask(const QString &target)
{
    const auto parsed = edit::maskTargetFromName(target);
    if (!parsed || int(m_current.edits.masks.size()) >= EditRecipe::maximumMasks)
        return;
    // A new mask starts with a visible change, so the user sees at once what it covers (Apple MasksPanel.started).
    edit::MaskAdjustment mask;
    mask.target = *parsed;
    switch (*parsed) {
    case edit::MaskTarget::Subject:
    case edit::MaskTarget::People: mask.adjustments.exposure = 0.2; break;
    case edit::MaskTarget::Background: mask.adjustments.exposure = -0.2; break;
    case edit::MaskTarget::Sky: mask.adjustments.saturation = 1.15; break;
    }
    m_current.edits.masks.push_back(mask);
    changed();
    commit(tr("Add Mask"));
    findMasks();
}

void EditorModel::removeMask(int index)
{
    if (index < 0 || index >= int(m_current.edits.masks.size()))
        return;
    m_current.edits.masks.erase(m_current.edits.masks.begin() + index);
    changed();
    commit(tr("Remove Mask"));
    Q_EMIT masksChanged();
}

void EditorModel::setMaskInverted(int index, bool inverted)
{
    if (index < 0 || index >= int(m_current.edits.masks.size()) || m_current.edits.masks[size_t(index)].inverted == inverted)
        return;
    m_current.edits.masks[size_t(index)].inverted = inverted;
    changed();
    commit(tr("Invert Mask"));
    Q_EMIT masksChanged();
}

QPointF EditorModel::sourcePoint(QPointF shown) const
{
    if (!m_full)
        return shown;
    const edit::EditGpuPlan plan(m_current, QSize(m_full->width, m_full->height), !m_cropMode);
    return plan.geometry().map(shown);
}

void EditorModel::beginRemoval(QPointF point, double radius)
{
    if (!m_full)
        return;
    m_removalPoints.clear();
    // The radius as a fraction of the shown picture's shorter side, converted to the source's.
    const QSize source(m_full->width, m_full->height);
    const QSize shown = edit::editedSize(m_current.edits, source, !m_cropMode);
    m_removalRadius = radius * std::min(shown.width(), shown.height()) / std::max(1, std::min(source.width(), source.height()));
    extendRemoval(point);
}

void EditorModel::extendRemoval(QPointF point)
{
    const QPointF s = sourcePoint(point);
    m_removalPoints.push_back({std::clamp(s.x(), 0.0, 1.0), std::clamp(s.y(), 0.0, 1.0)});
}

void EditorModel::endRemoval()
{
    if (!m_full || m_removalPoints.empty())
        return;
    // The painted mask as a bitmap over the whole picture (at most 192 cells on the long side), stored as an
    // "area" stroke (EDIT-FORMAT §4.9) and filled with the push–pull fill.
    const int w = m_full->width, h = m_full->height;
    const int side = edit::RetouchStroke::maxAreaSide;
    const int cw = w >= h ? side : std::max(1, int(std::lround(double(side) * w / h)));
    const int ch = h >= w ? side : std::max(1, int(std::lround(double(side) * h / w)));
    QImage grid(cw, ch, QImage::Format_Grayscale8);
    grid.fill(0);
    {
        QPainter painter(&grid);
        painter.setRenderHint(QPainter::Antialiasing);
        const double radius = std::max(0.5, m_removalRadius * std::min(cw, ch));
        if (m_removalPoints.size() == 1) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(Qt::white);
            painter.drawEllipse(QPointF(m_removalPoints[0].x * cw, m_removalPoints[0].y * ch), radius, radius);
        } else {
            painter.setPen(QPen(Qt::white, radius * 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            QPainterPath path(QPointF(m_removalPoints[0].x * cw, m_removalPoints[0].y * ch));
            for (size_t i = 1; i < m_removalPoints.size(); ++i)
                path.lineTo(m_removalPoints[i].x * cw, m_removalPoints[i].y * ch);
            painter.drawPath(path);
        }
    }
    edit::RetouchStroke stroke;
    stroke.kind = edit::RetouchStroke::Kind::Area;
    stroke.width = cw;
    stroke.height = ch;
    stroke.grow = 0.004;
    bool removed = false;
    int run = 0;
    bool any = false;
    for (int y = 0; y < ch; ++y) {
        const uchar *line = grid.constScanLine(y);
        for (int x = 0; x < cw; ++x) {
            const bool cell = line[x] >= 128;
            if (cell != removed) {
                stroke.runs.push_back(run);
                run = 0;
                removed = cell;
            }
            any = any || cell;
            ++run;
        }
    }
    stroke.runs.push_back(run);
    m_removalPoints.clear();
    if (!any)
        return;
    m_current.retouch.push_back(stroke);
    changed();
    commit(tr("Remove"));
    rebuildProxies();
}

void EditorModel::clearRemovals()
{
    if (m_current.retouch.empty())
        return;
    m_current.retouch.clear();
    changed();
    commit(tr("Clear Removed Objects"));
    rebuildProxies();
}

bool EditorModel::isRaw() const
{
    return MimeTypes::isRaw(m_item.mimeType, m_item.name);
}

bool EditorModel::rawValueSet(const QString &name) const
{
    if (!m_current.raw)
        return false;
    const auto &raw = *m_current.raw;
    const QStringView key = QStringView(name).mid(4);
    if (key == u"temperature")
        return raw.temperature.has_value();
    if (key == u"tint")
        return raw.tint.has_value();
    if (key == u"noiseReduction")
        return raw.noiseReduction.has_value();
    if (key == u"colorNoiseReduction")
        return raw.colorNoiseReduction.has_value();
    if (key == u"detail")
        return raw.detail.has_value();
    return key == u"exposure" ? raw.exposure != 0 : key == u"shadowBoost" ? raw.shadowBoost != 0 : false;
}

void EditorModel::setRawHighlightRecovery(bool value)
{
    if (rawHighlightRecovery() == value)
        return;
    // Not value_or(): GCC 13 at -O3 warns (maybe-uninitialized) about the temporary's optional members.
    edit::RawAdjustments raw;
    if (m_current.raw)
        raw = *m_current.raw;
    raw.highlightRecovery = value;
    m_current.raw = raw;
    if (m_current.raw->isIdentity())
        m_current.raw.reset();
    changed();
    commit(tr("Recover Highlights"));
}

void EditorModel::setLiveEffect(const QString &effect)
{
    static const QStringList effects{u"live"_s, u"loop"_s, u"bounce"_s, u"longExposure"_s};
    if (!effects.contains(effect) || effect == liveEffect())
        return;
    const bool wasLong = liveEffect() == u"longExposure";
    edit::LiveEffect live = m_current.live.value_or(edit::LiveEffect());
    live.effect = effect;
    if (live.isIdentity())
        m_current.live.reset();
    else
        m_current.live = live;
    changed();
    commit(tr("Live Photo"));
    if (effect == u"longExposure") {
        if (m_longExposure.isNull())
            startLongExposure();
        else
            rebuildProxies();
    } else if (wasLong) {
        rebuildProxies();
    }
}

void EditorModel::dropLongExposure()
{
    // testdata: an effect that cannot be shown is not left selected over the unchanged still (the Mac's media backend
    // gives no frames of the motion). Its own step goes again; after later steps the motion plays as taken.
    if (liveEffect() != u"longExposure")
        return;
    const bool lastStep = m_index > 0 && m_index == int(m_states.size()) - 1 && m_states[size_t(m_index - 1)].live != m_current.live;
    if (!lastStep) {
        setLiveEffect(u"live"_s);
        return;
    }
    undo();
    m_states.resize(size_t(m_index) + 1);
    m_labels = m_labels.mid(0, m_index + 1);
    Q_EMIT historyChanged();
}

void EditorModel::startLongExposure()
{
    if (!m_session || !m_item.livePhotoPeer || m_liveFrames)
        return;
    const qint64 peer = *m_item.livePhotoPeer;
    const auto compute = [this](const QString &path) {
        const int edge = m_base.isNull() ? 2048 : std::max(m_base.width(), m_base.height());
        auto *frames = new EditLiveFrames(path, edge, this);
        m_liveFrames = frames;
        connect(frames, &EditLiveFrames::progress, this, [this](double fraction) {
            m_liveProgress = fraction;
            Q_EMIT liveProgressChanged();
        });
        connect(frames, &EditLiveFrames::finished, this, [this, frames](const QImage &image) {
            m_longExposure = image;
            m_liveProgress = 0;
            Q_EMIT liveProgressChanged();
            frames->deleteLater();
            if (liveEffect() == u"longExposure")
                rebuildProxies();
        });
        connect(frames, &EditLiveFrames::failed, this, [this, frames] {
            m_liveProgress = 0;
            Q_EMIT liveProgressChanged();
            frames->deleteLater();
            if (m_session)
                Q_EMIT m_session->edits()->message(tr("The long exposure could not be made from this Live Photo's motion."));
            dropLongExposure();
        });
        frames->start();
    };
    const QString cached = m_session->cachedOriginal(peer);
    if (!cached.isEmpty()) {
        compute(cached);
        return;
    }
    m_liveProgress = 0.01;
    Q_EMIT liveProgressChanged();
    disconnect(m_originalConnection);
    m_originalConnection = connect(m_session, &core::Session::originalReady, this, [this, peer, compute](qint64 fileId, const QString &path) {
        if (fileId != peer)
            return;
        disconnect(m_originalConnection);
        compute(path);
    });
    m_session->requestOriginal(peer);
}

void EditorModel::applyPreset(const QString &id)
{
    if (!m_session || !m_session->edits())
        return;
    const auto preset = m_session->edits()->presets()->preset(id);
    if (!preset)
        return;
    m_current.applyLook(preset->recipe, isRaw());
    changed();
    commit(m_session->edits()->presets()->displayName(id));
    findMasks();
}

QString EditorModel::saveLookAsPreset(const QString &name)
{
    if (!m_session || !m_session->edits())
        return {};
    const QString id = m_session->edits()->presets()->save(name, m_current.look());
    renderPresetThumbnails();
    return id;
}

void EditorModel::renderPresetThumbnails()
{
    if (!m_thumbBase || !m_session || !m_session->edits())
        return;
    const auto input = m_thumbBase;
    const EditRecipe current = m_current;
    const bool raw = isRaw();
    std::vector<std::pair<QString, EditRecipe>> looks;
    for (const auto &entry : m_session->edits()->presets()->presetList()) {
        const QString id = entry.toMap().value(u"id"_s).toString();
        if (const auto preset = m_session->edits()->presets()->preset(id))
            looks.emplace_back(id, preset->recipe);
    }
    QtConcurrent::run([input, current, raw, looks]() {
        QHash<QString, QImage> result;
        edit::RenderOptions options;
        options.skipRetouch = true;
        for (const auto &[id, look] : looks) {
            EditRecipe recipe = current;
            recipe.applyLook(look, raw);
            result.insert(id, EditRenderer::renderFloat(*input, recipe, options).toImage());
        }
        return result;
    }).then(this, [this](const QHash<QString, QImage> &result) {
        m_presetThumbnails = result;
        Q_EMIT presetThumbnailsChanged();
    });
}

// MARK: GPU preview (edit2)


void EditorModel::setGpuActive(bool active)
{
    if (m_gpuActive == active)
        return;
    m_gpuActive = active;
    if (active && !m_gpuMasks)
        m_gpuMasks = std::make_shared<EditorMaskCache>();
    startRender(false);
}

bool EditorModel::gpuShowing() const
{
    return m_gpuActive && !m_showOriginal && !m_gpuSource.isNull() && m_gpuPlan && edit::EditGpuPlan::supports(m_current);
}

void EditorModel::updateGpu()
{
    if (!m_full)
        return;
    if (m_gpuSource.isNull() || !edit::EditGpuPlan::sameSourceStage(m_gpuSourceRecipe, m_current))
        startGpuSource();
    // Plans are cheap (tables and uniforms); masks come from the cache.
    m_gpuPlan = std::make_shared<const edit::EditGpuPlan>(m_current, QSize(m_full->width, m_full->height), !m_cropMode, *m_full,
                                                          m_gpuMasks.get());
    Q_EMIT gpuChanged();
}

void EditorModel::startGpuSource()
{
    if (m_gpuSourceRunning) {
        m_gpuSourcePending = true;
        return;
    }
    m_gpuSourceRunning = true;
    const auto input = m_full;
    const EditRecipe recipe = m_current;
    QtConcurrent::run([input, recipe]() { return edit::EditGpuPlan::textureImage(edit::EditGpuPlan::sourceStage(*input, recipe)); })
        .then(this, [this, recipe](const QImage &image) {
            m_gpuSourceRunning = false;
            m_gpuSource = image;
            m_gpuSourceRecipe = recipe;
            ++m_gpuSourceVersion;
            Q_EMIT gpuChanged();
            if (m_gpuSourcePending || !edit::EditGpuPlan::sameSourceStage(m_gpuSourceRecipe, m_current)) {
                m_gpuSourcePending = false;
                startGpuSource();
            }
        });
}

// MARK: - EditorCanvas

EditorCanvas::EditorCanvas(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

void EditorCanvas::setModel(EditorModel *model)
{
    if (m_model == model)
        return;
    if (m_model)
        disconnect(m_model, nullptr, this, nullptr);
    m_model = model;
    if (m_model) {
        connect(m_model, &EditorModel::imageChanged, this, &EditorCanvas::refresh);
        connect(m_model, &EditorModel::thumbnailsChanged, this, &EditorCanvas::refresh);
        connect(m_model, &EditorModel::gpuChanged, this, &EditorCanvas::refresh);
        connect(m_model, &EditorModel::presetThumbnailsChanged, this, &EditorCanvas::refresh);
        connect(m_model, &EditorModel::showOriginalChanged, this, &EditorCanvas::refresh);
#ifdef NCP_HAVE_EDIT_GPU
        // edit2: the main canvas draws with the GPU when the scene graph can (Metal, Direct3D, Vulkan, OpenGL).
        if (m_variant.isEmpty() && edit::EditGpuNode::available(window()))
            m_model->setGpuActive(true);
#endif
    }
    refresh();
    Q_EMIT modelChanged();
}

void EditorCanvas::setVariant(const QString &variant)
{
    if (m_variant == variant)
        return;
    m_variant = variant;
    refresh();
    Q_EMIT variantChanged();
}

void EditorCanvas::setFill(bool fill)
{
    if (m_fill == fill)
        return;
    m_fill = fill;
    updatePainted();
    update();
    Q_EMIT variantChanged();
}

void EditorCanvas::refresh()
{
    const bool gpu = m_variant.isEmpty() && m_model && m_model->gpuShowing();
    if (gpu != m_gpu || gpu) {
        m_gpu = gpu;
        m_dirty = true;
        updatePainted();
        update();
        if (gpu)
            return;
    }
    const QImage next = !m_model ? QImage() : m_variant.isEmpty() ? m_model->displayImage() : m_model->thumbnail(m_variant);
    if (next.cacheKey() == m_image.cacheKey() && !next.isNull())
        return;
    m_image = next;
    m_dirty = true;
    updatePainted();
    update();
}

void EditorCanvas::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    updatePainted();
    update();
}

void EditorCanvas::updatePainted()
{
    QRectF rect;
    const QSize content = m_gpu && m_model && m_model->gpuPlan() ? m_model->gpuPlan()->outputSize() : m_image.size();
    if (!content.isEmpty() && width() > 0 && height() > 0) {
        const double scale = m_fill ? std::max(width() / content.width(), height() / content.height())
                                    : std::min(width() / content.width(), height() / content.height());
        const QSizeF size(content.width() * scale, content.height() * scale);
        rect = QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size);
    }
    if (rect != m_painted) {
        m_painted = rect;
        Q_EMIT paintedRectChanged();
    }
}

QSGNode *EditorCanvas::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
#ifdef NCP_HAVE_EDIT_GPU
    // edit2: the GPU preview. The item's node is a plain container whose one child is the GPU or the image node.
    if (m_gpu && m_model && m_model->gpuPlan() && window()) {
        auto *gpuNode = old && old->type() == QSGNode::GeometryNodeType ? dynamic_cast<edit::EditGpuNode *>(old) : nullptr;
        if (!gpuNode) {
            delete old;
            gpuNode = new edit::EditGpuNode;
            m_gpuSourceVersion = 0;
            m_gpuPlanShown.reset();
        }
        if (m_gpuSourceVersion != m_model->gpuSourceVersion()) {
            gpuNode->setSource(window(), m_model->gpuSource());
            m_gpuSourceVersion = m_model->gpuSourceVersion();
        }
        if (m_gpuPlanShown != m_model->gpuPlan()) {
            m_gpuPlanShown = m_model->gpuPlan();
            gpuNode->setPlan(window(), *m_gpuPlanShown);
        }
        gpuNode->setRect(m_painted);
        return gpuNode;
    }
    if (old && old->type() == QSGNode::GeometryNodeType && dynamic_cast<edit::EditGpuNode *>(old)) {
        delete old;
        old = nullptr;
    }
#endif
    auto *node = static_cast<QSGImageNode *>(old);
    if (m_image.isNull() || !window()) {
        delete node;
        return nullptr;
    }
    if (!node) {
        node = window()->createImageNode();
        node->setOwnsTexture(true);
        node->setFiltering(QSGTexture::Linear);
        m_dirty = true;
    }
    if (m_dirty) {
        node->setTexture(window()->createTextureFromImage(m_image));
        m_dirty = false;
    }
    const QRectF bounds(0, 0, width(), height());
    if (m_fill) {
        // Cut to the item: the source part that fills it.
        const QRectF visible = m_painted.intersected(bounds);
        const double sx = m_image.width() / m_painted.width(), sy = m_image.height() / m_painted.height();
        node->setSourceRect(QRectF((visible.x() - m_painted.x()) * sx, (visible.y() - m_painted.y()) * sy, visible.width() * sx,
                                   visible.height() * sy));
        node->setRect(visible);
    } else {
        node->setSourceRect(QRectF(0, 0, m_image.width(), m_image.height()));
        node->setRect(m_painted);
    }
    return node;
}

} // namespace ncp::ui
