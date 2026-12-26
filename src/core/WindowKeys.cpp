#include "core/WindowKeys.h"

#include "core/ConfigManager.h"

#include <QKeyCombination>
#include <QKeySequence>

#include <algorithm>
#include <array>
#include <functional>

namespace fragman {

namespace {

enum class Scope { Video, Watching, Editing, App };

struct Action {
    const char* name;
    Scope scope;
    const char* key;
    const char* label;
};

constexpr std::array<Action, 29> kActions{{
    {"play", Scope::Video, "Space", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Oynat / duraklat, basılı tutunca 2x")},
    {"markStart", Scope::Video, "I", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Başlangıç noktasını belirle")},
    {"markEnd", Scope::Video, "O", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Bitiş noktasını belirle")},
    {"bookmark", Scope::Video, "B", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Yer imi ekle")},
    {"mute", Scope::Video, "M", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Sesi kapat / aç")},
    {"fullscreen", Scope::Video, "F", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Tam ekran")},
    {"back", Scope::Watching, "Left", QT_TRANSLATE_NOOP("fragman::WindowKeys", "5 saniye geri")},
    {"forward", Scope::Watching, "Right", QT_TRANSLATE_NOOP("fragman::WindowKeys", "5 saniye ileri")},
    {"previous", Scope::Watching, "Shift+Left", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Önceki klip")},
    {"next", Scope::Watching, "Shift+Right", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Sonraki klip")},
    {"slower", Scope::Watching, "S", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Oynatmayı yavaşlat")},
    {"faster", Scope::Watching, "D", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Oynatmayı hızlandır")},
    {"copy", Scope::Watching, "Ctrl+C", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Kopyala")},
    {"undo", Scope::Watching, "Ctrl+Z", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Çizimi geri al")},
    {"frameBack", Scope::Editing, "Left", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Bir kare geri")},
    {"frameForward", Scope::Editing, "Right", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Bir kare ileri")},
    {"editPrevious", Scope::Editing, "Alt+Left", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Önceki öğeyi düzenle")},
    {"editNext", Scope::Editing, "Alt+Right", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Sonraki öğeyi düzenle")},
    {"resetZoom", Scope::Editing, "0", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Yakınlaştırmayı sıfırla")},
    {"save", Scope::Editing, "Ctrl+S", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Kaydet")},
    {"home", Scope::App, "Ctrl+1", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Ana sayfa")},
    {"clips", Scope::App, "Ctrl+2", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Klipler")},
    {"screenshots", Scope::App, "Ctrl+3", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Görüntüler")},
    {"settings", Scope::App, "Ctrl+4", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Ayarlar")},
    {"commands", Scope::App, "Ctrl+K", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Komut paleti")},
    {"search", Scope::App, "Ctrl+F", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Kütüphanede ara")},
    {"remove", Scope::App, "Del", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Sil")},
    {"erase", Scope::App, "Shift+Del", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Kalıcı olarak sil")},
    {"selectAll", Scope::App, "Ctrl+A", QT_TRANSLATE_NOOP("fragman::WindowKeys", "Tümünü seç")},
}};

const QString kSection = QStringLiteral("windowKeys");

bool canMeet(Scope a, Scope b)
{
    return !((a == Scope::Watching && b == Scope::Editing) || (a == Scope::Editing && b == Scope::Watching));
}

void storeStandard(ConfigManager* config, const std::function<bool(const Action&)>& wanted)
{
    for (const Action& action : kActions) {
        if (config && wanted(action)) {
            config->setValue(kSection, QString::fromLatin1(action.name), QString::fromLatin1(action.key));
        }
    }
}

}

WindowKeys::WindowKeys(ConfigManager* config, QObject* parent)
    : QObject(parent)
    , m_config(config)
{
}

QString WindowKeys::sequence(const QString& action) const
{
    const auto it = std::find_if(kActions.begin(), kActions.end(), [&](const Action& a) { return action == QLatin1String(a.name); });
    if (it == kActions.end()) {
        return {};
    }
    const QString standard = QString::fromLatin1(it->key);
    return m_config ? m_config->value(kSection, action, standard).toString() : standard;
}

QVariantMap WindowKeys::keys() const
{
    QVariantMap map;
    for (const Action& action : kActions) {
        const QString name = QString::fromLatin1(action.name);
        const QString keys = sequence(name);
        map.insert(name, keys.isEmpty() ? QStringList() : QStringList{keys});
    }
    return map;
}

QString WindowKeys::label(const QString& sequence)
{
    QStringList parts = QKeySequence(sequence, QKeySequence::PortableText)
                            .toString(QKeySequence::PortableText).split(QLatin1Char('+'), Qt::SkipEmptyParts);
    if (!parts.isEmpty()) {
        QString& key = parts.last();
        if (key == QStringLiteral("Left")) {
            key = QStringLiteral("←");
        } else if (key == QStringLiteral("Right")) {
            key = QStringLiteral("→");
        } else if (key == QStringLiteral("Up")) {
            key = QStringLiteral("↑");
        } else if (key == QStringLiteral("Down")) {
            key = QStringLiteral("↓");
        } else if (key == QStringLiteral("Space")) {
            key = tr("Boşluk");
        }
    }
    return parts.join(QLatin1Char('+'));
}

QVariantMap WindowKeys::labels() const
{
    QVariantMap map;
    for (const Action& action : kActions) {
        const QString name = QString::fromLatin1(action.name);
        map.insert(name, label(sequence(name)));
    }
    return map;
}

QVariantMap WindowKeys::tips() const
{
    QVariantMap map = labels();
    for (QVariant& label : map) {
        label = label.toString().isEmpty() ? QString() : QStringLiteral(" (%1)").arg(label.toString());
    }
    return map;
}

QVariantList WindowKeys::groups() const
{
    const std::array<std::pair<Scope, QString>, 4> titles{{
        {Scope::Video, tr("İzlerken ve düzenlerken")},
        {Scope::Watching, tr("İzlerken")},
        {Scope::Editing, tr("Düzenlerken")},
        {Scope::App, tr("Uygulama içinde")},
    }};
    const QVariantMap names = labels();
    QVariantList groups;
    for (const auto& [scope, title] : titles) {
        QVariantList rows;
        bool changed = false;
        for (const Action& action : kActions) {
            if (action.scope != scope) {
                continue;
            }
            const QString name = QString::fromLatin1(action.name);
            const QString own = sequence(name);
            const bool conflicted = !own.isEmpty() && std::any_of(kActions.begin(), kActions.end(), [&](const Action& other) {
                return &other != &action && canMeet(other.scope, action.scope) && sequence(QString::fromLatin1(other.name)) == own;
            });
            const bool customized = own != QLatin1String(action.key);
            changed = changed || customized;
            rows.append(QVariantMap{
                {QStringLiteral("name"), name},
                {QStringLiteral("label"), tr(action.label)},
                {QStringLiteral("keys"), names.value(name)},
                {QStringLiteral("conflicted"), conflicted},
                {QStringLiteral("customized"), customized},
                {QStringLiteral("standard"), label(QString::fromLatin1(action.key))},
            });
        }
        groups.append(QVariantMap{
            {QStringLiteral("title"), title}, {QStringLiteral("rows"), rows}, {QStringLiteral("customized"), changed}});
    }
    return groups;
}

bool WindowKeys::customized() const
{
    return std::any_of(kActions.begin(), kActions.end(), [this](const Action& action) {
        return sequence(QString::fromLatin1(action.name)) != QLatin1String(action.key);
    });
}

bool WindowKeys::assign(const QString& action, int key, int modifiers)
{
    switch (key) {
    case 0:
    case Qt::Key_unknown:
    case Qt::Key_Control:
    case Qt::Key_Shift:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_Meta:
        return false;
    default:
        break;
    }
    const Qt::KeyboardModifiers held = Qt::KeyboardModifiers(modifiers) &
        (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    // Shift+Tab arrives as a key of its own.
    const Qt::Key pressed = key == Qt::Key_Backtab ? Qt::Key_Tab : static_cast<Qt::Key>(key);
    const QString keys = QKeySequence(QKeyCombination(held, pressed)).toString(QKeySequence::PortableText);
    if (keys.isEmpty() || !m_config) {
        return false;
    }
    m_config->setValue(kSection, action, keys);
    emit changed();
    return true;
}

void WindowKeys::clear(const QString& action)
{
    if (m_config) {
        m_config->setValue(kSection, action, QString());
        emit changed();
    }
}

void WindowKeys::reset(const QString& action)
{
    storeStandard(m_config, [&](const Action& other) { return action == QLatin1String(other.name); });
    emit changed();
}

void WindowKeys::resetGroup(int group)
{
    storeStandard(m_config, [&](const Action& action) { return static_cast<int>(action.scope) == group; });
    emit changed();
}

bool WindowKeys::isPlayKey(int key) const
{
    const QKeySequence play(sequence(QStringLiteral("play")), QKeySequence::PortableText);
    return !play.isEmpty() && play[0].key() == key;
}

}
