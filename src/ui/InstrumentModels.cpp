// SPDX-License-Identifier: GPL-3.0-or-later
#include "InstrumentModels.h"

#include <QPainter>
#include <QPointF>
#include <QQuaternion>
#include <algorithm>
#include <cmath>
#include <functional>

namespace models {

namespace {

constexpr float kPi = 3.14159265f;
using V = QVector3D;
V rgb(unsigned c) { return {float((c >> 16) & 255) / 255, float((c >> 8) & 255) / 255, float(c & 255) / 255}; }
const V kSteel = rgb(0xd8dbe0), kGold = rgb(0xe0b860), kBlack = rgb(0x17181b), kIvory = rgb(0xf3efe4);

struct Builder {
    Mesh out;
    QMatrix4x4 at;                    // applied to what is added

    void tri(const V& a, const V& b, const V& c, const V& na, const V& nb, const V& nc, const V& ca, const V& cb, const V& cc, float gloss) {
        const V* p[3] = {&a, &b, &c};
        const V* n[3] = {&na, &nb, &nc};
        const V* k[3] = {&ca, &cb, &cc};
        for (int i = 0; i < 3; ++i) {
            const V q = at.map(*p[i]), m = at.mapVector(*n[i]).normalized();
            out.push_back({q.x(), q.y(), q.z(), m.x(), m.y(), m.z(), k[i]->x(), k[i]->y(), k[i]->z(), gloss});
        }
    }
    void quad(const V& a, const V& b, const V& c, const V& d, const V& na, const V& nb, const V& nc, const V& nd, const V& color, float gloss) {
        tri(a, b, c, na, nb, nc, color, color, color, gloss);
        tri(a, c, d, na, nc, nd, color, color, color, gloss);
    }
    // A box with bevelled edges (they catch the light).
    void box(const V& c, const V& size, const V& color, float gloss, float bevel = .006f) {
        const V h = size / 2;
        const float b = std::min({bevel, h.x() * .5f, h.y() * .5f, h.z() * .5f});
        for (int axis = 0; axis < 3; ++axis) for (int s = -1; s <= 1; s += 2) {
            const int u = (axis + 1) % 3, v = (axis + 2) % 3;
            const auto point = [&](float su, float sv) { V p; p[axis] = s * h[axis]; p[u] = su * (h[u] - b); p[v] = sv * (h[v] - b); return c + p; };
            V n; n[axis] = float(s);
            quad(point(-1, -1), point(1, -1), point(1, 1), point(-1, 1), n, n, n, n, color, gloss);
            for (int t = -1; t <= 1; t += 2) {   // each edge once: from its lower axis
                if (u < axis) continue;
                V a, d, e, f, m;
                a[axis] = s * h[axis]; a[u] = t * (h[u] - b); a[v] = -(h[v] - b);
                d = a; d[v] = h[v] - b;
                e[axis] = s * (h[axis] - b); e[u] = t * h[u]; e[v] = h[v] - b;
                f = e; f[v] = -(h[v] - b);
                m[axis] = float(s); m[u] = float(t);
                quad(c + a, c + d, c + e, c + f, m, m, m, m, color, gloss);
            }
            if (v > axis || u > axis) for (int t = -1; t <= 1; t += 2) {
                if (v < axis) continue;
                V a, d, e, f, m;
                a[axis] = s * h[axis]; a[v] = t * (h[v] - b); a[u] = -(h[u] - b);
                d = a; d[u] = h[u] - b;
                e[axis] = s * (h[axis] - b); e[v] = t * h[v]; e[u] = h[u] - b;
                f = e; f[u] = -(h[u] - b);
                m[axis] = float(s); m[v] = float(t);
                quad(c + a, c + d, c + e, c + f, m, m, m, m, color, gloss);
            }
        }
    }
    // Turned around the y axis: (radius, height) from the bottom up.
    void lathe(const std::vector<QPointF>& profile, int sides, const V& color, float gloss, const V& centre = {}) {
        const int n = static_cast<int>(profile.size());
        std::vector<QPointF> normal(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            const QPointF d = profile[size_t(std::min(n - 1, i + 1))] - profile[size_t(std::max(0, i - 1))];
            const double l = std::hypot(d.x(), d.y()) + 1e-9;
            normal[size_t(i)] = {d.y() / l, -d.x() / l};
        }
        for (int i = 0; i + 1 < n; ++i) for (int k = 0; k < sides; ++k) {
            const auto make = [&](int j, int s, V& p, V& m) {
                const float a = 2 * kPi * float(s) / float(sides), ca = std::cos(a), sa = std::sin(a);
                const QPointF q = profile[size_t(j)], w = normal[size_t(j)];
                p = centre + V(float(q.x()) * ca, float(q.y()), float(q.x()) * sa);
                m = V(float(w.x()) * ca, float(w.y()), float(w.x()) * sa);
            };
            V a, b, c, d, na, nb, nc, nd;
            make(i, k, a, na); make(i, k + 1, b, nb); make(i + 1, k + 1, c, nc); make(i + 1, k, d, nd);
            quad(a, b, c, d, na, nb, nc, nd, color, gloss);
        }
    }
    // A knob or a peg standing on the plane z = 0, rounded at its top.
    void button(float x, float y, float z, float radius, float height, const V& color, float gloss, int sides = 24) {
        const QMatrix4x4 before = at;
        at.translate(x, y, z);
        at.rotate(90, 1, 0, 0);
        const double r = radius, h = height;
        lathe({{r, 0}, {r, h * .8}, {r * .97, h * .92}, {r * .86, h}, {0, h}}, sides, color, gloss);
        at = before;
    }
    void rod(const V& a, const V& b, float radius, const V& color, float gloss, int sides = 8) {
        const V d = b - a;
        const QMatrix4x4 before = at;
        at.translate(a);
        at.rotate(QQuaternion::rotationTo({0, 1, 0}, d.normalized()));
        lathe({{radius, 0}, {radius, d.length()}}, sides, color, gloss);
        at = before;
    }
    // A flat shape with rounded edges, from z0 to z1. COLOR: of each point of the front, from its distance to the edge.
    void plate(std::vector<QPointF> p, float z0, float z1, float round, const std::function<V(float)>& color, const V& side, float gloss) {
        double area = 0;
        const size_t n = p.size();
        for (size_t i = 0; i < n; ++i) area += p[i].x() * p[(i + 1) % n].y() - p[(i + 1) % n].x() * p[i].y();
        if (area < 0) std::reverse(p.begin(), p.end());
        std::vector<QPointF> out2(n);
        for (size_t i = 0; i < n; ++i) {
            const QPointF d = p[(i + 1) % n] - p[(i + n - 1) % n];
            const double l = std::hypot(d.x(), d.y()) + 1e-9;
            out2[i] = {d.y() / l, -d.x() / l};
        }
        constexpr int kRings = 5;
        const auto ring = [&](int k, size_t i, V& pos, V& nor) {   // 0: the side, to kRings: the front
            const float a = float(k) / kRings * kPi / 2, in = round * (1 - std::cos(a));
            const QPointF q = p[i] - out2[i] * in;
            pos = V(float(q.x()), float(q.y()), z1 - round + round * std::sin(a));
            nor = V(float(out2[i].x()) * std::cos(a), float(out2[i].y()) * std::cos(a), std::sin(a));
        };
        for (size_t i = 0; i < n; ++i) {
            const size_t j = (i + 1) % n;
            const V ni(float(out2[i].x()), float(out2[i].y()), 0), nj(float(out2[j].x()), float(out2[j].y()), 0);
            quad(V(float(p[i].x()), float(p[i].y()), z0), V(float(p[j].x()), float(p[j].y()), z0), V(float(p[j].x()), float(p[j].y()), z1 - round), V(float(p[i].x()), float(p[i].y()), z1 - round), ni, nj, nj, ni, side, gloss);
            for (int k = 0; k < kRings; ++k) {
                V a, b, c, d, na, nb, nc, nd;
                ring(k, i, a, na); ring(k, j, b, nb); ring(k + 1, j, c, nc); ring(k + 1, i, d, nd);
                quad(a, b, c, d, na, nb, nc, nd, side, gloss);
            }
        }
        std::vector<QPointF> cap(n);
        for (size_t i = 0; i < n; ++i) cap[i] = p[i] - out2[i] * double(round);
        const auto distance = [&](const QPointF& q) {
            double best = 9;
            for (size_t i = 0; i < n; ++i) {
                const QPointF a = cap[i], d = cap[(i + 1) % n] - a;
                const double t = std::clamp(QPointF::dotProduct(q - a, d) / (QPointF::dotProduct(d, d) + 1e-12), 0.0, 1.0);
                const QPointF e = q - a - d * t;
                best = std::min(best, std::hypot(e.x(), e.y()));
            }
            return float(best);
        };
        const V front(0, 0, 1), back(0, 0, -1);
        // Cut again until small: the colour changes over the shape.
        const std::function<void(QPointF, QPointF, QPointF, int)> fill = [&](QPointF a, QPointF b, QPointF c, int depth) {
            const auto l = [](QPointF u, QPointF v) { return std::hypot(u.x() - v.x(), u.y() - v.y()); };
            const double ab = l(a, b), bc = l(b, c), ca = l(c, a);
            if (color && depth < 14 && std::max({ab, bc, ca}) > .07) {
                if (ab >= bc && ab >= ca) { const QPointF m = (a + b) / 2; fill(a, m, c, depth + 1); fill(m, b, c, depth + 1); }
                else if (bc >= ca) { const QPointF m = (b + c) / 2; fill(a, b, m, depth + 1); fill(a, m, c, depth + 1); }
                else { const QPointF m = (c + a) / 2; fill(a, b, m, depth + 1); fill(m, b, c, depth + 1); }
                return;
            }
            const auto v3 = [&](QPointF q) { return V(float(q.x()), float(q.y()), z1); };
            const auto col = [&](QPointF q) { return color ? color(distance(q)) : side; };
            tri(v3(a), v3(b), v3(c), front, front, front, col(a), col(b), col(c), gloss);
        };
        // Ear clipping.
        std::vector<size_t> left(n);
        for (size_t i = 0; i < n; ++i) left[i] = i;
        const auto cross = [](QPointF a, QPointF b, QPointF c) { return (b.x() - a.x()) * (c.y() - a.y()) - (b.y() - a.y()) * (c.x() - a.x()); };
        for (size_t guard = 0; left.size() > 2 && guard < 40 * n * n;) {
            bool cut = false;
            for (size_t i = 0; i < left.size(); ++i, ++guard) {
                const size_t m = left.size(), ia = left[(i + m - 1) % m], ib = left[i], ic = left[(i + 1) % m];
                const QPointF a = cap[ia], b = cap[ib], c = cap[ic];
                if (cross(a, b, c) <= 0) continue;
                bool empty = true;
                for (const size_t k : left) if (k != ia && k != ib && k != ic && cross(a, b, cap[k]) >= 0 && cross(b, c, cap[k]) >= 0 && cross(c, a, cap[k]) >= 0) { empty = false; break; }
                if (!empty) continue;
                fill(a, b, c, 0);
                const auto z = [&](size_t k) { return V(float(p[k].x()), float(p[k].y()), z0); };
                tri(z(ia), z(ic), z(ib), back, back, back, side, side, side, gloss);
                left.erase(left.begin() + std::ptrdiff_t(i));
                cut = true;
                break;
            }
            if (!cut) {   // the edge crosses itself somewhere: a corner taken all the same, no hole
                const size_t ia = left[0], ib = left[1], ic = left[2];
                fill(cap[ia], cap[ib], cap[ic], 0);
                left.erase(left.begin() + 1);
            }
        }
    }
};

std::vector<QPointF> curve(const std::vector<QPointF>& c, int steps) {   // closed, through every point
    std::vector<QPointF> out;
    const size_t n = c.size();
    for (size_t i = 0; i < n; ++i) for (int k = 0; k < steps; ++k) {
        const QPointF a = c[(i + n - 1) % n], b = c[i], d = c[(i + 1) % n], e = c[(i + 2) % n];
        const double t = double(k) / steps;
        out.push_back(.5 * (2 * b + (d - a) * t + (2 * a - 5 * b + 4 * d - e) * t * t + (3 * b - a - 3 * d + e) * t * t * t));
    }
    return out;
}
std::vector<QPointF> rounded(double w, double h, double r, int steps = 8) {
    std::vector<QPointF> out;
    for (int q = 0; q < 4; ++q) for (int k = 0; k <= steps; ++k) {
        const double a = (q + double(k) / steps) * kPi / 2;
        out.push_back({(q == 0 || q == 3 ? 1 : -1) * (w / 2 - r) + r * std::cos(a), (q < 2 ? 1 : -1) * (h / 2 - r) + r * std::sin(a)});
    }
    return out;
}
V mix(const V& a, const V& b, float t) { t = std::clamp(t, 0.0f, 1.0f); return a + (b - a) * t; }

// Neck, frets, strings, pegs: the same for the guitar and the bass, other sizes.
void neck(Builder& b, float nut, float bridge, float wNut, float wBody, int strings, int frets, const V& wood, const V& board, float zTop) {
    const float scale = nut - bridge, end = nut - scale * (1 - std::pow(2.0f, -(float(frets) + .6f) / 12));
    const auto width = [&](float y) { return wNut + (wBody - wNut) * (nut - y) / (nut - end); };
    b.plate({{-wNut / 2, nut}, {wNut / 2, nut}, {wBody / 2, end}, {-wBody / 2, end}}, zTop - .075f, zTop - .018f, .012f, nullptr, wood, .55f);
    b.plate({{-wNut / 2, nut}, {wNut / 2, nut}, {wBody / 2, end}, {-wBody / 2, end}}, zTop - .02f, zTop, .004f, nullptr, board, .3f);
    for (int f = 1; f <= frets; ++f) {
        const float y = nut - scale * (1 - std::pow(2.0f, -float(f) / 12)), y0 = nut - scale * (1 - std::pow(2.0f, -float(f - 1) / 12));
        b.box({0, y, zTop + .002f}, {width(y) - .004f, .007f, .008f}, kSteel, 1.7f, .002f);
        const int m = f % 12;
        if (m == 3 || m == 5 || m == 7 || m == 9) b.button(0, (y + y0) / 2, zTop - .004f, .012f, .006f, kIvory, .5f, 12);
        if (m == 0) for (const float x : {-.026f, .026f}) b.button(x, (y + y0) / 2, zTop - .004f, .012f, .006f, kIvory, .5f, 12);
    }
    b.box({0, nut + .008f, zTop + .003f}, {wNut, .018f, .026f}, kIvory, .5f);
    for (int s = 0; s < strings; ++s) {
        const float t = strings > 1 ? float(s) / float(strings - 1) - .5f : 0, r = (strings == 4 ? .0042f : .0026f) * (1.25f - t * .6f);
        b.rod({t * wNut * .8f, nut, zTop + .017f}, {t * wBody * .98f, bridge, zTop + .024f}, r, strings == 4 ? kGold : kSteel, 1.6f, 6);
    }
}

Mesh guitar() {
    Builder b;
    b.at.scale(.83f);
    b.at.translate(0, -.54f, 0);
    const auto body = curve({{.08, .33}, {.15, .24}, {.24, .36}, {.33, .4}, {.35, .3}, {.285, .1}, {.375, -.2}, {.28, -.46}, {.02, -.54}, {-.26, -.46}, {-.39, -.18}, {-.29, .1}, {-.37, .36}, {-.35, .52}, {-.24, .5}, {-.15, .3}, {-.08, .33}}, 10);
    const V centre = rgb(0xff9a26), rim = rgb(0x6b1405);
    b.plate(body, -.09f, .05f, .028f, [&](float d) { return mix(rim, mix(rgb(0xd6480c), centre, (d - .07f) / .1f), d / .075f); }, rgb(0x3a0a04), .95f);
    b.plate(curve({{.09, .19}, {.19, .24}, {.225, .1}, {.24, -.08}, {.31, -.2}, {.27, -.34}, {.15, -.38}, {.125, -.29}, {-.125, -.29}, {-.2, -.12}, {-.2, .1}, {-.24, .3}, {-.13, .24}}, 6), .045f, .058f, .004f, nullptr, kIvory, .55f);
    for (const auto& [y, h] : {std::pair{.06f, .062f}, {-.09f, .062f}, {-.235f, .085f}}) {
        b.box({0, y, .07f}, {.2f, h, .036f}, kBlack, .4f);
        for (int s = 0; s < 6; ++s) b.button((float(s) - 2.5f) * .028f, y, .086f, .008f, .006f, kSteel, 1.8f, 10);
    }
    b.box({0, -.34f, .066f}, {.21f, .075f, .024f}, kSteel, 1.8f);
    for (int s = 0; s < 6; ++s) b.box({(float(s) - 2.5f) * .029f, -.33f, .082f}, {.02f, .05f, .018f}, kSteel, 1.8f, .004f);
    b.rod({.07f, -.36f, .08f}, {.2f, -.13f, .14f}, .008f, kSteel, 1.8f, 10);   // the arm
    for (const auto& [x, y] : {std::pair{.2f, -.24f}, {.255f, -.31f}, {.17f, -.33f}}) b.button(x - .005f, y + .015f, .055f, .03f, .038f, kBlack, .7f);
    neck(b, 1.3f, -.32f, .095f, .118f, 6, 22, rgb(0xd9a35c), rgb(0x3a2014), .078f);
    b.plate(curve({{-.05, 1.3}, {.05, 1.3}, {.062, 1.38}, {.05, 1.52}, {.075, 1.63}, {.02, 1.68}, {-.05, 1.62}, {-.085, 1.42}, {-.075, 1.35}}, 8), .0f, .05f, .01f, nullptr, rgb(0xd9a35c), .7f);
    for (int s = 0; s < 6; ++s) {
        const float y = 1.37f + float(s) * .046f, x = -.045f + float(s) * .008f;
        b.button(x, y, .05f, .012f, .035f, kSteel, 1.8f, 12);
        b.rod({x - .03f, y, .025f}, {x - .085f, y, .025f}, .006f, kSteel, 1.8f);
        b.box({x - .1f, y, .025f}, {.036f, .026f, .016f}, kSteel, 1.7f, .005f);
    }
    return b.out;
}

Mesh bass() {
    Builder b;
    b.at.scale(.75f);
    b.at.translate(0, -.68f, 0);
    const auto body = curve({{.08, .28}, {.16, .16}, {.25, .26}, {.34, .3}, {.365, .2}, {.3, -.02}, {.385, -.29}, {.25, -.52}, {-.02, -.56}, {-.28, -.5}, {-.4, -.24}, {-.305, .06}, {-.385, .38}, {-.38, .57}, {-.27, .56}, {-.17, .3}, {-.08, .29}}, 10);
    b.plate(body, -.09f, .055f, .03f, [&](float d) { return mix(rgb(0x041a44), rgb(0x1673ff), d / .15f); }, rgb(0x04122e), .97f);
    for (const float y : {.0f, -.2f}) {
        b.box({0, y, .074f}, {.215f, .062f, .036f}, kBlack, .5f);
        for (int s = 0; s < 8; ++s) b.button((float(s / 2) - 1.5f) * .045f + (s % 2 ? .009f : -.009f), y, .09f, .007f, .006f, kSteel, 1.8f, 10);
    }
    b.box({0, -.4f, .07f}, {.22f, .11f, .022f}, kGold, 1.8f);
    for (int s = 0; s < 4; ++s) b.box({(float(s) - 1.5f) * .047f, -.385f, .09f}, {.036f, .06f, .022f}, kGold, 1.8f, .005f);
    for (const auto& [x, y] : {std::pair{.235f, -.18f}, {.27f, -.27f}, {.25f, -.36f}}) b.button(x, y, .055f, .032f, .042f, kGold, 1.75f);
    neck(b, 1.58f, -.38f, .092f, .125f, 4, 21, rgb(0x8a5a33), rgb(0x20130d), .082f);
    b.plate(curve({{-.048, 1.58}, {.048, 1.58}, {.08, 1.7}, {.06, 1.9}, {.07, 2.02}, {0, 2.07}, {-.07, 2.0}, {-.09, 1.75}, {-.07, 1.65}}, 8), .0f, .05f, .01f, [](float) { return rgb(0x0f55c8); }, rgb(0x04122e), .9f);
    for (int s = 0; s < 4; ++s) {
        const float y = 1.68f + float(s) * .09f, x = -.035f + float(s) * .008f;
        b.button(x, y, .05f, .019f, .04f, kGold, 1.8f, 14);
        b.rod({x - .03f, y, .025f}, {x - .1f, y, .025f}, .008f, kGold, 1.8f);
        b.box({x - .125f, y, .025f}, {.055f, .05f, .018f}, kGold, 1.7f, .008f);
    }
    return b.out;
}

Mesh voice() {
    Builder b;
    b.at.translate(0, .1f, 0);
    b.lathe({{0, -.95}, {.075, -.95}, {.085, -.93}, {.088, -.7}, {.115, -.1}, {.15, .1}, {.165, .16}}, 48, rgb(0x24262c), .55f);
    b.lathe({{.09, -.72}, {.098, -.71}, {.1, -.67}, {.093, -.66}}, 48, rgb(0xf04f8b), .9f);
    b.lathe({{.16, .15}, {.19, .16}, {.196, .19}, {.196, .23}, {.185, .25}}, 48, kSteel, 1.8f);
    b.box({0, -.25f, .108f}, {.05f, .13f, .03f}, rgb(0x0c0d0f), .4f, .01f);
    b.box({0, -.225f, .125f}, {.026f, .05f, .022f}, rgb(0xf04f8b), .7f, .006f);
    // The grille: a dark ball inside, a net of wires around it.
    const float r = .27f, cy = .45f;
    std::vector<QPointF> ball;
    for (int i = 0; i <= 20; ++i) { const double a = -kPi / 2 + kPi * i / 20; ball.push_back({(r - .014) * std::cos(a), (r - .014) * std::sin(a)}); }
    b.lathe(ball, 32, rgb(0x2b2d33), .1f, {0, cy, 0});
    const auto on = [&](double lat, double lon, double rr) { return V(float(rr * std::cos(lat) * std::cos(lon)), cy + float(rr * std::sin(lat)), float(rr * std::cos(lat) * std::sin(lon))); };
    const V wire = rgb(0xc3c7cf);
    constexpr int kTurns = 34;
    for (int s = -1; s <= 1; s += 2) for (int k = 0; k < kTurns; ++k) for (int i = 0; i < 24; ++i) {   // two crossing spirals
        const double a0 = -1.2 + 2.7 * i / 24, a1 = -1.2 + 2.7 * (i + 1) / 24, base = 2 * kPi * k / kTurns;
        b.rod(on(a0, base + s * a0 * .7, r), on(a1, base + s * a1 * .7, r), .0052f, wire, 1.55f, 5);
    }
    b.lathe({{r + .002, -.022}, {r + .016, -.014}, {r + .016, .014}, {r + .002, .022}}, 56, kSteel, 1.8f, {0, cy, 0});
    V last(0, -.94f, 0);   // the cable
    for (int i = 1; i <= 26; ++i) {
        const float t = float(i) / 26;
        const V p(.36f * t * t + .05f * std::sin(t * 5), -.94f - .5f * t + .28f * t * t, -.06f * t);
        b.rod(last, p, .021f, rgb(0x101114), .5f, 10);
        last = p;
    }
    return b.out;
}

Mesh keys() {
    Builder b;
    b.plate(rounded(1.72, .98, .07), -.09f, .03f, .025f, nullptr, rgb(0x24272d), .5f);
    b.box({-.853f, 0, -.03f}, {.03f, .9f, .1f}, rgb(0xa8683a), .6f, .01f);
    b.box({.853f, 0, -.03f}, {.03f, .9f, .1f}, rgb(0xa8683a), .6f, .01f);
    b.box({0, -.2f, .012f}, {1.6f, .53f, .05f}, rgb(0x0b0c0e), .3f);
    constexpr int kWhite = 15;
    const float w = 1.58f / kWhite;
    for (int i = 0; i < kWhite; ++i) b.box({-.79f + (float(i) + .5f) * w, -.205f, .055f}, {w - .006f, .5f, .06f}, kIvory, .75f, .008f);
    for (int i = 0; i + 1 < kWhite; ++i) {
        const int n = i % 7;
        if (n != 2 && n != 6) b.box({-.79f + float(i + 1) * w, -.12f, .095f}, {w * .56f, .32f, .06f}, rgb(0x121316), .85f, .01f);
    }
    b.box({-.52f, .27f, .036f}, {.3f, .2f, .02f}, rgb(0x06080a), .9f);   // the display
    for (int i = 0; i < 4; ++i) b.box({-.63f + float(i) * .062f, .25f + float(i % 2) * .02f, .048f}, {.04f, .035f + float(i) * .018f, .004f}, rgb(0x33e6a4), .1f, .001f);
    for (int i = 0; i < 8; ++i) {
        const float x = -.26f + float(i % 4) * .1f, y = .35f - float(i / 4) * .11f;
        b.button(x, y, .03f, .032f, .05f, rgb(0x3a3e46), .6f);
        b.box({x, y + .02f, .081f}, {.006f, .02f, .004f}, rgb(0x33e6a4), .1f, .001f);
    }
    static const unsigned lights[] = {0xff8a1f, 0xff5b3a, 0xf04f8b, 0xb45cff, 0x3d8bff, 0x22c3f0, 0x22c38e, 0xc8e04a};
    for (int i = 0; i < 8; ++i) b.box({.23f + float(i % 4) * .125f, .355f - float(i / 4) * .125f, .042f}, {.105f, .105f, .03f}, rgb(lights[i]), .5f, .01f);
    b.box({.74f, .29f, .05f}, {.05f, .22f, .03f}, rgb(0x0b0c0e), .3f);
    b.button(.74f, .3f, .05f, .02f, .03f, kSteel, 1.6f);
    return b.out;
}

Mesh desk() {
    Builder b;
    b.plate(rounded(1.3, 1.62, .07), -.1f, .02f, .025f, nullptr, rgb(0x2c3038), .5f);
    b.box({-.642f, 0, -.03f}, {.035f, 1.5f, .13f}, rgb(0x9a5c30), .6f, .01f);
    b.box({.642f, 0, -.03f}, {.035f, 1.5f, .13f}, rgb(0x9a5c30), .6f, .01f);
    static const unsigned colors[] = {0xff8a1f, 0x3d8bff, 0xf04f8b, 0x22c38e, 0x9aa4b2, 0xffd14d};
    static const float level[] = {.1f, -.05f, .16f, .02f, -.14f, .12f};
    for (int c = 0; c < 6; ++c) {
        const float x = -.53f + float(c) * .2f + (c == 5 ? .04f : 0);
        b.box({x, .0f, .021f}, {.17f, 1.5f, .006f}, rgb(c == 5 ? 0x3d434e : 0x363b45), .4f, .002f);
        const int lit = 9 - (c * 5) % 4;
        for (int l = 0; l < 12; ++l) b.box({x, .56f + float(l) * .014f, .028f}, {.07f, .009f, .008f}, l >= lit ? rgb(0x15171a) : l > 9 ? rgb(0xff4433) : l > 7 ? rgb(0xffc83a) : rgb(0x2ee07a), .2f, .001f);
        for (int k = 0; k < 4; ++k) {
            const float y = .44f - float(k) * .125f;
            b.button(x, y, .022f, .038f, .05f, k == 3 ? rgb(0x1a1c20) : rgb(colors[c]), .6f);
            const float a = float((c * 7 + k * 5) % 9) * .5f - 2;
            b.box({x + std::sin(a) * .022f, y + std::cos(a) * .022f, .073f}, {.008f, .008f, .004f}, kIvory, .1f, .001f);
        }
        b.box({x - .035f, -.07f, .03f}, {.05f, .035f, .02f}, c == 2 ? rgb(0xffd14d) : rgb(0x555c69), .4f, .005f);
        b.box({x + .035f, -.07f, .03f}, {.05f, .035f, .02f}, c == 4 ? rgb(0xff4433) : rgb(0x555c69), .4f, .005f);
        b.box({x, -.42f, .025f}, {.014f, .56f, .008f}, rgb(0x050506), .2f, .001f);
        for (int l = 0; l < 9; ++l) b.box({x + .05f, -.66f + float(l) * .06f, .025f}, {.022f, .004f, .002f}, rgb(0xaab0bb), .1f, .0005f);
        const float y = -.4f + level[c];
        b.box({x, y, .06f}, {.085f, .1f, .05f}, c == 5 ? rgb(0xd4342a) : rgb(0xe9ebee), .7f, .012f);
        b.box({x, y, .087f}, {.08f, .008f, .004f}, kBlack, .2f, .001f);
    }
    return b.out;
}

// A record half out of its sleeve.
Mesh record() {
    Builder b;
    b.box({-.2f, 0, .03f}, {1.24f, 1.24f, .035f}, rgb(0x7a45c8), .5f, .008f);
    // The picture of the sleeve: a sun over lines.
    b.box({-.2f, 0, .0495f}, {1.18f, 1.18f, .004f}, rgb(0x241a3d), .35f, .001f);
    for (int i = 0; i < 7; ++i) b.box({-.2f, -.12f - float(i * i) * .009f - float(i) * .012f, .053f}, {1.12f, .008f + float(i) * .0022f, .003f}, rgb(i % 2 ? 0xb06bff : 0xff5fa2), .3f, .0005f);
    for (int i = 0; i < 16; ++i) {
        const float y = -.06f + float(i) * .0325f, half = std::sqrt(std::max(0.f, .27f * .27f - (y - .17f) * (y - .17f)));
        if (half > .02f) b.box({-.2f, y, .053f}, {2 * half, .0225f, .003f}, rgb(i < 5 ? 0xff5fa2 : i < 10 ? 0xff8a5c : 0xffd14d), .3f, .0005f);
    }
    // The disc behind it, its grooves and its label.
    const float cx = .4f, r = .58f, z = -.005f;
    const auto disc = [&](float radius, float front, const V& c, float gloss) {
        std::vector<QPointF> o;
        for (int i = 0; i < 72; ++i) { const double a = 2 * kPi * i / 72; o.push_back({radius * std::cos(a), radius * std::sin(a)}); }
        for (QPointF& q : o) q += QPointF(cx, 0);
        b.plate(o, front - .012f, front, .002f, nullptr, c, gloss);
    };
    disc(r, z, rgb(0x101114), .35f);
    for (int i = 0; i < 9; ++i) disc(r - .03f - float(i) * .036f, z + .0012f * float(i + 1), rgb(i % 2 ? 0x17181c : 0x0c0d0f), .35f);
    disc(.19f, z + .014f, rgb(0xffd14d), .4f);
    disc(.13f, z + .016f, rgb(0xff8a5c), .4f);
    disc(.018f, z + .018f, rgb(0x0c0d0f), .2f);
    return b.out;
}

// A turntable seen from above: its plinth of wood, the record on the platter, the arm over it.
Mesh turntable() {
    Builder b;
    b.box({0, 0, -.06f}, {1.5f, 1.16f, .13f}, rgb(0x7a4526), .8f, .02f);
    b.box({0, 0, .008f}, {1.44f, 1.1f, .012f}, rgb(0x1b1d22), .7f, .004f);
    for (const float x : {-.62f, .62f}) for (const float y : {-.45f, .45f}) b.box({x, y, -.15f}, {.14f, .14f, .05f}, kBlack, .3f, .01f);
    const float cx = -.2f;
    const auto disc = [&](float radius, float z, float height, const V& c, float gloss) { b.button(cx, 0, z, radius, height, c, gloss, 80); };
    disc(.535f, .014f, .035f, kSteel, 1.7f);
    disc(.51f, .049f, .01f, rgb(0x101114), .5f);
    for (int i = 0; i < 9; ++i) disc(.49f - float(i) * .034f, .059f + .0014f * float(i), .0014f, rgb(i % 2 ? 0x1a1b20 : 0x0b0c0e), .55f);
    disc(.165f, .073f, .002f, rgb(0x3fd0d8), .4f);
    disc(.11f, .0752f, .0015f, rgb(0xf3efe4), .4f);
    b.button(cx, 0, .076f, .014f, .035f, kSteel, 1.7f);
    // The arm: its base, its counterweight, the tube bent towards the record, the head.
    const V pivot(.54f, .33f, .13f), knee(.44f, -.2f, .125f), head(.2f, -.36f, .1f);
    b.button(.54f, .33f, .014f, .105f, .05f, rgb(0x2a2d34), .8f, 40);
    b.button(.54f, .33f, .06f, .055f, .09f, kSteel, 1.7f, 32);
    b.rod(pivot, knee, .014f, kSteel, 1.8f, 16);
    b.rod(knee, head, .014f, kSteel, 1.8f, 16);
    const V back = pivot + (pivot - knee).normalized() * .15f;
    b.rod(pivot, back, .013f, kSteel, 1.8f, 16);
    b.rod(pivot + (pivot - knee).normalized() * .08f, back, .045f, rgb(0x2a2d34), .9f, 28);
    {
        const QMatrix4x4 before = b.at;
        b.at.translate(head);
        b.at.rotate(-56, 0, 0, 1);
        b.box({0, -.035f, -.008f}, {.06f, .11f, .022f}, rgb(0x15161a), .8f, .004f);
        b.box({0, -.05f, -.026f}, {.045f, .06f, .022f}, rgb(0xd8372b), .6f, .003f);
        b.at = before;
    }
    // Start, speeds, the lamp.
    b.button(-.62f, -.45f, .014f, .055f, .03f, kSteel, 1.6f, 32);
    for (const float x : {.36f, .47f}) b.box({x, -.47f, .02f}, {.085f, .045f, .016f}, rgb(0x3a3e47), .6f, .004f);
    b.button(.6f, -.47f, .014f, .012f, .012f, rgb(0xff5b4d), .5f, 16);
    return b.out;
}

} // namespace

Mesh instrument(Place p) {
    switch (p) {
    case Place::Guitar: return guitar();
    case Place::Bass: return bass();
    case Place::Voice: return voice();
    case Place::Keys: return keys();
    case Place::Arrange: return desk();
    case Place::Vinyl: return turntable();
    default: return record();
    }
}

QMatrix4x4 pose(Place p) {
    QMatrix4x4 m;
    switch (p) {
    case Place::Guitar: m.translate(.02f, .17f, 0); m.rotate(-14, 0, 0, 1); break;
    case Place::Bass: m.translate(-.02f, .17f, 0); m.rotate(13, 0, 0, 1); break;
    case Place::Voice: m.translate(-.03f, .27f, 0); m.rotate(-24, 0, 0, 1); m.rotate(14, 1, 0, 0); m.scale(.95f); break;
    case Place::Keys: m.translate(0, .2f, .26f); m.rotate(-38, 1, 0, 0); m.rotate(20, 0, 0, 1); m.scale(.94f); break;
    case Place::Album: m.translate(-.02f, .25f, .2f); m.rotate(-12, 1, 0, 0); m.rotate(-16, 0, 1, 0); m.rotate(5, 0, 0, 1); m.scale(.88f); break;
    case Place::Vinyl: m.translate(0, .2f, .2f); m.rotate(-36, 1, 0, 0); m.rotate(-16, 0, 0, 1); m.scale(.9f); break;
    default: m.translate(0, .22f, .46f); m.rotate(-34, 1, 0, 0); m.rotate(-14, 0, 0, 1); m.scale(.9f); break;
    }
    return m;
}

Mesh card(float w, float h, float depth) {
    Builder b;
    b.plate(rounded(w, h, .09, 10), -depth, 0, .02f, nullptr, rgb(0x343a46), .9f);
    return b.out;
}

Mesh cardFace(float w, float h, float z) {
    const auto p = rounded(w - .03, h - .03, .08, 10);
    Mesh out;
    const auto v = [&](QPointF q) { return Vertex{float(q.x()), float(q.y()), z, 0, 0, 1, 1, 1, 1, .5f, float(q.x() / w + .5), float(.5 - q.y() / h)}; };
    for (size_t i = 1; i + 1 < p.size(); ++i) { out.push_back(v(p[0])); out.push_back(v(p[i])); out.push_back(v(p[i + 1])); }
    return out;
}

// Kept the same as kFragment in HomeView.cpp.
static float softbox(const V& r) {   // a studio: a large lamp above, a long one on the left, a dark floor
    const auto step = [](float a, float b, float x) { const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return t * t * (3 - 2 * t); };
    float e = .10f + .28f * step(-.3f, .9f, r.y());
    e += 1.9f * step(.55f, .72f, r.y()) * step(-.75f, -.45f, r.x()) * (1 - step(.45f, .75f, r.x())) * step(.0f, .2f, r.z());
    e += 1.1f * step(.62f, .74f, -r.x()) * (1 - step(.84f, .93f, -r.x())) * step(-.6f, -.3f, r.y());
    e += .5f * step(.7f, .85f, r.x()) * step(-.4f, .1f, r.y());
    return e;
}
V shade(const V& base, float gloss, const V& normal, const V& eye) {
    V n = normal;
    if (V::dotProduct(n, eye) < 0) n = -n;
    const V c(std::pow(base.x(), 2.2f), std::pow(base.y(), 2.2f), std::pow(base.z(), 2.2f));
    const V r = 2 * V::dotProduct(n, eye) * n - eye;
    const float metal = std::clamp(gloss - 1, 0.0f, 1.0f), varnish = gloss > 1 ? 1 : gloss;
    const float key = std::max(0.0f, V::dotProduct(n, V(-.38f, .62f, .68f))), fill = std::max(0.0f, V::dotProduct(n, V(.75f, .05f, .5f)));
    const float fresnel = .05f + .95f * std::pow(1 - std::max(0.0f, V::dotProduct(n, eye)), 5.0f);
    const float env = softbox(r);
    V out = c * ((.22f + .1f * n.y() + 1.15f * key + .3f * fill) * (1 - .85f * metal));
    out += V(1, 1, 1) * (env * fresnel * varnish * (1 - metal)) + V(1, 1, 1) * (varnish * (1 - metal) * .35f * std::pow(std::max(0.0f, V::dotProduct(r, V(-.38f, .62f, .68f))), 40.0f));
    out += c * (env * metal * 1.15f);
    const auto tone = [](float x) { x *= 1.12f; return std::pow(std::clamp(x * (2.51f * x + .03f) / (x * (2.43f * x + .59f) + .14f), 0.0f, 1.0f), 1 / 2.2f); };
    return {tone(out.x()), tone(out.y()), tone(out.z())};
}

QImage picture(Place place, QSize size, double turn) {
    const int scale = 2, W = size.width() * scale, H = size.height() * scale;   // drawn twice as large, then reduced: smooth edges
    QImage image(W, H, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    std::vector<float> depth(size_t(W) * size_t(H), -1e9f);
    QMatrix4x4 m;
    m.rotate(float(turn), 0, 1, 0);
    m *= pose(place);
    m.translate(0, 0, 0);
    const float zoom = std::min(float(W) / 1.56f, float(H) / 2.1f), eyeZ = 6.5f;
    const Mesh mesh = instrument(place);
    struct P { float x, y, z; V n; };
    for (size_t i = 0; i + 2 < mesh.size(); i += 3) {
        P p[3];
        V at;
        for (size_t k = 0; k < 3; ++k) {
            const Vertex& v = mesh[i + k];
            V q = m.map(V(v.x, v.y, v.z));
            q.setY(q.y() - .17f);
            at += q / 3;
            const float w = eyeZ / (eyeZ - q.z());
            p[k] = {float(W) / 2 + q.x() * w * zoom, float(H) / 2 - q.y() * w * zoom, q.z(), m.mapVector(V(v.nx, v.ny, v.nz)).normalized()};
        }
        const float area = (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (p[1].y - p[0].y);
        if (std::fabs(area) < 1e-6f) continue;
        const V eye = (V(0, 0, eyeZ) - at).normalized();
        const int x0 = std::max(0, int(std::min({p[0].x, p[1].x, p[2].x}))), x1 = std::min(W - 1, int(std::max({p[0].x, p[1].x, p[2].x})) + 1);
        const int y0 = std::max(0, int(std::min({p[0].y, p[1].y, p[2].y}))), y1 = std::min(H - 1, int(std::max({p[0].y, p[1].y, p[2].y})) + 1);
        for (int y = y0; y <= y1; ++y) for (int x = x0; x <= x1; ++x) {
            const float fx = float(x) + .5f, fy = float(y) + .5f;
            const float b = ((fx - p[0].x) * (p[2].y - p[0].y) - (p[2].x - p[0].x) * (fy - p[0].y)) / area;
            const float c = ((p[1].x - p[0].x) * (fy - p[0].y) - (fx - p[0].x) * (p[1].y - p[0].y)) / area, a = 1 - b - c;
            if (a < 0 || b < 0 || c < 0) continue;
            const float z = a * p[0].z + b * p[1].z + c * p[2].z;
            float& d = depth[size_t(y) * size_t(W) + size_t(x)];
            if (z <= d) continue;
            d = z;
            const Vertex &u = mesh[i], &v = mesh[i + 1], &w = mesh[i + 2];
            const V color = shade({a * u.r + b * v.r + c * w.r, a * u.g + b * v.g + c * w.g, a * u.b + b * v.b + c * w.b}, u.gloss, (p[0].n * a + p[1].n * b + p[2].n * c).normalized(), eye);
            reinterpret_cast<QRgb*>(image.scanLine(y))[x] = qRgb(int(color.x() * 255), int(color.y() * 255), int(color.z() * 255));
        }
    }
    return image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
}

} // namespace models
