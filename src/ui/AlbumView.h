// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QWidget>
#include <cstdint>

#include "arrange/Album.h"

// The whole album along the time, each song as loud as its master will be: click or drag to go there.
class AlbumView : public QWidget {
    Q_OBJECT
public:
    explicit AlbumView(const rt::arrange::Album& a, QWidget* parent = nullptr);
    void setSelected(int id) { if (id != m_selected) { m_selected = id; update(); } }
    void setPosition(int64_t frame);
    QSize sizeHint() const override { return {600, 112}; }

signals:
    void seekWanted(qint64 frame);
    void songClicked(int id);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;

private:
    double xOf(int64_t frame) const;
    int64_t frameAt(double x) const;
    const rt::arrange::Album& m_album;
    int m_selected = 0;
    int64_t m_at = 0;
};
