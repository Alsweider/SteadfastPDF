/* SteadfastPDF | Abendwind. License: GPLv3 */
// Small, self-contained scan converter. ARGB words, top-down, opaque.
#ifdef __wasm__
extern "C" {
double sin(double);
double cos(double);
double pow(double, double);
double atan2(double, double);
double fmod(double, double);
}
#else
#include <math.h>
#endif

namespace Burg {

using C = unsigned;
static_assert(sizeof(C) == 4, "32-bit pixels required");
constexpr int sides[] = {-1, 1}, pair01[] = {0, 1}, reverse01[] = {1, 0}, ends[] = {190, 1048};
template <class T>
inline T lo(T a, T b) {
    return a < b ? a : b;
}
template <class T>
inline T hi(T a, T b) {
    return a > b ? a : b;
}
template <class T>
inline T bound(T a, T b, T c) {
    return hi(b, lo(a, c));
}
template <class T>
inline T mag(T x) {
    return x < 0 ? -x : x;
}
inline double sat(double v) {
    return bound(v, 0., 1.);
}
inline double smooth(double v) {
    v = sat(v);
    return v * v * (3 - 2 * v);
}
inline C mix(C a, C b, double u) {
    C k = C(sat(u) * 256 + .5), j = 256 - k;
    return ((((a & 0xff00ff) * j + (b & 0xff00ff) * k) & 0xff00ff00u) |
            (((a & 0xff00) * j + (b & 0xff00) * k) & 0xff0000u)) >>
           8;
}
// Channel exchange commutes with the integer RGB blend. Store the target
// format directly so the browser needs no full-frame conversion pass.
inline C packed(C c) {
#ifdef BURG_RGBA
    return (c & 0xff00ff00u) | ((c & 255) << 16) | ((c >> 16) & 255);
#else
    return c;
#endif
}
struct Damage {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    void add(int l, int t, int r, int b) {
        if (l >= r || t >= b) return;
        if (x0 == x1) {
            *this = {l, t, r, b};
            return;
        }
        x0 = lo(x0, l);
        y0 = lo(y0, t);
        x1 = hi(x1, r);
        y1 = hi(y1, b);
    }
};
struct P {
    float x, y;
    P() = default;
    template <class A, class B>
    P(A a, B b) : x(float(a)), y(float(b)) {}
};
template <int N>
struct Points {
    P p[N];
    int n = 0;
    void clear() { n = 0; }
    void push_back(P u) {
        if (n < N) p[n++] = u;
    }
    void emplace_back(double x, double y) { push_back({x, y}); }
};
struct GraphicsPath : Points<192> {
    int start = 0;
    bool skip[192] = {};
    void StartFigure() { start = n; }
    void CloseFigure() {
        if (n > start) {
            skip[start] = true;
            push_back(p[start]);
            start = n;
        }
    }
    void AddLine(double x, double y, double a, double b) {
        if (n == start) emplace_back(x, y);
        emplace_back(a, b);
    }
    void AddBezier(double x, double y, double a, double b, double c, double d, double e, double f) {
        if (n == start) emplace_back(x, y);
        for (int i = 1; i <= 16; i++) {
            double t = i / 16., r = 1 - t;
            emplace_back(x * r * r * r + 3 * a * r * r * t + 3 * c * r * t * t + e * t * t * t,
                         y * r * r * r + 3 * b * r * r * t + 3 * d * r * t * t + f * t * t * t);
        }
    }
};
struct RectF {
    double x, y, w, h;
    RectF(double X, double Y, double W, double H) : x(X), y(Y), w(W), h(H) {}
};
struct Graphics {
    C* px;
    Damage* dirty = nullptr;
    int w, h;
    struct State {
        double sx = 1, sy = 1, tx = 0, ty = 0;
        int left = 0, top = 0, right = 0, bottom = 0;
        bool arch = false;
    } s;
    static constexpr int limit = 2880;
    float gapL[limit * 4 / 9], gapR[limit * 4 / 9];
    Graphics(int width, int height, C* p) : px(p), w(width), h(height) {
        s.right = w;
        s.bottom = h;
    }
    State Save() const { return s; }
    void Restore(State a) { s = a; }
    void ScaleTransform(double x, double y) {
        s.sx *= x;
        s.sy *= y;
    }
    void TranslateTransform(double x, double y) {
        s.tx += x * s.sx;
        s.ty += y * s.sy;
    }
    P map(P u) const { return {s.tx + s.sx * u.x, s.ty + s.sy * u.y}; }
    void SetClip(RectF r) {
        P a = map({r.x, r.y}), b = map({r.x + r.w, r.y + r.h});
        s.left = hi(s.left, int(a.x + .5));
        s.right = lo(s.right, int(b.x + .5));
        s.top = hi(s.top, int(a.y + .5));
        s.bottom = lo(s.bottom, int(b.y + .5));
    }
    // A horizontal cut across the spandrel has at most one open interval.
    void SetArch(const Points<80>& path) {
        s.arch = true;
        for (int y = 0; y < h; y++) gapL[y] = gapR[y] = 0;
        for (int i = 2; i < path.n - 1; i++) {
            P a = map(path.p[i - 1]), b = map(path.p[i]);
            bool left = a.y > b.y;
            if (left) {
                P tmp = a;
                a = b;
                b = tmp;
            }
            for (int y = hi(0, int(a.y + .5)); y < lo(h, int(b.y + .5)); y++) {
                float x = a.x + (b.x - a.x) * (y + .5f - a.y) / (b.y - a.y);
                (left ? gapL : gapR)[y] = x;
            }
        }
    }
    static void put(C& d, C c, double a) {
        if (a >= .998)
            d = 0xff000000 | c;
        else if (a > 0)
            d = 0xff000000 | mix(d, c, a);
    }
    void span(int y, double x, double r, C c, double alpha) {
        x = hi(x, double(s.left));
        r = lo(r, double(s.right));
        if (r <= x) return;
        if (s.arch && gapL[y] < gapR[y] && r > gapL[y] && x < gapR[y]) {
            if (x < gapL[y]) span(y, x, gapL[y], c, alpha);
            x = gapR[y];
            if (r <= x) return;
        }
        C* row = px + y * w;
        int i = int(x), j = int(r);
        if (i == j) {
            put(row[i], c, (r - x) * alpha);
            return;
        }
        put(row[i], c, (i + 1 - x) * alpha);
        if (alpha >= .998) {
            for (++i; i < j; ++i) row[i] = 0xff000000 | c;
        } else
            for (++i; i < j; ++i) put(row[i], c, alpha);
        if (r > j) put(row[j], c, (r - j) * alpha);
    }
    void box(double x, double y, double dx, double dy, C c, C end, int alpha, int fade, bool horizontal = false) {
        P l = map({x, y}), r = map({x + dx, y + dy});
        double lft = lo(l.x, r.x), rgt = hi(l.x, r.x);
        c = packed(c);
        end = packed(end);
        if (dirty) dirty->add(int(lft), int(l.y), int(rgt) + 1, int(r.y) + 1);
        if (rgt <= lft || r.y <= l.y) return;
        for (int j = hi(s.top, int(l.y)); j < lo(s.bottom, int(r.y) + 1); j++) {
            double coverage = lo(double(r.y), j + 1.) - hi(double(l.y), double(j));
            if (coverage <= 0) continue;
            if (horizontal && c != end) {
                for (int i = hi(s.left, int(lft)); i < lo(s.right, int(rgt) + 1); i++)
                    span(j, hi(lft, double(i)), lo(rgt, i + 1.), mix(c, end, (i + .5 - l.x) / (r.x - l.x)),
                         coverage * alpha / 255);
            } else {
                double f = sat((j + .5 - l.y) / (r.y - l.y));
                span(j, lft, rgt, c == end ? c : mix(c, end, f), coverage * (alpha + (fade - alpha) * f) / 255);
            }
        }
    }
    void polygon(const P* data, int n, C c, int alpha = 255, const bool* skip = nullptr) {
        if (n < 3 || n > 384 || alpha <= 0) return;
        if (n <= 20)
            scan<20>(data, n, c, alpha, skip);
        else
            scan<384>(data, n, c, alpha, skip);
    }
    template <int capacity>
    void scan(const P* data, int n, C c, int alpha, const bool* skip) {
        c = packed(c);
        P p[capacity];
        float xs[capacity], coverage[limit + 1];
        float ymin = float(h), ymax = 0;
        for (int i = 0; i < n; ++i) {
            p[i] = map(data[i]);
            ymin = lo(ymin, p[i].y);
            ymax = hi(ymax, p[i].y);
        }
        constexpr int samples = 4;
        const int top = hi(s.top, int(ymin)), bottom = lo(s.bottom, int(ymax) + 1);
        if (top >= bottom) return;
        // For tall outlines bucket edges by first row. Keep the original
        // intersection formula and four sample positions for identical rounding.
        const bool swept = capacity > 20 && n >= 24 && bottom - top >= 6;
        int heads[capacity > 20 ? limit * 4 / 9 : 1], next[capacity], active[capacity], used = 0;
        if (swept) {
            for (int y = top; y < bottom; y++) heads[y] = -1;
            for (int i = 0, j = n - 1; i < n; j = i++) {
                if (skip && skip[i]) continue;
                int y = hi(top, int(lo(p[i].y, p[j].y)));
                if (y >= bottom || hi(p[i].y, p[j].y) <= top) continue;
                next[i] = heads[y];
                heads[y] = i;
            }
        }
        int minX = w, maxX = -1;
        for (int y = top; y < bottom; y++) {
            if (swept) {
                for (int i = heads[y]; i != -1; i = next[i]) active[used++] = i;
                for (int k = 0; k < used;) {
                    int i = active[k], j = i ? i - 1 : n - 1;
                    if (hi(p[i].y, p[j].y) <= y)
                        active[k] = active[--used];
                    else
                        ++k;
                }
            }
            int first = w, last = -1;
            for (int k = 0; k < samples; k++) {
                float z = y + (k + .5f) / samples;
                int count = 0;
                for (int edge = 0; edge < (swept ? used : n); edge++) {
                    const int i = swept ? active[edge] : edge;
                    if (!swept && skip && skip[i]) continue;
                    P a = p[i], b = p[i ? i - 1 : n - 1];
                    if ((a.y > z) == (b.y > z)) continue;
                    float x = a.x + (b.x - a.x) * (z - a.y) / (b.y - a.y);
                    int pos = count++;
                    while (pos && xs[pos - 1] > x) {
                        xs[pos] = xs[pos - 1];
                        --pos;
                    }
                    xs[pos] = x;
                }
                for (int q = 1; q < count; q += 2) {
                    float l = hi(xs[q - 1], float(s.left)), r = lo(xs[q], float(s.right));
                    if (r <= l) continue;
                    int a = int(l), b = int(r);
                    if (last < first) {
                        first = a;
                        last = a - 1;
                    }
                    while (first > a) coverage[--first] = 0;
                    while (last < b) coverage[++last] = 0;
                    if (a == b)
                        coverage[a] += r - l;
                    else {
                        coverage[a] += a + 1 - l;
                        coverage[b] += r - b;
                        for (int i = a + 1; i < b; ++i) coverage[i] += 1;
                    }
                }
            }
            last = lo(last, w - 1);
            minX = lo(minX, first);
            maxX = hi(maxX, last);
            for (int i = first; i <= last; i++) {
                if (s.arch && i + .5 > gapL[y] && i + .5 < gapR[y]) continue;
                put(px[y * w + i], c, coverage[i] * (alpha / (255. * samples)));
            }
        }
        if (dirty) dirty->add(minX, top, maxX + 1, bottom);
    }
};
} // namespace Burg
