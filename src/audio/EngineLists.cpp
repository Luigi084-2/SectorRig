// SPDX-License-Identifier: GPL-3.0-or-later
// Lists of sounds ("Favourites", "Song A"...): made by the person, kept in the settings (array "soundLists"),
// and what the encoder goes through when one is chosen.
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <algorithm>

#include "Engine.h"

namespace rt::audio {

void Engine::loadSoundLists() {
    QSettings st;
    const int n = st.beginReadArray(QStringLiteral("soundLists"));
    m_lists.clear();
    for (int i = 0; i < n; ++i) {
        st.setArrayIndex(i);
        SoundList l;
        l.name = st.value(QStringLiteral("name")).toString();
        for (const QJsonValue& v : QJsonDocument::fromJson(st.value(QStringLiteral("sounds")).toByteArray()).array())
            l.sounds.push_back(soundFrom(v.toObject()));
        if (!l.name.isEmpty()) m_lists.push_back(std::move(l));
    }
    st.endArray();
    m_activeList = st.value(QStringLiteral("sound/activeList"), -1).toInt();
    if (m_activeList < -1 || m_activeList >= static_cast<int>(m_lists.size())) m_activeList = -1;
}

void Engine::saveSoundLists() const {
    QSettings st;
    st.remove(QStringLiteral("soundLists"));
    st.beginWriteArray(QStringLiteral("soundLists"), static_cast<int>(m_lists.size()));
    for (int i = 0; i < static_cast<int>(m_lists.size()); ++i) {
        st.setArrayIndex(i);
        const SoundList& l = m_lists[static_cast<size_t>(i)];
        QJsonArray a;
        for (const Sound& s : l.sounds) a.append(soundJson(s));
        st.setValue(QStringLiteral("name"), l.name);
        st.setValue(QStringLiteral("sounds"), QJsonDocument(a).toJson(QJsonDocument::Compact));
    }
    st.endArray();
    st.setValue(QStringLiteral("sound/activeList"), m_activeList);
}

void Engine::setActiveList(int list) {
    if (list < -1 || list >= static_cast<int>(m_lists.size())) list = -1;
    if (list == m_activeList) return;
    m_activeList = list;
    saveSoundLists();
    emit soundListsChanged();
}

int Engine::addSoundList(const QString& name) {
    SoundList l;
    l.name = name.trimmed();
    if (l.name.isEmpty()) return -1;
    m_lists.push_back(std::move(l));
    m_activeList = static_cast<int>(m_lists.size()) - 1;
    saveSoundLists();
    emit soundListsChanged();
    return m_activeList;
}

void Engine::renameSoundList(int list, const QString& name) {
    if (list < 0 || list >= static_cast<int>(m_lists.size()) || name.trimmed().isEmpty()) return;
    m_lists[static_cast<size_t>(list)].name = name.trimmed();
    saveSoundLists();
    emit soundListsChanged();
}

void Engine::removeSoundList(int list) {
    if (list < 0 || list >= static_cast<int>(m_lists.size())) return;
    m_lists.erase(m_lists.begin() + list);
    if (m_activeList == list) m_activeList = -1;
    else if (m_activeList > list) --m_activeList;
    saveSoundLists();
    emit soundListsChanged();
}

bool Engine::inList(int list, int sound) const {
    const auto& all = sounds();
    if (list < 0 || list >= static_cast<int>(m_lists.size()) || sound < 0 || sound >= static_cast<int>(all.size())) return false;
    const auto& l = m_lists[static_cast<size_t>(list)].sounds;
    return std::find(l.begin(), l.end(), all[static_cast<size_t>(sound)]) != l.end();
}

bool Engine::addToList(int list, int sound) {
    if (list < 0 || list >= static_cast<int>(m_lists.size()) || sound < 0 || sound >= static_cast<int>(sounds().size())) return false;
    if (inList(list, sound)) return false;
    m_lists[static_cast<size_t>(list)].sounds.push_back(sounds()[static_cast<size_t>(sound)]);
    saveSoundLists();
    emit soundListsChanged();
    return true;
}

void Engine::removeFromList(int list, int position) {
    if (list < 0 || list >= static_cast<int>(m_lists.size())) return;
    auto& l = m_lists[static_cast<size_t>(list)].sounds;
    if (position < 0 || position >= static_cast<int>(l.size())) return;
    l.erase(l.begin() + position);
    saveSoundLists();
    emit soundListsChanged();
}

void Engine::moveInList(int list, int position, int delta) {
    if (list < 0 || list >= static_cast<int>(m_lists.size())) return;
    auto& l = m_lists[static_cast<size_t>(list)].sounds;
    const int to = position + delta;
    if (position < 0 || position >= static_cast<int>(l.size()) || to < 0 || to >= static_cast<int>(l.size())) return;
    std::swap(l[static_cast<size_t>(position)], l[static_cast<size_t>(to)]);
    saveSoundLists();
    emit soundListsChanged();
}

std::vector<int> Engine::browsed() const {
    const auto& all = sounds();
    std::vector<int> order;
    if (m_activeList >= 0 && m_activeList < static_cast<int>(m_lists.size())) {
        for (const Sound& s : m_lists[static_cast<size_t>(m_activeList)].sounds) {
            const auto it = std::find(all.begin(), all.end(), s);   // a sound no longer there (its file gone) is skipped
            if (it != all.end()) order.push_back(static_cast<int>(it - all.begin()));
        }
        if (!order.empty()) return order;
    }
    for (int i = 0; i < static_cast<int>(all.size()); ++i) order.push_back(i);
    return order;
}

} // namespace rt::audio
