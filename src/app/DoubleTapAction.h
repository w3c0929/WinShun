#pragma once

#include <QString>
#include <QStringView>

#include <cstdint>

namespace ws::doubletap {

// The key a double tap was of, from the virtual key its release came as:
// "ctrl", "alt" or "shift"; empty for anything else. The listener says the
// left or right key (VK_LCONTROL, VK_RMENU…), the binding the family.
inline QString keyName(std::uint32_t vk)
{
    switch (vk) {
    case 0xA2: // VK_LCONTROL
    case 0xA3: // VK_RCONTROL
        return QStringLiteral("ctrl");
    case 0xA4: // VK_LMENU
    case 0xA5: // VK_RMENU
        return QStringLiteral("alt");
    case 0xA0: // VK_LSHIFT
    case 0xA1: // VK_RSHIFT
        return QStringLiteral("shift");
    }
    return {};
}

// The launcher's tab a double tap opens at, as a binding keeps it: "last"
// (the one left, the scope tab's memory) or one of the tabs.
inline bool validScope(QStringView value)
{
    return value == u"last" || value == u"all" || value == u"files" || value == u"content" || value == u"apps";
}

// Which of the two keys counts for a double tap, as a binding keeps it.
inline bool validSide(QStringView value)
{
    return value == u"both" || value == u"left" || value == u"right";
}

// One gesture has one destination; never simulate a global hotkey to invoke
// a plugin (another application may own it). The original spelling is sent
// through the same authenticated notification as PluginHotkeys.
struct PluginAction {
    QString plugin;
    QString key;
};

inline QString encode(const QString& plugin, const QString& key)
{
    return QStringLiteral("plugin:") + plugin + u'/' + key;
}

inline PluginAction decode(QStringView value)
{
    if (!value.startsWith(u"plugin:"))
        return {};
    const qsizetype slash = value.indexOf(u'/', 7);
    if (slash <= 7 || slash + 1 == value.size() || value.size() > 256)
        return {};
    const QStringView id = value.mid(7, slash - 7);
    if (!id.front().isLetterOrNumber() || !id.back().isLetterOrNumber() || id.contains(u".."))
        return {};
    for (QChar ch : id) {
        if (!ch.isLetterOrNumber() && ch != u'.' && ch != u'-' && ch != u'_')
            return {};
    }
    const QStringView key = value.mid(slash + 1);
    if (key.size() > 64)
        return {};
    for (QChar ch : key) {
        if (!ch.isPrint())
            return {};
    }
    return {id.toString(), key.toString()};
}

inline bool valid(QStringView value)
{
    return value == u"launcher" || value == u"clipboard" || !decode(value).plugin.isEmpty();
}

} // namespace ws::doubletap
