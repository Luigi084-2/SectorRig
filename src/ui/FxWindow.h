// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QWidget>
#include <functional>
#include <vector>

#include "arrange/Arrange.h"

class MixHand;
class EqView;
class QLabel;
class QMenu;
class QPushButton;
class QScrollArea;

// The effects of a track, in the order of the sound, beside the mixing desk: stays open while it plays.
class FxWindow : public QWidget {
    Q_OBJECT
public:
    // PART: of a page, not a window of its own (the master of the album).
    FxWindow(rt::arrange::Arrange& a, MixHand* hand, QWidget* parent, bool part = false);
    void setAverages(const std::vector<float>& song, const std::vector<float>& reference);   // see EqView
    void showTrack(int track);
    int track() const { return m_track; }
    void refresh();                       // effects added, taken away, another project
    void tick();
    void fillMenu(QMenu* menu);           // the effects there are

signals:
    void edited();

protected:
    void changeEvent(QEvent* e) override;
    void hideEvent(QHideEvent* e) override;
    bool event(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    void retranslate();
    QWidget* box(const rt::arrange::Fx& f, int index, int count);
    void add(const std::string& id);
    void chooseFile(int fx);
    const rt::arrange::Track* now() const;
    rt::arrange::Arrange& m_arrange;
    MixHand* m_hand;
    int m_track = 0;
    bool m_placed = false, m_part = false;
    std::vector<float> m_song, m_reference;
    QLabel *m_title, *m_empty;
    QPushButton* m_add;
    QMenu* m_menu;
    QScrollArea* m_scroll;
    QString m_built;                      // what is shown
    std::vector<std::function<void()>> m_show;   // each knob, as the engine has it
    std::vector<EqView*> m_curves;
};
