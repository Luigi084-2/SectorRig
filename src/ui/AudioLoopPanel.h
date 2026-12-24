// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QTimer>
#include <QWidget>

#include "audio/Engine.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QScrollArea;

// The loop of the guitar, the bass and the voice, at the foot of their pages: the same one on the three, so that a
// layer of each can be put over the others.
class AudioLoopPanel : public QWidget {
    Q_OBJECT
public:
    explicit AudioLoopPanel(rt::audio::Engine* engine, QWidget* parent = nullptr);
    void setInstrument(const QString& name) { m_name = name; }
    // Also from the keyboard's transport buttons and pedal.
    void record();
    void play();
    void undo();
    void redo();
    void stop();
    void refresh();

signals:
    void changed();
    void sent();                             // to the arrangement
    void aboutToRecord();

protected:
    void changeEvent(QEvent* e) override;
    bool eventFilter(QObject* o, QEvent* e) override;
    void showEvent(QShowEvent* e) override;

private:
    class Lanes;
    void retranslate();
    void tick();
    void gridEdited();
    void askClear();
    void send();
    rt::audio::Engine* m_engine;
    rt::arrange::AudioLoop& m_loop;
    QString m_name;
    QPushButton *m_record, *m_play, *m_undo, *m_redo, *m_clear, *m_send;
    QComboBox* m_length;
    QLabel *m_title, *m_state, *m_tempoLabel;
    QDoubleSpinBox* m_tempo;
    QCheckBox *m_click, *m_onSound, *m_together;
    QScrollArea* m_scroll;
    Lanes* m_lanes;
    QTimer m_timer;
    bool m_filling = false;
    int m_seen = -1;                         // state and layers last told to the project
};
