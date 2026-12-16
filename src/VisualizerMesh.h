#pragma once

#include <QPointF>
#include <QSGGeometry>
#include <QVector>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

// Triangles with a colour per corner, for the visualizer: the shapes the painter version draws
// (rounded bars, circles, the area under a curve, a thick line) built as geometry so the GPU
// draws them. Every shape has a one pixel soft edge (fully coloured inside, clear outside), which
// stands in for the painter's anti-aliasing. Colours are plain (not premultiplied) 0..1 here.
struct Rgba {
    float r = 0, g = 0, b = 0, a = 0;
};

inline Rgba lerp(const Rgba &x, const Rgba &y, float t)
{
    return {x.r + (y.r - x.r) * t, x.g + (y.g - x.g) * t, x.b + (y.b - x.b) * t, x.a + (y.a - x.a) * t};
}

// A colour that runs from c0 at y0 to c1 at y1 and stays at the ends beyond them.
struct VGrad {
    float y0 = 0, y1 = 1;
    Rgba c0, c1;
    Rgba at(float y) const
    {
        const float d = y1 - y0;
        return lerp(c0, c1, d == 0 ? 0.f : std::clamp((y - y0) / d, 0.f, 1.f));
    }
};

// Five colours spread evenly from x0 to x1.
struct HGrad {
    float x0 = 0, x1 = 1;
    std::array<Rgba, 5> c;
    Rgba at(float x) const
    {
        const float d = x1 - x0;
        const float t = d == 0 ? 0.f : std::clamp((x - x0) / d, 0.f, 1.f) * 4.f;
        const int k = std::min(3, int(t));
        return lerp(c[k], c[k + 1], t - k);
    }
};

class VisualizerMesh
{
public:
    static constexpr int kMaxVertices = 65000;

    void clear()
    {
        v.clear();
        idx.clear();
    }

    void roundedRect(float x, float y, float w, float h, float rx, float ry, bool roundTop, bool roundBottom, const VGrad &g)
    {
        if (w <= 0 || h <= 0 || v.size() + 80 > kMaxVertices)
            return;
        rx = std::min(rx, w / 2);
        ry = std::min(ry, h / 2);
        const int steps = std::clamp(int(std::ceil(std::max(rx, ry) / 2.0f)), 2, 6);
        struct P {
            float x, y, nx, ny;
        };
        P ring[4 * 8];
        int n = 0;
        const auto &arc = arcTable(steps);
        auto corner = [&](float cx, float cy, int quadrant, bool round, float px, float py, float sx, float sy) {
            if (!round || rx <= 0 || ry <= 0) {
                ring[n++] = {px, py, sx, sy}; // a square corner: the soft edge grows along both axes
                return;
            }
            for (int s = 0; s <= steps; ++s) {
                // the quarter turn `quadrant` of the circle: (cos, sin) of 90 * quadrant + the step's angle
                const float c0 = arc[s].first, s0 = arc[s].second;
                const float c = quadrant == 0 ? c0 : quadrant == 1 ? -s0 : quadrant == 2 ? -c0 : s0;
                const float sn = quadrant == 0 ? s0 : quadrant == 1 ? c0 : quadrant == 2 ? -s0 : -c0;
                float nx = c / rx, ny = sn / ry;
                const float len = std::sqrt(nx * nx + ny * ny);
                ring[n++] = {cx + rx * c, cy + ry * sn, nx / len, ny / len};
            }
        };
        corner(x + rx, y + ry, 2, roundTop, x, y, -1, -1);
        corner(x + w - rx, y + ry, 3, roundTop, x + w, y, 1, -1);
        corner(x + w - rx, y + h - ry, 0, roundBottom, x + w, y + h, 1, 1);
        corner(x + rx, y + h - ry, 1, roundBottom, x, y + h, -1, 1);

        const quint16 centre = add(x + w / 2, y + h / 2, g.at(y + h / 2), 1);
        const quint16 inner0 = quint16(v.size());
        for (int i = 0; i < n; ++i) {
            const float ix = ring[i].x - 0.5f * ring[i].nx, iy = ring[i].y - 0.5f * ring[i].ny;
            add(ix, iy, g.at(iy), 1);
        }
        const quint16 outer0 = quint16(v.size());
        for (int i = 0; i < n; ++i) {
            const float ox = ring[i].x + 0.5f * ring[i].nx, oy = ring[i].y + 0.5f * ring[i].ny;
            add(ox, oy, g.at(oy), 0);
        }
        for (int i = 0; i < n; ++i) {
            const int j = (i + 1) % n;
            tri(centre, inner0 + i, inner0 + j);
            tri(inner0 + i, outer0 + i, outer0 + j);
            tri(inner0 + i, outer0 + j, inner0 + j);
        }
    }

