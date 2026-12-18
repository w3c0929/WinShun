// The self-build's parts of the launcher: the 运行 tray rows, the three pinned
// places and their order, and the scope a double tap opens at.
#include "Launcher.h"
#include "LauncherParts.h"
#include "Query.h"
#include "AppCatalog.h"
#include "FileIconProvider.h"
#include "platform/IniStore.h"
#include "platform/TrayIcons.h"
#include "platform/WindowSearch.h"
#include "TrayPrograms.h"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTimer>

#include <windows.h>
#include <tlhelp32.h>

using namespace Qt::StringLiterals;

namespace ws {

using namespace launcherparts;

namespace {

// The program a notification-area icon belongs to, by the name it shows:
// its own name, or the program's base name inside it ("Filee Filee：…" →
// Filee.exe). The taskbar's UI Automation elements belong to explorer, so
// this is how an icon gets its picture.
// The programs running now, read once: a tray tile looking its own program up
// must not walk every process again.
QStringList processPaths()
{
    QStringList paths;
    const HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return paths;
    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof(entry);
    if (::Process32FirstW(snapshot, &entry)) {
        do {
            const HANDLE process = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
            if (!process)
                continue;
            wchar_t path[32768] {};
            DWORD length = static_cast<DWORD>(sizeof(path) / sizeof(path[0]));
            if (::QueryFullProcessImageNameW(process, 0, path, &length))
                paths.append(QString::fromWCharArray(path, static_cast<int>(length)));
            ::CloseHandle(process);
        } while (::Process32NextW(snapshot, &entry));
    }
    ::CloseHandle(snapshot);
    return paths;
}

QString trayProgramFor(const QString& name, const QString& key, const QStringList& programs)
{
    for (const QString& path : programs) {
        const QString base = QFileInfo(path).completeBaseName();
        if (base.length() < 3 || base.compare(u"explorer"_s, Qt::CaseInsensitive) == 0)
            continue;
        const bool matches = (!key.isEmpty() && key.compare(base, Qt::CaseInsensitive) == 0)
            || name.contains(base, Qt::CaseInsensitive);
        if (matches)
            return path;
    }
    return {};
}

// Letters and digits only, folded: "Claude Code Haha" and
// "claude-code-desktop" share "claudecode".
QString compactName(const QString& text)
{
    QString out;
    out.reserve(text.size());
    for (const QChar ch : text) {
        if (ch.isLetterOrNumber())
            out.append(ch.toLower());
    }
    return out;
}

bool namesLikelySame(const QString& a, const QString& b)
{
    const QString ca = compactName(a);
    const QString cb = compactName(b);
    if (ca.isEmpty() || cb.isEmpty())
        return false;
    if (ca == cb)
        return true;
    const qsizetype limit = qMin(ca.size(), cb.size());
    // A short name that leads the other is the same program: "Argus" and
    // "Argus Argus". Two-letter words ("微信") are too short to mean that.
    if (limit >= 4 && (ca.startsWith(cb) || cb.startsWith(ca)))
        return true;
    qsizetype common = 0;
    while (common < limit && ca[common] == cb[common])
        ++common;
    return common >= 10 && common * 5 >= limit * 3;
}

QString appIconFor(const AppInfo& app, bool dark)
{
    if (app.kind == AppKind::Desktop && !app.target.isEmpty())
        return FileIconProvider::iconUrl(app.target, false);
    return FileIconProvider::appIconUrl(app.id, app.kind != AppKind::Desktop, dark);
}

// A window of the icon's program: its title exactly, the program's name, or
// a long shared lead ("Claude Code Haha" / "claude-code-desktop"). A window
// whose title merely holds a short tray word ("微信 · …", a Sublime window)
// is not the same program.
bool sameTrayWindow(const ws::traysearch::TrayItem& item, const SearchResult& window)
{
    const QString program = QFileInfo(window.target).completeBaseName();
    return window.name.compare(item.name, Qt::CaseInsensitive) == 0
        || namesLikelySame(item.name, window.name)
        || namesLikelySame(item.name, program)
        || (!program.isEmpty() && item.name.contains(program, Qt::CaseInsensitive));
}

bool trayHasWindow(const ws::traysearch::TrayItem& item, const SearchResults& windows)
{
    for (const SearchResult& window : windows) {
        if (sameTrayWindow(item, window))
            return true;
    }
    return false;
}

// The installed app an icon's name stands for: an exact or leading name beats
// one merely found inside the tooltip ("企业微信…" before "微信"), and a
// longer name beats a shorter.
const AppInfo* bestTrayApp(const ws::traysearch::TrayItem& item, const AppList& apps)
{
    const bool keyUsable = item.key.length() >= 3
        || (item.key.length() == 2 && item.key.at(0).unicode() > 0x7F);
    const QString compactItem = compactName(item.name);
    const auto loose = [&](const QString& name) {
        if (name.length() < 2)
            return false;
        // Its whole name in the tooltip, the tooltip's name in it, or the
        // name being exactly the tooltip's first word — never a longer name
        // that merely holds that word ("企业微信" for "微信").
        return name.compare(item.name, Qt::CaseInsensitive) == 0
            || item.name.contains(name, Qt::CaseInsensitive)
            || (keyUsable && name.compare(item.key, Qt::CaseInsensitive) == 0);
    };
    const AppInfo* best = nullptr;
    int bestScore = -1;
    for (const auto& app : apps) {
        const QString compactApp = compactName(app.name);
        int score = -1;
        if (app.name.compare(item.name, Qt::CaseInsensitive) == 0)
            score = 1000 + app.name.length();
        else if (!compactApp.isEmpty() && compactItem.startsWith(compactApp))
            score = 800 + app.name.length();
        else if (loose(app.name))
            score = 100 + app.name.length();
        if (score < 0) {
            for (const QString& other : app.otherNames) {
                if (loose(other)) {
                    score = 80 + other.length();
                    break;
                }
            }
        }
        if (score < 0) {
            for (const auto& alias : app.aliases) {
                if (loose(QString::fromStdString(alias))) {
                    score = 60 + QString::fromStdString(alias).length();
                    break;
                }
            }
        }
        if (score < 0) {
            // What Windows lists the software under ("Microsoft Office LTSC
            // 2024"): below its own names, and never the exact one.
            for (const auto& installed : app.installedNames) {
                if (loose(QString::fromStdString(installed))) {
                    score = 40 + QString::fromStdString(installed).length();
                    break;
                }
            }
        }
        if (score > bestScore) {
            bestScore = score;
            best = &app;
        }
    }
    return best;
}

struct TrayLookup {
    QString icon;
    QString program;
};

// An icon's picture and program: its window's, the running program's own, or
// an installed app of that name; empty when none of them is known.
TrayLookup resolveTray(const ws::traysearch::TrayItem& item, const SearchResults& windows,
    const QStringList& programs, const AppList* apps, bool dark)
{
    for (const SearchResult& window : windows) {
        if (!window.target.isEmpty() && sameTrayWindow(item, window))
            return {FileIconProvider::iconUrl(window.target, false), window.target};
    }
    if (const QString program = trayProgramFor(item.name, item.key, programs); !program.isEmpty())
        return {FileIconProvider::iconUrl(program, false), program};
    if (apps) {
        if (const AppInfo* best = bestTrayApp(item, *apps))
            return {appIconFor(*best, dark),
                best->kind == AppKind::Desktop && !best->target.isEmpty() ? best->target : QString()};
    }
    return {};
}

// The tray icons as a search's own reads them: the walk costs tens of
// milliseconds, and a list typed into asks once per key.
struct TrayWalk {
    QMutex mutex;
    qint64 at = 0;
    QVector<ws::traysearch::TrayItem> items;
};

QVector<ws::traysearch::TrayItem> recentTrayItems()
{
    static const auto walk = std::make_shared<TrayWalk>();
    QMutexLocker lock(&walk->mutex);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (walk->at == 0 || now - walk->at >= 2000) {
        walk->items = ws::traysearch::snapshot();
        walk->at = now;
    }
    return walk->items;
}

// 全部's rows for the notification-area programs the words name: the icons
// 运行 lists, found by typing. A window of the same program among the rows
// already says so, and is not listed twice.
SearchResults traySearchRows(const QString& text, bool regex, const SearchResults& windows,
    const AppList* apps, bool dark)
{
    SearchResults rows;
    const ParsedQuery query = parseQuery(text, regex);
    if (query.isEmpty() || !query.error.isEmpty() || query.hasFilters())
        return rows;
    const NameMatcher matcher(query);
    struct Matched {
        int score;
        ws::traysearch::TrayItem item;
    };
    QVector<Matched> matched;
    for (const ws::traysearch::TrayItem& item : recentTrayItems()) {
        if (trayHasWindow(item, windows))
            continue;
        const int score = matcher.matchName(item.name.toStdString());
        if (score >= 0)
            matched.append({score, item});
    }
    if (matched.isEmpty())
        return rows;
    std::stable_sort(matched.begin(), matched.end(), [](const Matched& a, const Matched& b) {
        return a.score != b.score ? a.score > b.score
                                  : a.item.name.compare(b.item.name, Qt::CaseInsensitive) < 0;
    });
    const QStringList programs = processPaths();
    for (const Matched& m : matched) {
        const TrayLookup lookup = resolveTray(m.item, windows, programs, apps, dark);
        SearchResult row;
        row.name = m.item.name;
        row.app = AppKind::Desktop; // an app in the list's terms; trayApp sends Enter to its icon
        row.trayApp = true;
        row.icon = lookup.icon;
        row.target = lookup.program;
        row.score = m.score;
        row.path = u"winshun-tray:"_s
            + QString::number(static_cast<qulonglong>(qHash(m.item.name + u':' + QString::number(m.item.rect.left())
                + u':' + QString::number(m.item.rect.top()))), 16);
        rows.append(row);
        if (rows.size() >= 8)
            break;
    }
    return rows;
}

} // namespace


void Launcher::setScopeForOpening(Scope scope)
{
    // A tab the settings do not have now: 全部, as setScope has it.
    if (scope == Content && !m_contentEnabled)
        scope = All;
    if (scope == Apps && !appsTab())
        scope = All;
    // Back in 文件: as it was left (文件夹, or the kind chosen kept meanwhile).
    if (scope == Files && m_scope != Folders && m_foldersChosen)
        scope = Folders;
    m_keywordFrom.reset();
    if (scope == m_scope)
        return;
    // Not through setScope: nothing is searched before the first showing,
    // which searches itself (handleShown), as after startOver.
    m_scope = scope;
    emit scopeChanged();
    refreshKeyHints();
}

void Launcher::setStartPlaces(bool home, bool computer, bool documents)
{
    if (m_startPlaceHome == home && m_startPlaceComputer == computer && m_startPlaceDocuments == documents)
        return;
    m_startPlaceHome = home;
    m_startPlaceComputer = computer;
    m_startPlaceDocuments = documents;
    if (m_window && m_window->isVisible() && m_scope == All && searchText().trimmed().isEmpty())
        searchFor("the start places changed");
}

void Launcher::setStartPlacesAtBottom(bool on)
{
    if (m_startPlacesAtBottom == on)
        return;
    m_startPlacesAtBottom = on;
    if (m_window && m_window->isVisible() && m_scope == All && searchText().trimmed().isEmpty())
        searchFor("the start places moved");
}

void Launcher::refreshTray()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_trayRefreshTick != 0 && now - m_trayRefreshTick < 3000)
        return;
    m_trayRefreshTick = now;
    m_trayItems = ws::traysearch::snapshot();
    const qint64 spent = QDateTime::currentMSecsSinceEpoch() - now;
    if (spent >= 50)
        qWarning("WinShun: tray snapshot took %lld ms", static_cast<long long>(spent));
}

