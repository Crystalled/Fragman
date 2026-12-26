#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace fragman {

class ConfigManager;

// Keys that work while the window is open: player, editor and pages. HotkeyManager has the ones that work in games.
class WindowKeys final : public QObject {
    Q_OBJECT
    // Name of the action to the key sequences for a QML Shortcut, empty when the user removed the key.
    Q_PROPERTY(QVariantMap keys READ keys NOTIFY changed)
    // Name of the action to " (key)" for the end of a tooltip.
    Q_PROPERTY(QVariantMap tips READ tips NOTIFY changed)
    // Name of the action to the readable key.
    Q_PROPERTY(QVariantMap labels READ labels NOTIFY changed)
    // Groups with a title and their rows for the settings.
    Q_PROPERTY(QVariantList groups READ groups NOTIFY changed)
    Q_PROPERTY(bool customized READ customized NOTIFY changed)

public:
    explicit WindowKeys(ConfigManager* config, QObject* parent = nullptr);

    QVariantMap keys() const;
    QVariantMap tips() const;
    QVariantMap labels() const;
    QVariantList groups() const;
    bool customized() const;

    // Takes the key from a key event, returns false while only Ctrl, Shift or Alt is held.
    Q_INVOKABLE bool assign(const QString& action, int key, int modifiers);
    Q_INVOKABLE void clear(const QString& action);
    Q_INVOKABLE void reset(const QString& action);
    // Takes the place of the group in groups.
    Q_INVOKABLE void resetGroup(int group);

    // Whether this key, let go, ends what holding the play key started.
    bool isPlayKey(int key) const;
    void retranslate() { emit changed(); }

signals:
    void changed();

private:
    QString sequence(const QString& action) const;
    static QString label(const QString& sequence);

    ConfigManager* m_config = nullptr;
};

}