    // Everything between the line through `pts` (left to right) and the horizontal line at `base`.
    void fillUnder(const QVector<QPointF> &pts, float base, const HGrad &g)
    {
        const int n = int(pts.size());
        if (n < 2 || v.size() + 3 * n + 8 > kMaxVertices)
            return;
        const quint16 first = quint16(v.size());
        for (int k = 0; k < n; ++k) {
            const QPointF nrm = normalAt(pts, k);
            const float x = float(pts[k].x()), y = float(pts[k].y());
            const Rgba c = g.at(x);
            add(x - 0.5f * float(nrm.x()), y - 0.5f * float(nrm.y()), c, 1); // inner  (3k)
            add(x + 0.5f * float(nrm.x()), y + 0.5f * float(nrm.y()), c, 0); // outer  (3k+1)
            add(x, base, c, 1);                                              // base   (3k+2)
        }
        for (int k = 0; k + 1 < n; ++k) {
            const quint16 a = first + 3 * k, b = first + 3 * (k + 1);
            tri(a, a + 2, b);
            tri(b, a + 2, b + 2);
            tri(a + 1, a, b + 1);
            tri(b + 1, a, b);
        }
    }

    // A line `width` wide along `pts`.
    void stroke(const QVector<QPointF> &pts, float width, const HGrad &g)
    {
        const int n = int(pts.size());
        if (n < 2 || v.size() + 4 * n + 8 > kMaxVertices)
            return;
        const float hw = width / 2;
        const quint16 first = quint16(v.size());
        for (int k = 0; k < n; ++k) {
            const QPointF nrm = normalAt(pts, k);
            const float x = float(pts[k].x()), y = float(pts[k].y());
            const float nx = float(nrm.x()), ny = float(nrm.y());
            const Rgba c = g.at(x);
            add(x + nx * (hw + 0.5f), y + ny * (hw + 0.5f), c, 0);
            add(x + nx * (hw - 0.5f), y + ny * (hw - 0.5f), c, 1);
            add(x - nx * (hw - 0.5f), y - ny * (hw - 0.5f), c, 1);
            add(x - nx * (hw + 0.5f), y - ny * (hw + 0.5f), c, 0);
        }
        for (int k = 0; k + 1 < n; ++k) {
            const quint16 a = first + 4 * k, b = first + 4 * (k + 1);
            for (int s = 0; s < 3; ++s) {
                tri(a + s, a + s + 1, b + s);
                tri(b + s, a + s + 1, b + s + 1);
            }
        }
    }

    QVector<QSGGeometry::ColoredPoint2D> v;
    QVector<quint16> idx;

private:
    // (cos, sin) of 0..90 degrees in `steps` equal steps, worked out once
    static const std::vector<std::pair<float, float>> &arcTable(int steps)
    {
        static const auto tables = [] {
            std::array<std::vector<std::pair<float, float>>, 8> t;
            for (int k = 1; k < 8; ++k)
                for (int s = 0; s <= k; ++s) {
                    const float a = float(M_PI) / 2 * s / k;
                    t[k].emplace_back(std::cos(a), std::sin(a));
                }
            return t;
        }();
        return tables[steps];
    }
    quint16 add(float x, float y, const Rgba &c, float edge)
    {
        const float a = c.a * edge;
        QSGGeometry::ColoredPoint2D p;
        p.x = x;
        p.y = y;
        p.r = uchar(std::lround(std::clamp(c.r * a, 0.f, 1.f) * 255.f)); // premultiplied
        p.g = uchar(std::lround(std::clamp(c.g * a, 0.f, 1.f) * 255.f));
        p.b = uchar(std::lround(std::clamp(c.b * a, 0.f, 1.f) * 255.f));
        p.a = uchar(std::lround(std::clamp(a, 0.f, 1.f) * 255.f));
        v.append(p);
        return quint16(v.size() - 1);
    }
    void tri(int a, int b, int c)
    {
        idx.append(quint16(a));
        idx.append(quint16(b));
        idx.append(quint16(c));
    }
    // The unit normal pointing up, away from the area under a left-to-right line.
    static QPointF normalAt(const QVector<QPointF> &p, int k)
    {
        const QPointF a = p[std::max(0, k - 1)], b = p[std::min(int(p.size()) - 1, k + 1)];
        QPointF t = b - a;
        const double len = std::hypot(t.x(), t.y());
        if (len < 1e-6)
            return {0, -1};
        t /= len;
        return {t.y(), -t.x()};
    }
};