bool Launcher::trayMatchesWindow(const ws::traysearch::TrayItem& item, const SearchResults& windows) const
{
    return trayHasWindow(item, windows);
}

QString Launcher::trayIconFor(const ws::traysearch::TrayItem& item, const SearchResults& windows,
    const QStringList& programs) const
{
    const std::shared_ptr<const AppList> apps = m_apps->apps();
    const bool dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    return resolveTray(item, windows, programs, apps.get(), dark).icon;
}

QString Launcher::trayProgramPathFor(const ws::traysearch::TrayItem& item, const SearchResults& windows,
    const QStringList& programs) const
{
    const std::shared_ptr<const AppList> apps = m_apps->apps();
    const bool dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    return resolveTray(item, windows, programs, apps.get(), dark).program;
}

QVariantList Launcher::trayApps() const
{    QVariantList list;
    if (m_appsView != RunningApps)
        return list;
    // A picture from the window it belongs to, the running program, or an
    // installed app of that name; none: the tile shows its glyph.
    const SearchResults windows = windowsearch::snapshot(windowsearch::Own::Included); // our own window too
    const std::shared_ptr<const AppList> apps = m_apps->apps();
    for (const int index : m_trayShown) {
        if (index < 0 || index >= static_cast<int>(m_trayItems.size()))
            continue;
        const ws::traysearch::TrayItem& item = m_trayItems[index];
        QString icon;
        // A window's, a running program's or an installed app's own picture.
        if (icon.isEmpty()) {
            for (const SearchResult& window : windows) {
                const QString program = QFileInfo(window.target).completeBaseName();
                if (window.name.compare(item.name, Qt::CaseInsensitive) == 0
                    || (!item.key.isEmpty() && window.name.contains(item.key, Qt::CaseInsensitive))
                    || (!program.isEmpty()
                        && (item.key.compare(program, Qt::CaseInsensitive) == 0
                            || item.name.contains(program, Qt::CaseInsensitive)))) {
                    icon = FileIconProvider::iconUrl(window.target, false);
                    break;
                }
            }
        }
        if (icon.isEmpty()) {
            if (const QString program = trayProgramFor(item.name, item.key, processPaths()); !program.isEmpty())
                icon = FileIconProvider::iconUrl(program, false);
        }
        if (icon.isEmpty() && apps) {
            const bool dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
            const bool keyUsable = item.key.length() >= 3
                || (item.key.length() == 2 && item.key.at(0).unicode() > 0x7F);
            const auto matches = [&](const QString& name) {
                if (name.length() < 2)
                    return false;
                return name.compare(item.name, Qt::CaseInsensitive) == 0
                    || item.name.contains(name, Qt::CaseInsensitive)
                    || (keyUsable && name.contains(item.key, Qt::CaseInsensitive));
            };
            for (const auto& app : *apps) {
                bool hit = matches(app.name);
                if (!hit) {
                    for (const QString& other : app.otherNames) {
                        if (matches(other)) { hit = true; break; }
                    }
                }
                if (!hit) {
                    for (const auto& alias : app.aliases) {
                        if (matches(QString::fromStdString(alias))) { hit = true; break; }
                    }
                }
                if (hit) {
                    icon = app.kind == AppKind::Desktop
                        ? FileIconProvider::iconUrl(app.target, false)
                        : FileIconProvider::appIconUrl(app.id, true, dark);
                    break;
                }
            }
        }
        list.append(QVariantMap {{u"name"_s, item.name}, {u"subtitle"_s, item.subtitle},
            {u"icon"_s, icon}, {u"index"_s, index}});
    }
    return list;
}

