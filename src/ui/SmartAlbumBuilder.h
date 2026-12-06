// SPDX-FileCopyrightText: 2026 Nextcloud GmbH and Nextcloud contributors
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The smart album builder (SPEC-2026-11-27 §7.1 row §16.4, Apple §16.4.1): name, the rules (All / Any / None of the
// conditions, each one negatable), order and limit, with a live count and the first photos while the user edits
// (recounted 250 ms after the last change, on a worker thread). Edits the smart albums kept on this device
// (`smartAlbum` table); a saved search opens as its rule and is saved as a rule album. create-finish: camera and lens
// conditions match the EXIF that Insights reads from the server; a rule that needs them starts that reading, and the
// builder says how far it got.

#pragma once

#include "core/Session.h"
#include "domain/SmartRule.h"
#include "SessionBound.h"

#include <QObject>
#include <QPointer>
#include <QQmlEngine>
#include <QTimer>
#include <QVariantList>

namespace ncp::ui {

class SmartAlbumBuilder : public QObject, public SessionBound
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ncp::core::Session *session READ session WRITE setSession NOTIFY sessionChanged)
    Q_PROPERTY(QString albumId READ albumId NOTIFY loaded)
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY nameChanged)
    /// `all`, `any`, `none`.
    Q_PROPERTY(QString match READ match WRITE setMatch NOTIFY ruleChanged)
    Q_PROPERTY(bool newestFirst READ newestFirst WRITE setNewestFirst NOTIFY ruleChanged)
    Q_PROPERTY(int limit READ limit WRITE setLimit NOTIFY ruleChanged)
    /// [{type, value, date (from), dateTo, days, negated, label, editable}]
    Q_PROPERTY(QVariantList conditions READ conditions NOTIFY ruleChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(QVariantList firstIds READ firstIds NOTIFY countChanged)
    Q_PROPERTY(bool counting READ counting NOTIFY countChanged)
    Q_PROPERTY(bool canSave READ canSave NOTIFY ruleChanged)
    Q_PROPERTY(QString summary READ summary NOTIFY ruleChanged)
    /// [{type, label}] for the "Add Condition" menu (camera only with cached camera details).
    Q_PROPERTY(QVariantList conditionTypes READ conditionTypes NOTIFY vocabularyChanged)
    Q_PROPERTY(QStringList places READ places NOTIFY vocabularyChanged)
    Q_PROPERTY(QStringList people READ people NOTIFY vocabularyChanged)
    Q_PROPERTY(QStringList tags READ tags NOTIFY vocabularyChanged)
    Q_PROPERTY(QStringList albums READ albums NOTIFY vocabularyChanged)
    // create-finish: the cameras and lenses of the library, and how far reading their details has got.
    Q_PROPERTY(QStringList cameras READ cameras NOTIFY vocabularyChanged)
    Q_PROPERTY(QStringList lenses READ lenses NOTIFY vocabularyChanged)
    Q_PROPERTY(QString cameraNote READ cameraNote NOTIFY cameraChanged)

public:
    explicit SmartAlbumBuilder(QObject *parent = nullptr);
    QString albumId() const { return m_albumId; }
    QString name() const { return m_name; }
    void setName(const QString &name);
    QString match() const;
    void setMatch(const QString &match);
    bool newestFirst() const { return m_rule.newestFirst; }
    void setNewestFirst(bool value);
    int limit() const { return m_rule.limit; }
    void setLimit(int value);
    QVariantList conditions() const;
    int count() const { return m_count; }
    QVariantList firstIds() const { return m_firstIds; }
    bool counting() const { return m_counting; }
    bool canSave() const;
    QString summary() const { return m_rule.summary(); }
    QVariantList conditionTypes() const;
    QStringList places() const { return m_places; }
    QStringList people() const { return m_people; }
    QStringList tags() const { return m_tags; }
    QStringList albums() const { return m_albums; }
    QStringList cameras() const { return m_cameras; }
    QStringList lenses() const { return m_lenses; }
    QString cameraNote() const;

    /// Starts a new smart album (one empty place condition).
    Q_INVOKABLE void startNew();
    /// Loads a smart album; false when there is none.
    Q_INVOKABLE bool load(const QString &id);
    Q_INVOKABLE void addCondition(const QString &type);
    Q_INVOKABLE void removeCondition(int index);
    /// Sets one field of a condition: `value`, `date`, `dateTo` (yyyy-MM-dd), `days`, `negated`, `type`.
    Q_INVOKABLE void setConditionField(int index, const QString &field, const QVariant &value);
    /// Saves; returns the album's id (empty when nothing was saved).
    Q_INVOKABLE QString save();
    /// The rule as JSON (tests, automation).
    Q_INVOKABLE QString ruleJson() const { return m_rule.toJsonString(); }

Q_SIGNALS:
    void sessionChanged();
    void loaded();
    void nameChanged();
    void ruleChanged();
    void countChanged();
    void vocabularyChanged();
    void cameraChanged();

private:
    void changed();
    void recount();
    void loadVocabulary();
    void readCameraDetails();

    void emitSessionChanged() override { Q_EMIT sessionChanged(); }
    void sessionBound() override;
    QString m_albumId;
    QString m_name;
    domain::SmartRule m_rule;
    int m_count = 0;
    QVariantList m_firstIds;
    bool m_counting = false;
    quint64 m_generation = 0;
    QTimer m_debounce;
    QStringList m_places, m_people, m_tags, m_albums;
    bool m_hasCamera = false;
    QStringList m_cameras, m_lenses;
    bool m_readingCamera = false;
};

} // namespace ncp::ui
