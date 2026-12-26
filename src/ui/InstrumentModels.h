// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QColor>
#include <QImage>
#include <QMatrix4x4>
#include <vector>

// What the home screen offers, in the order of its cards.
enum class Place { Guitar, Bass, Voice, Keys, Arrange, Album, Vinyl };
constexpr int kPlaces = 7;

// The instruments of the home screen, built from shapes when the program starts (no model file).
namespace models {

struct Vertex {
    float x, y, z, nx, ny, nz, r, g, b;
    float gloss;          // 0 to 1: varnish; 1 to 2: metal
    float u = 0, v = 0;
};
using Mesh = std::vector<Vertex>;     // triangles, three vertices each

Mesh instrument(Place p);             // about 2 high, centred, facing +z
Mesh card(float w, float h, float depth);   // the edge and the back; its face apart
Mesh cardFace(float w, float h, float z);
QMatrix4x4 pose(Place p);             // how it is held in front of its card

// The colour of a point, as the shader of the home screen computes it too.
QVector3D shade(const QVector3D& base, float gloss, const QVector3D& normal, const QVector3D& toEye);
// Drawn without any graphics card (the plain home screen, the icons), on nothing.
QImage picture(Place p, QSize size, double turn = 0);

} // namespace models