void Launcher::activateTray(int index)
{
    if (index < 0 || index >= static_cast<int>(m_trayShown.size()))
        return;
    const int item = m_trayShown[index];
    if (item < 0 || item >= static_cast<int>(m_trayItems.size()))
        return;
    ws::traysearch::activate(m_trayItems[item], m_trayDoubleClick.contains(m_trayItems[item].key), nullptr);
}

void Launcher::rememberTrayDoubleClick(const QString& key)
{
    if (key.isEmpty() || m_trayDoubleClick.contains(key))
        return;
    m_trayDoubleClick.insert(key);
    if (!m_stateFile.isEmpty()) {
        QStringList list(m_trayDoubleClick.cbegin(), m_trayDoubleClick.cend());
        list.sort();
        QSettings(m_stateFile, QSettings::IniFormat).setValue(u"Run/TrayDoubleClick"_s, list);
    }
}

void Launcher::trayMenu(int index)
{
    if (index < 0 || index >= static_cast<int>(m_trayShown.size()))
        return;
    const int item = m_trayShown[index];
    if (item < 0 || item >= static_cast<int>(m_trayItems.size()))
        return;
    ws::traysearch::showMenu(m_trayItems[item]);
}

QVariantList Launcher::trayMenuItems(int index)
{
    m_trayMenuNames.clear();
    if (index < 0 || index >= static_cast<int>(m_trayShown.size()))
        return {};
    const int at = m_trayShown[index];
    if (at < 0 || at >= static_cast<int>(m_trayItems.size()))
        return {};
    const QVector<ws::traysearch::TrayMenuItem> items = ws::traysearch::openMenu(m_trayItems[at]);
    QVariantList list;
    for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        m_trayMenuNames.append(items[i].name);
        list.append(QVariantMap {{u"action"_s, i}, {u"text"_s, items[i].name}, {u"enabled"_s, items[i].enabled}});
    }
    return list;
}

void Launcher::chooseTrayMenuItem(int index, int item)
{
    if (index < 0 || index >= static_cast<int>(m_trayShown.size()))
        return;
    const int at = m_trayShown[index];
    if (at < 0 || at >= static_cast<int>(m_trayItems.size()))
        return;
    ws::traysearch::chooseMenuItem(m_trayItems[at], m_trayMenuNames, item);
}

void Launcher::copyTrayTitle(int index)
{
    if (index < 0 || index >= static_cast<int>(m_trayShown.size()))
        return;
    const int at = m_trayShown[index];
    if (at < 0 || at >= static_cast<int>(m_trayItems.size()))
        return;
    QGuiApplication::clipboard()->setText(m_trayItems[at].name);
    flash(tr("已复制窗口标题"));
}

} // namespace ws
