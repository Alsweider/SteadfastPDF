/* SteadfastPDF | Abendwind. License: GPLv3 */
// SteadfastPDF | Abendwind. C++17, portable.
#include "BridgeRaster.h"
#include "BridgePassage.h"
#ifndef __wasm__
#include <string.h>
#endif
namespace Burg {
struct Art {
    Graphics& g;
    C seed = 9471;
    bool rich;
    double t, sec;
    Passage trip;
    double rnd() {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 8) / 16777216.;
    }
    Art(Graphics& gg, bool r, double time, int w) : g(gg), rich(r), t(time), sec(time * (r ? 5. : 3.)) {
        g.ScaleTransform(w / 1440., w / 1440.);
    }
    void rect(double x, double y, double w, double h, C c, int a = 255) { g.box(x, y, w, h, c, c, a, a); }
    void grad(double x, double y, double w, double h, C u, C v, bool across = false, int a = 255, int b = 255) {
        g.box(x, y, w, h, u, v, a, b, across);
    }
    void dot(double x, double y, double rx, double ry, C c, int a = 255) {
        P pts[100];
        int n = rx > 20 ? 100 : 20;
        for (int i = 0; i < n; ++i) {
            double angle = i * 6.28318530718 / n;
            pts[i] = {x + rx * cos(angle), y + ry * sin(angle)};
        }
        g.polygon(pts, n, c, a);
    }
    void line(P u, P v, C c, double w = 1, int a = 255) {
        double x = v.x - u.x, y = v.y - u.y;
        if (!y) {
            rect(lo(u.x, v.x), u.y - w / 2, mag(x), w, c, a);
            return;
        }
        if (!x) {
            rect(u.x - w / 2, lo(u.y, v.y), w, mag(y), c, a);
            return;
        }
        double d = w * .5 / pow(x * x + y * y, .5), dx = y * d, dy = -x * d;
        poly({{u.x + dx, u.y + dy}, {v.x + dx, v.y + dy}, {v.x - dx, v.y - dy}, {u.x - dx, u.y - dy}}, c, a);
    }
    template <int N>
    void poly(const P (&pts)[N], C c, int a = 255) {
        g.polygon(pts, N, c, a);
    }
    void fill(GraphicsPath& path, C c, int a = 255) { g.polygon(path.p, path.n, c, a, path.skip); }
    void halo(double x, double y, double radius, C c, double brightness) {
        P o = g.map({x, y});
        double r = mag(radius * g.s.sx);
        c = packed(c);
        if (g.dirty) g.dirty->add(int(o.x - r), int(o.y - r), int(o.x + r + 1), int(o.y + r + 1));
        for (int j = hi(0, int(o.y - r)); j < lo(g.h, int(o.y + r + 1)); j++) {
            for (int i = hi(0, int(o.x - r)); i < lo(g.w, int(o.x + r + 1)); i++) {
                double dx = i - o.x, dy = j - o.y, u = 1 - (dx * dx + dy * dy) / (r * r);
                if (u > 0) g.put(g.px[j * g.w + i], c, u * u * brightness / 25.5);
            }
        }
    }
    void fir(double x, double y, double h, C c, bool detail = false, bool wind = false) {
        // Shared slow gusts, delayed across the stand. The roots stay fixed.
        double gust = rich ? -.028 + .022 * sin(rate(1.09) * sec - .004 * x) + .007 * sin(rate(1.84) * sec + .016 * x)
                           : -.028 + .021 * sin(2.42 * sec - .0017 * x) + .011 * sin(4.05 * sec + .013 * x);
        auto bend = [&](double z) { return wind ? gust * (y - z) * (y - z) / h : 0.; };
        if (wind) {
            for (int i = 0; i < 6; i++) {
                double a = y - i * .15 * h, b = a - .15 * h;
                line({x + bend(a), a}, {x + bend(b), b}, c, h * (.028 - i * .003));
            }
        } else
            rect(x - h * .014, y - h * .9, h * .028, h, c);
        double w = h * (.12 + rnd() * .086);
        int n = detail ? 22 : 8;
        Points<120> pts;
        for (int side : sides) {
            pts.clear();
            pts.emplace_back(x, y - h);
            for (int i = 1; i <= n; i++) {
                double v = double(i) / n, b = y - h + .84 * h * v, d = side * w * pow(v, .7) * (.68 + rnd() * .57);
                pts.emplace_back(x + d * .48, b - h * .07);
                pts.emplace_back(x + d, b);
                if (detail) {
                    pts.emplace_back(x + d * .82, b - h * .009);
                    pts.emplace_back(x + d * .9, b + h * .018);
                }
                pts.emplace_back(x + d * .32, b - h * .02);
            }
            pts.emplace_back(x, y - h * .12);
            if (wind)
                for (int j = 0; j < pts.n; j++) pts.p[j].x += float(bend(pts.p[j].y));
            g.polygon(pts.p, pts.n, c);
        }
    }
    void sky() {
        grad(-2, -2, 1445, 168, 0x334d68, 0xd18d74);
        grad(-2, 164, 1445, 145, 0xd18d74, 0xffdb94);
        grad(-2, 306, 1445, 270, 0xffdb94, 0x668891);
        halo(480, 202, 430, 0xffbd62, 17);
        if (rich) {
            for (int i = 0; i < 85; i++) {
                double x = rnd() * 1440, y = rnd() * 112, r = rnd() * 1.25;
                dot(x, y, r, r, 0xffe6af, int(185 * (1 - y / 125)));
                if (i % 13 == 0) {
                    line({x - 3, y}, {x + 3, y}, 0xffedc4, .85, 165);
                    line({x, y - 4}, {x, y + 4}, 0xffedc4, .85, 165);
                }
            }
        }
        // Long, torn bands of evening cloud.
        for (int i = 0; i < (rich ? 33 : 15); i++) {
            double x = rnd() * 1600 - 180, y = 45 + rnd() * 174, w = 50 + rnd() * 330, h = 2 + rnd() * 15;
            C c = mix(0x865e69, 0xf6a66f, (y - 50) / 170);
            poly({{x, y},
                  {x + w * .21, y - h * .35},
                  {x + w * .32, y - h * .29},
                  {x + w * .48, y - h},
                  {x + w * .65, y - h * .54},
                  {x + w * .76, y - h * .58},
                  {x + w * .85, y - h * .23},
                  {x + w, y - 2},
                  {x + w * .5, y + 1}},
                 c, 92);
            line({x + w * .22, y + 1}, {x + w * .85, y}, 0xffd096, 1.3, 146);
        }
        halo(480, 204, 120, 0xffd472, 21);
        dot(480, 204, 55, 55, 0xffefb7);
        for (int i = 0; i < 9; i++) {
            double x = 340 + rnd() * 180, y = 203 + rnd() * 55;
            double h = 1 + rnd() * 2;
            rect(x, y, rnd() * 130 + 38, h, 0xffcc79, 169);
        }
        // Ridges, scree and the first tree line.
        poly({{0, 180},
              {182, 167},
              {245, 192},
              {339, 227},
              {410, 236},
              {502, 264},
              {616, 217},
              {688, 208},
              {762, 162},
              {798, 177},
              {855, 127},
              {879, 143},
              {911, 136},
              {987, 193},
              {1072, 174},
              {1440, 109},
              {1440, 420},
              {0, 420}},
             0xaf7872);
        poly({{618, 240}, {762, 162}, {743, 197}, {727, 198}, {703, 226}}, 0xe49e77);
        poly({{742, 221}, {855, 127}, {835, 161}, {815, 175}, {806, 192}, {781, 207}}, 0xf5b57d);
        poly({{835, 163}, {911, 136}, {895, 147}, {880, 149}, {863, 161}}, 0xeaa678);
        poly({{0, 134},
              {111, 169},
              {191, 163},
              {237, 189},
              {272, 195},
              {342, 234},
              {391, 248},
              {551, 288},
              {717, 237},
              {823, 230},
              {945, 180},
              {1090, 212},
              {1440, 156},
              {1440, 433},
              {0, 433}},
             0x846375);
        poly({{191, 163}, {215, 195}, {234, 203}, {241, 227}, {282, 232}, {353, 252}, {269, 196}, {237, 189}},
             0xdb9171);
        grad(0, 193, 1440, 167, 0xffbd82, 0xffcc8c, false, 0, 243);
        for (int j = 0; j < 3; j++) {
            C c = j == 0 ? 0x805f6b : (j == 1 ? 0x53566a : 0x35485a);
            auto ridge = [j](double x) {
                return 301 + j * 61 - mag(x - 569) * .201 + 14 * sin(x * .016 + j * 3) + 8 * sin(x * .031 + j);
            };
            Points<384> p;
            for (int x = -4; x < 1450; x += 4) p.emplace_back(x, ridge(x) + rnd() * 4);
            p.emplace_back(1450, 555);
            p.emplace_back(-4, 555);
            g.polygon(p.p, p.n, c);
            for (int x = 0; x < 1440; x += (rich ? 6 : 11)) {
                double h = (3 + rnd() * 13) * (j + 1);
                if (j > 0 && rich)
                    fir(x, ridge(x) + 5, h, c);
                else
                    poly({{x - 6, ridge(x) + 5}, {x, ridge(x) - h}, {x + 6, ridge(x) + 5}}, c);
            }
            grad(0, 233 + j * 66, 1440, 118, 0xfcb680, 0xfbb981, false, 0, 189 - j * 18);
        }
        grad(0, 425, 1440, 64, 0xf8c486, 0xe29d6d, false, 0, 222);
        // Far bank and a hamlet seen through the vaults.
        for (int bank = 0; bank < 2; bank++) {
            C hue = bank ? 0x735661 : 0xb27566;
            double low = bank ? 480 : 467;
            for (int i = 0; i < 60; i++) {
                double x = i * 24, b = low - 10 * cos(.014 * x + bank) - 6 * sin(.023 * x);
                poly({{x - 10, b + 4}, {x + 15, b - 3}, {x + 36, b + 2}, {x + 36, 499}, {x - 10, 499}}, hue);
                if (rich)
                    for (int j = 0; j < 4; j++) fir(x + j * 6, b + 4, 6 + rnd() * 14, hue);
            }
        }
        if (rich) {
            for (int i = 0; i < 14; i++) {
                double x = 567 + i * 10, y = 469 + rnd() * 9;
                rect(x - 7, y, 14, 12, 0xb67b62);
                poly({{x - 10, y}, {x - 3, y - 8}, {x + 6, y - 8}, {x + 10, y}}, 0x574757);
                rect(x - 3, y + 1, 2, 4, 0xffcc79);
            }
            rect(630, 453, 11, 27, 0x9e6654);
            poly({{628, 454}, {635.5, 432}, {643, 454}}, 0x554455);
            line({635.5, 426}, {635.5, 434}, 0x563c44, 1.3);
            line({632.5, 429}, {638.5, 429}, 0x563c44, 1.25);
            rect(634, 457, 2.7, 6, 0xffce81);
        }
        grad(0, 457, 1440, 29, 0xffba70, 0xffba70, false, 0, 133);
        grad(0, 484, 1440, 158, 0xffce88, 0x365568);
        for (int i = 0; i < 430; i++) {
            double x = rnd() * 1440, y = 487 + rnd() * 85;
            int alpha = 38 + int(rnd() * 84);
            double dh = .6 + rnd() * 1.4;
            rect(x, y, 2 + rnd() * 46, dh, mag(x - 480) < 106 ? 0xffedaf : 0x624f5c, alpha);
        }
    }

    void ashlar(double x, double y, double w, double h, double step, C light, C shade) {
        grad(x, y, w, h, light, shade, true);
        for (int j = 0; j * step < h; j++) {
            double b = y + j * step, dh = lo(step, h - j * step);
            line({x, b}, {x + w, b}, 0x392937, .8, 81);
            for (double s = x + (j % 2 ? -step : 0); s < x + w; s += step * 2.15) {
                double l = hi(s, x), r = lo(x + w, s + step * 2.15);
                int alpha = int(rnd() * 30);
                rect(l, b, r - l, dh, rnd() < .48 ? 0xffdda1 : 0x523946, alpha);
                line({l, b}, {l, b + dh}, 0x432d3b, .8, 87);
            }
        }
    }
    void lancet(double x, double y, double w, double h, C c) {
        poly({{x - w * .5, y + h},
              {x - w * .5, y + .66 * w},
              {x - w * .35, y + .29 * w},
              {x, y},
              {x + .35 * w, y + .29 * w},
              {x + .5 * w, y + .66 * w},
              {x + .5 * w, y + h}},
             c);
    }
    void window(double x, double y, double w, double h, bool lit = false) {
        lancet(x + 1, y, w + 2, h + 2, 0xaa7153);
        lancet(x, y, w, h, 0x302a39);
        if (lit) lancet(x, y + 2, w * .56, h - 4, 0x4a3036);
        if (w >= 9) {
            rect(x - .85, y + 4, 1.7, h - 4, 0x67454a);
            rect(x - w * .5, y + h * .45, w, 1.4, 0x67454a);
        }
        rect(x - w * .69, y + h + 1, w * 1.38, 1.8, 0x573b40);
    }
    void crest(double x, double y, double w, int n, double h) {
        double pitch = w / (n - .42);
        for (int i = 0; i < n; i++) {
            double u = x + i * pitch, d = pitch * .58;
            rect(u, y - h, d, h + 1, mix(0xe3aa71, 0x936256, double(i) / n));
            rect(u + d * .71, y - h, d * .29, h + 1, 0x704c4c);
            rect(u - .35, y - h - 1, d + .7, 1.6, 0xffcd86);
        }
        rect(x, y, w, 1.5, 0xfcc27e);
        rect(x, y + 5, w, 2.4, 0x573945);
    }
    void cornice(double x, double y, double w) {
        rect(x - 2, y, w + 4, 5, 0x533847);
        rect(x - 3, y - 2, w + 6, 3, 0xe5a46a);
        for (double u = x + 2; u < x + w - 3; u += 10) {
            poly({{u, y + 3}, {u + 6, y + 3}, {u + 5, y + 9}, {u + 1, y + 9}}, 0x754c45);
            rect(u, y + 3, 2, 5, 0xf7b772);
        }
    }
    void cone(double x, double y, double radius, double height) {
        double apex = y - height;
        poly({{x - radius, y}, {x, apex}, {x + radius, y}}, 0x22283b);
        poly({{x - radius, y}, {x, apex}, {x + .18 * radius, y}}, 0x434259);
        poly({{x - radius, y}, {x, apex}, {x - radius * .6, y}}, 0x996062);
        for (int j = 1; j < height / 7; j++) {
            double b = apex + j * 7, r = radius * (b - apex) / height;
            line({x - r, b}, {x + r, b}, 0x171f32, .95, 161);
        }
        line({x - radius, y}, {x, apex}, 0xffbd71, 1.6);
        rect(x - radius, y, 2 * radius, 3, 0x171e30);
        line({x, apex - 10}, {x, apex + 1}, 0x302c38, 1.7);
        dot(x, apex - 6, 2.3, 2.3, 0xe2a450);
    }
    void turret(double x, double eave, double foot, double w, double h) {
        double a = x - w / 2;
        ashlar(a, eave, w, foot - eave, 7, 0xf7bf7e, 0x664451);
        rect(a + w * .74, eave, w * .26, foot - eave, 0x362b41, 112);
        rect(a, eave, 2.2, foot - eave, 0xffcf81);
        grad(a, eave, w, foot - eave, 0x322636, 0x302636, false, 0, 124);
        cornice(a, eave + 5, w);
        cone(x, eave, w * .635, h);
        for (double b = eave + 20; b + 18 < foot; b += 32) {
            window(x - w * .13, b, w * .13, 13, true);
            if (w > 32) window(x + w * .28, b + 1, 4, 12);
        }
    }
    void castle() {
        // High court, residential hall and keep.
        turret(1160, 111, 208, 39, 66);
        turret(1387, 117, 263, 45, 65);
        ashlar(1209, 68, 124, 159, 9, 0xf0b77a, 0x976053);
        ashlar(1332, 68, 34, 159, 9, 0x74505a, 0x493747);
        crest(1207, 66, 128, 10, 10);
        crest(1335, 66, 33, 4, 10);
        cornice(1208, 76, 157);
        for (int j = 0; j < 2; j++) {
            for (int i = 0; i < 5; i++) window(1226 + 22 * i, 94 + j * 39, 10, 21, (i + j) % 3 != 0);
            window(1344, 94 + j * 39, 5, 19);
        }
        rect(1209, 121, 154, 3, 0x603e44);
        rect(1209, 121, 154, 1, 0xf9bd79);
        turret(1210, 63, 179, 29, 44);
        turret(1333, 63, 191, 29, 44);
        ashlar(1016, 147, 178, 103, 8, 0xeeb476, 0x81545a);
        poly({{1002, 149}, {1046, 87}, {1152, 87}, {1197, 149}}, 0x262b40);
        poly({{1002, 149}, {1046, 87}, {1152, 87}, {1121, 149}}, 0x4e4656);
        poly({{1002, 149}, {1046, 87}, {1028, 149}}, 0xa8685d);
        for (int j = 1; j < 9; j++)
            line({1002 + j * 4.9, 149 - j * 6.8}, {1197 - j * 4.9, 149 - j * 6.8}, 0x262338, 1.1, 186);
        line({1045, 87}, {1153, 87}, 0xf7b873, 2);
        line({1002, 149}, {1046, 87}, 0xffcf87, 2);
        {
            double a = 1050;
            rect(a - 7, 124, 14, 16, 0xba7a59);
            poly({{a - 9, 125}, {a, 111}, {a + 9, 125}}, 0x22293a);
            window(a, 126, 5, 10, true);
        }
        cornice(1015, 150, 178);
        for (int i = 0; i < 7; i++) window(1034 + i * 21, 167, 10, 23, i % 2);
        turret(1008, 136, 253, 45, 77);
        // Full curtain wall. Flanking towers stand in front of it.
        ashlar(930, 219, 518, 72, 8, 0xc38963, 0x704955);
        crest(928, 218, 522, 35, 11);
        cornice(930, 228, 518);
        for (int i = 0; i < 18; i++) window(944 + i * 29, 245, 4, 13);
        turret(950, 193, 271, 48, 68);
        turret(1372, 176, 292, 69, 93);
        // The gateway is set back from the end of the roadway.
        ashlar(1101, 160, 134, 112, 9, 0xecac6f, 0x9e6756);
        crest(1100, 159, 136, 10, 11);
        cornice(1100, 169, 136);
        lancet(1168, 180, 90, 93, 0x563945);
        lancet(1168, 182, 85, 91, 0xf1ba7f);
        lancet(1168, 187, 76, 86, 0x68434a);
        lancet(1168, 190, 69, 83, 0x302737);
        lancet(1168, 193, 63, 78, 0x493240);
        for (int s : sides) {
            double x = 1168 + s * 69;
            turret(x, 149, 277, 49, 74);
            rect(x - 26, 270, 52, 7, 0x70464a);
            rect(x - 26, 269, 52, 2, 0xf5b373);
        }
    }

    void slope(int side) {
        // Contiguous rock face below each abutment, with fractured strata.
        auto saved = g.Save();
        g.TranslateTransform(side == 1 ? 214.f : 1056.f, 336);
        g.ScaleTransform((float)side, 1);
        poly({{-570, -48},
              {-150, -40},
              {-55, -15},
              {4, -8},
              {7, 36},
              {26, 59},
              {20, 94},
              {36, 119},
              {29, 141},
              {55, 194},
              {93, 215},
              {110, 238},
              {-570, 288}},
             0x243241);
        for (int i = 0; i < 42; i++) {
            double x = 20 - rnd() * 450, y = rnd() * 207 + 15, w = rnd() * 69 + 15, h = 25 + rnd() * 93;
            if (x + w > y * .21) continue;
            C c = mix(0x243040, 0x73545a, rnd() * (1 - y / 300));
            poly({{x, y}, {x + w * .74, y - 7}, {x + w, y + 15}, {x + w * .65, y + h}, {x - w * .27, y + h * .89}}, c);
            poly({{x, y}, {x + w * .25, y + 6}, {x - w * .27, y + h * .89}, {x - w * .44, y + h * .56}}, 0x1b2c39);
            line({x, y}, {x + w * .74, y - 7}, 0xc28060, 2, 95);
        }
        poly({{-52, 1}, {4, -5}, {8, 39}, {24, 59}, {18, 94}, {-11, 126}, {-8, 53}}, 0x745050);
        poly({{5, 34}, {24, 59}, {18, 94}, {-10, 126}, {3, 84}}, side == 1 ? 0x433849 : 0xb17459);
        poly({{-19, 109}, {16, 91}, {35, 120}, {23, 144}, {-25, 207}, {-38, 153}}, 0x443746);
        poly({{17, 94}, {35, 120}, {24, 144}, {0, 169}}, side == 1 ? 0x644652 : 0xc7805e);
        poly({{15, 156}, {29, 143}, {55, 194}, {90, 215}, {7, 216}}, 0x523e4a);
        poly({{29, 143}, {55, 194}, {31, 191}}, 0x926053);
        for (int i = 0; i < 45; i++) {
            double x = rnd() * 380 - 360, y = 210 + rnd() * 34;
            double w = rnd() * 90;
            poly({{x - w, y}, {x - w * .6, y - w * .5}, {x, y - w * .56}, {x + w * .5, y - w * .32}, {x + w, y}},
                 0x1e2d38);
        }
        g.Restore(saved);
    }
    void land() {
        slope(1);
        slope(-1);
        // Spur supporting the entire fortress.
        poly({{898, 251},
              {935, 241},
              {1442, 239},
              {1442, 369},
              {1052, 353},
              {1024, 322},
              {990, 313},
              {970, 296},
              {935, 295},
              {924, 282},
              {892, 274}},
             0x443544);
        poly({{893, 260}, {990, 254}, {1085, 288}, {1040, 321}, {964, 290}, {934, 290}}, 0x795453);
        poly({{869, 264}, {906, 248}, {975, 236}, {1013, 263}, {960, 276}, {901, 272}}, 0x615348);
        for (int i = 0; i < 14; i++) {
            double x = 883 + rnd() * 109;
            double h = 25 + rnd() * 34;
            fir(x, 267 + rnd() * 12, h, 0x3f4544);
        }
        castle();
        poly({{931, 279},
              {958, 265},
              {1065, 258},
              {1099, 279},
              {1135, 271},
              {1201, 271},
              {1255, 276},
              {1377, 253},
              {1441, 251},
              {1442, 391},
              {1344, 372},
              {1247, 357},
              {1136, 363},
              {1053, 351},
              {1039, 314},
              {1003, 297}},
             0x736144);
        poly({{977, 283}, {1033, 267}, {1110, 286}, {1208, 278}, {1306, 268}, {1220, 324}, {1092, 349}, {1021, 306}},
             0xbc8546);
        for (int i = 0; i < 20; i++) {
            double x = 1262 + rnd() * 206;
            double h = 53 + rnd() * 73;
            fir(x, 300 + rnd() * 26, h, 0x323d38);
        }
        // The road turns in plan behind the right abutment. No incline on the deck.
        GraphicsPath rd;
        rd.AddBezier(1036, 301, 1104, 301, 1128, 291, 1135, 271);
        rd.AddLine(1135, 271, 1201, 271);
        rd.AddBezier(1201, 271, 1198, 310, 1138, 334, 1036, 334);
        rd.CloseFigure();
        fill(rd, 0xf6be74);
        for (int j = 0; j < 5; j++) {
            double y = 274 + j * 5;
            line({1142 - j * j * 1.6, y}, {1188 - j * j * 1.25, y}, 0xba7549, .85);
        }
        for (int i = 0; i < 26; i++) {
            double x = 912 + rnd() * 153;
            fir(x, 273 + (x - 912) * .176, 13 + rnd() * 41, 0x26373a);
        }
        // Wooded left bank.
        poly({{-2, 222}, {43, 236}, {96, 223}, {167, 262}, {230, 275}, {270, 317}, {211, 352}, {-1, 368}}, 0x424443);
        for (int i = 0; i < 47; i++) {
            double x = rnd() * 207;
            fir(x, 278 + x * .13, 30 + rnd() * 78, 0x2d3e40);
        }
        poly({{-3, 272}, {96, 264}, {217, 298}, {234, 304}, {213, 353}, {158, 358}, {92, 377}, {-4, 382}}, 0x9b713f);
        poly({{-5, 306}, {79, 283}, {202, 294}, {222, 315}, {119, 338}, {-5, 369}}, 0xd8994c);
        GraphicsPath approach;
        approach.AddBezier(-5, 375, 49, 312, 115, 300, 234, 301);
        approach.AddLine(234, 301, 234, 334);
        approach.AddBezier(234, 334, 142, 334, 76, 351, 53, 393);
        approach.CloseFigure();
        fill(approach, 0xffcb81);
        for (int j = 0; j < 21; j++) {
            double x = 56 + rnd() * 158, b = 307 + 22 * pow((214 - x) / 150, 2) + rnd() * 18;
            line({x, b}, {x + 3 + rnd() * 16, b - 1}, 0xb7774d, 1.5, 124);
        }
        poly({{-1, 403}, {85, 351}, {165, 337}, {211, 334}, {215, 352}, {168, 369}, {78, 374}, {-2, 423}}, 0x77593c);
        poly({{0, 232}, {59, 233}, {134, 267}, {196, 293}, {164, 300}, {112, 304}, {70, 316}, {16, 346}, {-2, 348}},
             0x303934);
        for (int i = 0; i < 14; i++) {
            double x = rnd() * 121;
            fir(x, 314 - x * .25, 85 + rnd() * 142, 0x1d3036, true);
        }

        // Bushes and grass along the two verges.
        for (int j = 0; j < 4; j++) {
            for (int i = 0; i < 100; i++) {
                double x, y;
                switch (j) {
                    case 0:
                        x = 3 + rnd() * 189;
                        y = 296 + .00154 * (188 - x) * (188 - x);
                        break;
                    case 1:
                        x = 45 + rnd() * 132;
                        y = 348 + .002 * (175 - x) * (175 - x);
                        break;
                    case 2:
                        x = 1112 + rnd() * 273;
                        y = 341 - .24 * (x - 1112);
                        break;
                    default:
                        x = 943 + rnd() * 153;
                        y = 275 + .15 * (x - 943);
                        break;
                }
                double h = 2 + rnd() * 6, d = rnd() * 15 + 4;
                C c = mix(0x293734, 0x998440, rnd() * .81);
                poly({{x - d, y}, {x - d * .5, y - h}, {x, y - h * 1.65}, {x + d, y}, {x + 1, y + h * .32}}, c);
                line({x - d * .5, y - h}, {x, y - h * 1.65}, 0xe7a857, 1.3, 188);
            }
        }
        poly({{1221, 321}, {1256, 303}, {1302, 307}, {1378, 278}, {1441, 279}, {1441, 361}, {1275, 344}}, 0x2d3b35);
        for (int i = 0; i < 24; i++) {
            double x = rnd() * 167 + 1241;
            double h = 14 + rnd() * 38;
            fir(x, 346 + rnd() * 16, h, 0x283738);
        }
        // Continuous foundations, visible even before the bridge rises.
        poly({{158, 360}, {214, 347}, {237, 426}, {254, 499}, {259, 551}, {150, 485}}, 0x34313e);
        poly({{1027, 371}, {1080, 357}, {1136, 424}, {1095, 528}, {1022, 548}, {1012, 458}}, 0x423644);
        poly({{99, 370}, {215, 345}, {233, 332}, {231, 427}, {198, 450}, {161, 431}}, 0x483a42);
        poly({{1036, 330}, {1145, 353}, {1110, 404}, {1039, 429}}, 0x654643);
        poly({{885, 264},
              {957, 281},
              {1006, 301},
              {1061, 331},
              {1054, 486},
              {1018, 444},
              {1000, 415},
              {953, 385},
              {945, 335},
              {907, 323}},
             0x483a46);
        poly({{885, 264}, {942, 282}, {974, 347}, {931, 329}, {908, 324}}, 0x88564c);
        poly({{910, 292}, {940, 295}, {953, 361}, {931, 343}}, 0x604047);
        for (int i = 0; i < 28; i++) {
            double x = 918 + rnd() * 108;
            fir(x, 330 + .96 * (x - 918), 14 + rnd() * 42, 0x34383e);
        }
        poly({{925, 286}, {967, 296}, {1006, 306}, {1018, 378}, {983, 333}, {981, 319}, {953, 313}}, 0x875851);
        poly({{986, 315}, {1036, 327}, {1037, 414}, {1010, 378}}, 0x493844);
        for (int s : pair01) {
            double x = s ? 1036 : 191;
            ashlar(x, 333, 43, 48, 9, 0xac7350, 0x6f4746);
            rect(x - 2, 332, 47, 3, 0xffcb83);
        }
    }
    void foreground() {
        for (int s : sides) {
            auto state = g.Save();
            if (s == -1) {
                g.TranslateTransform(1440, 0);
                g.ScaleTransform(-1.f, 1.f);
            }
            C dark = 0x142633;
            double w = s == 1 ? 190 : 336;
            poly({{0, 414}, {w * .62, 474}, {w * .67, 514}, {w * 1.2, 563}, {w * 1.7, 587}, {w * 2, 641}, {-3, 641}},
                 dark);
            for (int i = 0; i < 48; i++) {
                double x = rnd() * w, h = (w - x) * .74 + 16 + rnd() * 60;
                fir(x, 530 + 45 * x / w, h, i % 3 ? dark : 0x1e3238, true);
            }

            for (int i = 0; i < 33; i++) {
                double x = rnd() * w * 1.5, b = 533 + 73 * x / (w * 1.5), d = 10 + rnd() * 42;
                poly({{x - d, b + 11}, {x - d * .5, b - d * .37}, {x + d * .5, b - d * .5}, {x + d, b + 10}}, dark);
                line({x - d * .5, b - d * .37}, {x + d * .5, b - d * .5}, 0xb17a51, 1.4, 110);
            }
            g.Restore(state);
        }
    }

    static constexpr int pitch = 276, spring = 544, half = 106, rise = 139;
    static constexpr double offset = (rise * rise - half * half) / (2. * half);
    static constexpr double radius = half + offset;
    static P arc(double x, int side, double q, double dr = 0) {
        double a = q * atan2(double(rise), offset);
        return {x + side * ((radius + dr) * cos(a) - offset), spring - (radius + dr) * sin(a)};
    }
    void support(double x, bool end) {
        double v = smooth(t / .166);
        if (v == 0) return;
        auto state = g.Save();
        g.SetClip(RectF(x - 55, 564 - 193 * v, 110, 195 * v + 1));
        if (end) {
            ashlar(x - 32, 368, 64, 194, 12, 0xbb8159, 0x714851);
            rect(x - 33, 371, 9, 184, 0x372d40, 94);
        }
        ashlar(x - 32, 526, 64, 40, 9, 0xb87b55, 0x693e40);
        rect(x - 36, 533, 72, 8, 0x543a43);
        rect(x - 36, 533, 72, 2, 0xf3b772);
        rect(x - 39, 550, 78, 13, 0x513843);
        rect(x - 39, 550, 78, 2, 0xbe7854);
        g.Restore(state);
    }
    void truss(double x) {
        if (t < .065 || t >= .648) return;
        double v = lo(smooth((t - .065) / .108), smooth((.648 - t) / .064));
        C wood = 0x5f3c37;
        auto beam = [&](P a, P b, double width) {
            line(a, b, 0x302633, width + 2);
            line(a, b, wood, width);
            line({a.x, a.y - 1.6}, {b.x, b.y - 1.6}, 0xf3a658, 1.3);
        };
        auto state = g.Save();
        g.SetClip(RectF(x - 120, 556 - 161 * v, 240, 172));
        if (!rich) {
            for (int s : sides) {
                beam({x + s * 52, 560}, {x + s * 52, 467}, 6);
                beam({x + s * 52, 472}, {x, 410}, 6);
                beam({x + s * 52, 472}, {x + s * 100, 497}, 6);
                for (int i = 0; i < 6; i++) beam(arc(x, s, i / 6., -3), arc(x, s, (i + 1) / 6., -3), 6);
            }
            beam({x - 106, 528}, {x + 106, 528}, 6);
            beam({x - 91, 467}, {x + 91, 467}, 6);
            g.Restore(state);
            return;
        }
        for (int s : sides) {
            beam({x + s * 50, 560}, {x + s * 50, 456}, 7);
            beam({x + s * 98, 527}, {x, 467}, 6);
            beam({x + s * 49, 529}, {x + s * 100, 493}, 5);
            beam({x + s * 52, 476}, {x, 413}, 6);
            beam({x + s * 49, 468}, arc(x, s, .72, -3), 6);
            for (int i = 0; i < 8; i++) beam(arc(x, s, i / 8., -3), arc(x, s, (i + 1) / 8., -3), 6);
        }
        beam({x, 531}, {x, 409}, 7);
        beam({x - 110, 530}, {x + 110, 530}, 7);
        beam({x - 90, 466}, {x + 90, 466}, 6);
        g.Restore(state);
    }
    void arch(double x, int idx) {
        double start = .168 + (idx == 1 ? .024 : 0);
        int n = int(sat((t - start) / .25) * 12);
        bool closed = t >= start + .252;
        truss(x);
        if (n == 0) return;
        for (int s : sides) {
            for (int i = 0; i < n; i++) {
                double q = i * .94 / 12, r = (i + 1) * .94 / 12;
                P a = arc(x, s, q), b = arc(x, s, r), c = arc(x, s, r, 18), d = arc(x, s, q, 18);
                // Inner vault in shade, then the radial joint.
                poly({a, b, {b.x - s * 8, b.y + 11}, {a.x - s * 8, a.y + 11}}, 0x392c39);
                C base = mix(0xb67853, 0xffd392, .25 + .54 * (i / 12.) + .075 * (i * 7 % 5));
                poly({a, b, c, d}, base);
                line(a, b, 0x744344, 2);
                line(a, d, 0x754748, 1.2);
                line(c, d, 0xffdf96, 1.8);
            }
        }
        if (!closed) return;
        if (t > .435) {
            // Solid masonry fitted to the extrados. Build courses upwards.
            Points<80> edge;
            edge.emplace_back(x - 139, 377);
            edge.emplace_back(x - 139, spring);
            for (int j = 0; j <= 32; j++) edge.push_back(arc(x, -1, j * .94 / 32, 17));
            for (int j = 32; j >= 0; j--) edge.push_back(arc(x, 1, j * .94 / 32, 17));
            edge.emplace_back(x + 139, spring);
            edge.emplace_back(x + 139, 377);

            auto save = g.Save();
            g.SetArch(edge);
            g.SetClip(RectF(x - 140, 545 - 170 * smooth((t - .435) / .136), 280, 182));
            ashlar(x - 138, 376, 277, 168, 11, 0xc0865b, 0x9a624f);
            grad(x - 139, 376, 279, 168, 0x542e33, 0x2a2333, false, 0, 168);
            g.Restore(save);
        }
        for (int s : sides) {
            for (int j = 0; j < 20; j++) {
                line(arc(x, s, j * .047, 18), arc(x, s, (j + 1) * .047, 18), 0x6a4341, 2.4);
                line(arc(x, s, j * .047, 20), arc(x, s, (j + 1) * .047, 20), 0xeeb275, 1.7);
            }
        }
        auto l = arc(x, -1, .94, 19), r = arc(x, 1, .94, 19);
        poly({l, {x, 382}, r, {x + 9, 407}, {x, 413}, {x - 9, 407}}, 0x734541);
        poly({{l.x + 1, l.y}, {x, 384}, {r.x - 1, r.y}, {x + 7, 406}, {x, 410}, {x - 7, 406}}, 0xffcb82);
        poly({{x, 384}, {r.x - 1, r.y}, {x + 7, 406}, {x, 410}}, 0xd08b53);
    }
    void pier(double x, bool end) {
        if (t < .44) return;
        double v = smooth((t - .44) / .141), w = end ? 25 : 19;
        auto state = g.Save();
        g.SetClip(RectF(x - 45, 563 - 196 * v, 90, 201));
        ashlar(x - w, 420, 2 * w, 135, 12, 0xf0af6c, 0x81514a);
        rect(x - w, 422, 2.2, 133, 0xfcbb76);
        rect(x + w - 4, 422, 6, 131, 0x492f3b, 152);
        poly({{x - w - 2, 423}, {x, 394}, {x + w + 2, 423}}, 0x60414a);
        poly({{x - w - 2, 420}, {x, 391}, {x, 420}}, 0xfbc379);
        poly({{x, 391}, {x + w + 2, 420}, {x, 420}}, 0x9a5d49);
        rect(x - w - 2, 420, 2 * w + 4, 3, 0x643a39);
        rect(x - w - 2, 420, 2 * w + 4, 1.2, 0xffcf84);
        poly({{x - 29, 553}, {x - 24, 510}, {x, 478}, {x + 24, 510}, {x + 29, 553}}, 0x593844);
        poly({{x - 24, 510}, {x, 478}, {x, 516}}, 0xffc47a);
        poly({{x, 478}, {x + 24, 510}, {x, 516}}, 0xaf7051);
        poly({{x - 24, 511}, {x, 517}, {x, 553}, {x - 29, 553}}, 0xbf8054);
        for (int i = 0; i < 3; i++) {
            line({x - 25 - i, 521 + i * 11}, {x, 527 + i * 11}, 0x694141, 1.4);
            line({x, 527 + i * 11}, {x + 25 + i, 521 + i * 11}, 0x332732, 1.4);
        }
        rect(x - 33, 551, 66, 8, 0x614148);
        rect(x - 33, 550, 66, 2, 0xefaf6a);
        g.Restore(state);
    }
    void parapet() {
        if (t < .553) return;
        auto save = g.Save();
        double v = smooth((t - .553) / .075);
        g.SetClip(RectF(175, 391 - 112 * v, 925, 125));
        ashlar(211, 287, 848, 16, 8, 0xca8b57, 0xac6e55);
        rect(210, 285, 850, 3, 0xffcf87);
        rect(211, 300, 848, 35, 0xf6be74);
        grad(211, 333, 848, 40, 0x95614d, 0x593844);
        for (int i = 0; i < 42; i++) line({212 + i * 20, 302}, {207 + i * 20, 325}, 0xa36443, 1, 86);
        rect(209, 372, 852, 14, 0x6e4343);
        rect(206, 372, 858, 5, 0xf2b671);
        rect(211, 379, 848, 2, 0xbd7951);
        g.Restore(save);
    }
    void block(double x, double w, double v, int j) {
        if (v <= 0) return;
        double y = 311 - 6 * (1 - v);
        C c = mix(0xf7c586, 0xe6a765, double(j * 7 % 11) / 11);
        grad(x, y, w + .4, 375 - y, c, 0xda985f);
        rect(x, y, 1, 375 - y, 0x754339, 158);
        rect(x + 1.1, y, 1, 375 - y, 0xffdf93, 142);
        // Weathered upper and lower arrises, without a separate nameplate.
        for (int i = 0; i < 4; i++) {
            double a = 2 + fmod(j * 23 + i * 17, w - 10);
            double b = i % 2 ? y + 7 : 372;
            poly({{x + a, b}, {x + a + 5, b}, {x + a + 2, b + (i % 2 ? 1.8 : -1.6)}}, 0x7f4733, 78);
        }
        {
            rect(x, y, w + .4, 4, 0xffd794);
            rect(x, y + 4, w + .4, 2.5, 0x975844);
        }
    }
    // Hand-cut outlines. Coordinates are local to the individual ashlar.
    void glyph(char ch, C color) {
        GraphicsPath p;
        int x = 0, y = 0;
        auto move = [&](int a, int b) {
            p.StartFigure();
            x = a;
            y = b;
        };
        auto l = [&](int a, int b) {
            p.AddLine(x, y, a, b);
            x = a;
            y = b;
        };
        auto c = [&](int a, int b, int d, int e, int f, int h) {
            p.AddBezier(x, y, a, b, d, e, f, h);
            x = f;
            y = h;
        };
        if (ch == 'S' || ch == 's') {
            if (ch == 's') {
                g.TranslateTransform(0, 12);
                g.ScaleTransform(.8, .73);
            }
            move(31, -1);
            l(33, 1);
            l(28, 11);
            l(25, 11);
            c(22, 4, 10, 3, 10, 10);
            c(10, 15, 17, 16, 24, 19);
            c(39, 26, 34, 41, 17, 45);
            l(7, 42);
            l(2, 45);
            l(0, 43);
            l(5, 32);
            l(7, 32);
            c(13, 42, 26, 40, 25, 33);
            c(24, 28, 18, 27, 11, 24);
            c(-3, 19, 0, 6, 16, 0);
            l(26, 3);
            l(31, -1);
            p.CloseFigure();
            if (ch == 'S') {
                move(2, 28);
                l(8, 24);
                l(17, 28);
                l(15, 30);
                l(7, 28);
                l(3, 31);
                p.CloseFigure();
                move(19, 15);
                l(28, 13);
                l(34, 8);
                l(32, 15);
                l(25, 18);
            }
        } else if (ch == 't') {
            move(0, 15);
            l(6, 12);
            l(13, 3);
            l(16, 3);
            l(16, 13);
            l(26, 13);
            l(23, 17);
            l(16, 17);
            l(16, 36);
            l(20, 39);
            l(25, 36);
            l(26, 38);
            l(16, 45);
            l(6, 40);
            l(6, 17);
            l(0, 17);
        } else if (ch == 'e') {
            move(30, 21);
            l(10, 31);
            l(10, 35);
            l(18, 39);
            l(28, 34);
            l(30, 36);
            l(16, 45);
            l(1, 39);
            l(1, 20);
            l(16, 11);
            l(24, 13);
            p.CloseFigure();
            move(10, 27);
            l(21, 21);
            l(15, 15);
            l(10, 18);
        } else if (ch == 'a') {
            move(2, 19);
            l(15, 11);
            l(28, 15);
            l(28, 36);
            l(32, 39);
            l(35, 37);
            l(36, 39);
            l(28, 45);
            l(20, 41);
            l(12, 45);
            l(1, 40);
            l(1, 30);
            l(19, 23);
            l(19, 19);
            l(12, 16);
            l(8, 18);
            l(10, 22);
            l(6, 25);
            p.CloseFigure();
            move(19, 27);
            l(10, 31);
            l(10, 37);
            l(15, 40);
            l(19, 38);
        } else if (ch == 'd') {
            move(12, 2);
            l(24, -2);
            l(32, 2);
            l(32, 36);
            l(18, 45);
            l(2, 39);
            l(2, 20);
            l(16, 12);
            l(23, 15);
            l(23, 6);
            l(18, 3);
            l(12, 5);
            p.CloseFigure();
            move(11, 18);
            l(11, 36);
            l(19, 40);
            l(23, 37);
            l(23, 20);
            l(14, 16);
        } else if (ch == 'f') {
            move(0, 15);
            l(6, 13);
            l(6, 6);
            l(19, -2);
            l(26, 1);
            l(29, 0);
            l(29, 2);
            l(24, 8);
            l(16, 4);
            l(15, 5);
            l(15, 13);
            l(25, 13);
            l(22, 17);
            l(15, 17);
            l(15, 37);
            l(20, 40);
            l(13, 45);
            l(4, 41);
            l(6, 38);
            l(6, 17);
            l(0, 17);
        } else if (ch == 'D') {
            move(2, 5);
            l(12, 0);
            l(20, 2);
            c(42, -3, 49, 28, 32, 39);
            l(19, 45);
            l(7, 42);
            l(1, 44);
            l(1, 41);
            l(7, 37);
            l(7, 11);
            l(11, 8);
            l(6, 6);
            l(2, 8);
            p.CloseFigure();
            move(16, 7);
            l(16, 37);
            l(24, 40);
            c(36, 36, 36, 11, 21, 6);
            p.CloseFigure();
            move(1, 12);
            l(4, 10);
            l(4, 34);
            l(1, 36);
        } else {
            move(0, 6);
            l(8, 0);
            l(15, 3);
            l(23, 0);
            if (ch == 'P') {
                c(39, 0, 42, 21, 31, 26);
                l(21, 29);
                l(16, 27);
            } else {
                l(32, 2);
                l(36, 0);
                l(32, 9);
                l(22, 6);
                l(16, 8);
                l(16, 20);
                l(23, 20);
                l(29, 16);
                l(27, 25);
                l(20, 24);
                l(16, 26);
            }
            l(16, 37);
            l(24, 40);
            l(16, 45);
            l(7, 41);
            l(1, 44);
            l(0, 42);
            l(7, 36);
            l(7, 9);
            l(4, 6);
            l(1, 8);
            p.CloseFigure();
            if (ch == 'P') {
                move(16, 8);
                l(16, 23);
                l(24, 25);
                c(31, 20, 29, 6, 21, 5);
                p.CloseFigure();
            }
            move(1, 13);
            l(4, 10);
            l(4, 33);
            l(1, 36);
        }
        p.CloseFigure();
        fill(p, color);
    }
    void tracery(double cx) {
        // A recessed quatrefoil in a roundel, between two paired lancets.
        dot(cx, 346, 21, 21, 0xffd793);
        dot(cx, 344.5, 21, 21, 0x855039);
        dot(cx, 345.5, 18.9, 18.9, 0xe9a963);
        for (int layer : reverse01) {
            C c = layer ? 0xffde96 : 0x73402e;
            double cy = 345 + layer * 1.6;
            for (int s : sides) {
                dot(cx + s * 8.6, cy, 7.3, 7.3, c);
                dot(cx, cy + s * 8.6, 7.3, 7.3, c);
            }
            dot(cx, cy, 7.6, 7.6, c);
        }
    }
    void arcade(double cx) {
        lancet(cx, 324, 33, 40, 0xffd895);
        lancet(cx, 322.5, 33, 40, 0x905237);
        lancet(cx, 326, 29, 34, 0xe5a561);
        for (int s : sides) {
            lancet(cx + s * 6.6, 340, 11, 20, 0xffdc93);
            lancet(cx + s * 6.6, 338, 11, 21, 0x955335);
        }
        dot(cx, 334, 4, 4, 0x915436);
    }
    void inscription() {
        constexpr char name[] = "SteadfastPDF";
        constexpr int count = 12;
        constexpr double widths[] = {35, 26, 31, 35, 36, 29, 35, 28, 26, 38, 44, 36};
        double width[count], sum = 0;
        for (int j = 0; j < count; j++) {
            width[j] = widths[j] * 1.09 + 10;
            sum += width[j];
        }
        double x = 635 - sum * .5, edge = x - 221;
        for (int s : sides) {
            double a = s == -1 ? 221 : 1270 - x;
            for (int i = 0; i < 3; i++) {
                double u = a + i * edge / 3;
                block(u, edge / 3, smooth((t - .622) / .042), i);
                if (t >= .664) {
                    if (i == 1)
                        tracery(u + edge / 6);
                    else
                        arcade(u + edge / 6);
                }
            }
        }
        for (int j = 0; j < count; j++) {
            double v = smooth((t - .642 - .025 * j) / .044);
            if (v > 0) {
                block(x, width[j], v, j);
                // Incised type, aligned on a single baseline. Each joint falls in a side bearing.
                auto state = g.Save();
                g.SetClip(RectF(x, 316, width[j], 57));
                for (int layer : reverse01) {
                    auto hold = g.Save();
                    g.TranslateTransform(float(x + 5), float(323 + layer * 1.9 - 7 * (1 - v)));
                    g.ScaleTransform(1.09f, 1);
                    glyph(name[j], layer ? 0xffe6a3 : 0x432c2a);
                    g.Restore(hold);
                }
                g.Restore(state);
            }
            x += width[j];
        }
        if (t > .953) {
            double u = smooth((t - .953) / .047);
            rect(201, 310, 868, 3 * u, 0xffdb95);
            for (int a : ends) {
                grad(a, 377 - 70 * u, 32, 70 * u, 0xf3bb79, 0xb07250, true);
                rect(a - 3, 373 - 70 * u, 38, 5, 0xffd68c);
                rect(a - 2, 378 - 70 * u, 36, 3, 0x7d4742);
            }
        }
    }

    void courtyard() {
        // A second arch frames a small court and the recessed keep.
        lancet(1168, 194, 63, 77, 0x382c38);
        lancet(1168, 203, 49, 68, 0x74504a);
        lancet(1168, 209, 43, 62, 0x382936);
        lancet(1168, 213, 36, 58, 0xdf9961);
        rect(1150, 236, 36, 20, 0xa5644c);
        poly({{1150, 236}, {1168, 226}, {1186, 236}}, 0x654152);
        rect(1151, 235, 34, 2, 0xf2ab68);
        for (int i = 0; i < 3; i++) {
            double x = 1156 + i * 12;
            lancet(x, 239, 6, 12, 0x503444);
            lancet(x, 241, 3, 7, i == 1 ? 0x75463b : 0xf0af60);
        }
        poly({{1137, 271}, {1150, 253}, {1186, 253}, {1199, 271}}, 0xc48b58);
        poly({{1150, 271}, {1161, 253}, {1185, 253}, {1178, 271}}, 0xf5bd74);
        for (int j = 0; j < 3; j++) line({1151 - j * 4, 256 + j * 5}, {1185 + j * 4, 256 + j * 5}, 0x855047, 1);
    }
    void gate() {
        double a = (rich ? trip.opening(sec) : smooth((sec - 3.06) / 1.04)) * 1.51;
        // Hinge points remain at the jambs. Upper edges recede with the leaves.
        for (int s : sides) {
            double sn = sin(a), cs = cos(a);
            auto project = [&](double u, double y) -> P {
                double d = u * sn;
                return {1168 + s * (31.5 - u * 31.5 * cs - d * 6), y + (241 - y) * d * .23};
            };
            auto top = [](double u) { return 193 + 41.58 * (1 - u) - 13 * lo(u, 1 - u); };
            for (int j = 0; j < 6; j++) {
                double p = j / 6., q = (j + 1) / 6.;
                poly({project(p, top(p)), project(q, top(q)), project(q, 271), project(p, 271)},
                     j % 2 ? 0xa35e40 : 0xb47147);
                line(project(p, top(p)), project(p, 271), 0x6a3b36, 1.1);
                line(project(p, top(p)), project(q, top(q)), 0xe1a362, 1.2);
            }
            line(project(1, 193), project(1, 271), 0x412c34, 2.4);
            for (int y = 238; y <= 260; y += 22) {
                line(project(.02, y), project(.81, y), 0x40303a, 3.8);
                for (int j = 1; j <= 3; j++) {
                    P u = project(j * .2, y);
                    dot(u.x, u.y, .95, .95, 0xe9ae64);
                }
            }
            P ring = project(.78, 249);
            dot(ring.x, ring.y, 2.7 * lo(1., cos(a) + .21), 3.1, 0x362936);
            dot(ring.x, ring.y - 1, 1.7 * lo(1., cos(a) + .21), 1.9, 0xc58244);
        }
    }
    void candle(double x, double y, double w, double h, double phase) {
        // A steady bed of light with slow, independent variations in each room.
        double warm = rich ? .53 + .125 * sin(rate(1.12) * sec + phase) + .032 * sin(rate(2.13) * sec + phase * 2) +
                                 .085 * sin(rate(.54) * sec + phase * 3)
                           : .47 + .17 * sin(8.7 * sec + phase) + .12 * sin(15.6 * sec + phase * 2) +
                                 .18 * sin(4.2 * sec + phase * 3);
        lancet(x, y + 3, w * .66, h - 4, mix(0x693832, 0xe69043, warm));
        if (w > 8) {
            rect(x - 1, y + 4, 2, h - 4, 0x50373a);
            rect(x - w * .5, y + h * .45, w, 1.6, 0x53373a);
        }
        halo(x, y + h * .73, w * 1.35, 0xf79034, rich ? 1.1 + 4.2 * warm : int(1 + 5 * warm));
    }
    void pennon() {
        // A single wind field also bends the firs below.
        line({1008, 57}, {1008, 13}, 0x332d37, 2.3);
        line({1009, 49}, {1009, 13}, 0xba895a, .8);
        dot(1008, 12, 2.8, 2.8, 0xf6c478);
        // A shared edge belongs to two strips. Evaluate each wave just once.
        struct Fold {
            double x, y, h;
            P at(double v) const { return {x, y + h * v}; }
        };
        double wind = 4 * sin((rich ? rate(1.09) : 2.42) * sec);
        auto fold = [&](double u) -> Fold {
            double wave =
                sin(7.5 * u - (rich ? rate(3.55) : 5.3) * sec) + .32 * sin(13 * u - (rich ? rate(5.15) : 7.9) * sec);
            double b = u * (5 * wave + wind + 7);
            return {1007 - 86 * u + u * 2 * wave, 17 + b, 23 - 11 * u};
        };
        auto left = fold(0);
        for (int i = 0; i < 48; i++) {
            double a = i / 48., b = (i + 1) / 48.;
            auto right = fold(b);
            C blue = mix(0x102936, 0x396177, .48 + .41 * cos(7.5 * a - (rich ? rate(3.55) : 5.3) * sec));
            for (int k : pair01) {
                auto notch = [k](double u) { return .5 + (k ? 1 : -1) * .5 * sat((u - .754) / .246); };
                P u = left.at(k), v = right.at(k), p = left.at(notch(a)), q = right.at(notch(b));
                poly({u, v, q, p}, blue);
                line(u, v, 0xe5b568, 1.5);
                if (a > .75) line(p, q, 0xefbf69, 1.3);
            }
            left = right;
        }
        for (double u = .1; u < .22; u += .085) {
            auto bar = fold(u);
            line(bar.at(.04), bar.at(.96), 0xe2af5f, 2.7);
        }
    }
    void movingFirs() {
        seed = 1493;
        fir(43, 304, 285, 0x152832, true, true);
        fir(113, 283, 185, 0x1a3038, true, true);
    }
    void grove() {
        // Preserve the original sequence of branch shapes for the static trees.
        seed = 1493;
        for (int i = 0; i < 2 * (1 + 2 * 22); i++) rnd();
        fir(146, 290, 141, 0x203439, true, true);
        fir(183, 293, 88, 0x243536, true, true);
        fir(1415, 507, 366, 0x142633, true, true);
        fir(1340, 498, 251, 0x172b32, true, true);
        fir(1292, 492, 143, 0x182b34, true, true);
    }
    void horse(Guest kind, double distance) {
        // One full four-beat walk in just over a second. Account for the 1.03 deck scale.
        constexpr double stride = 40.;
        double phase = distance / (stride * 1.03);
        double beat = sin(2 * tau * phase - .4);
        double sway = sin(tau * phase + .6);
        dot(1, 0, 29, 2.4, 0x714534, 102);
        C mane = 0x291f2a, coat = kind == Noble ? 0xb69379 : kind == Packhorse ? 0x73402b : 0x53332f, mail = 0x363441;
        auto leg = [&](int side, bool fore) {
            double step = phase + (side == 1 ? .5 : 0) + (fore ? .75 : 0);
            step -= int(step);
            // The hoof is stationary on the deck during stance. During swing it
            // covers a full stride in world space with zero end velocity.
            constexpr double stance = .60;
            double swing = sat((step - stance) / (1. - stance));
            double arc = 4 * swing * (1 - swing);
            double lift = arc * arc;
            double a = fore ? 12 : -12;
            double toe = a + stride * (stance * .5 - step + smooth(swing));
            double knee = a + (fore ? 1. : -3.2) + .47 * (toe - a) + lift * (fore ? 4.6 : -1.2);
            P ankle = {toe - .9 - lift * 1.1, -3 - (fore ? 5.3 : 4.6) * lift};
            P joint = {knee, -11 - 2.8 * lift - .8 * (toe - a) * (toe - a) / 144.};
            C c = side == 1 ? coat : mane;
            line({a, -21}, joint, c, 4);
            line(joint, ankle, c, 2.4);
            dot(joint.x, joint.y, 1.9, 2.1, c);
            poly({{toe - 2, ankle.y - 1}, {toe, ankle.y - 1}, {toe + 3, ankle.y + 3}, {toe - 2, ankle.y + 3}}, mane);
        };
        leg(-1, false);
        leg(-1, true);
        g.TranslateTransform(0, beat * .35);
        poly({{-14, -27},
              {-21, -25},
              {-27 + sway, -17 + .5 * sway},
              {-29 + 1.5 * sway, -11 + sway},
              {-23, -13},
              {-18, -20}},
             mane);
        dot(-11, -22, 8, 7.8, coat);
        dot(0, -21, 14, 7, coat);
        dot(11, -22, 7, 8, coat);
        double nod = -.9 + .74 * sin(2 * tau * phase - 1.5);
        poly({{7, -24},
              {12, -35 + nod},
              {18, -38 + nod},
              {23, -34 + nod},
              {27, -27 + nod},
              {23, -26 + nod},
              {18, -30 + nod},
              {16, -21}},
             coat);
        poly({{8, -27}, {11, -35 + nod}, {18, -39 + nod}, {17, -34 + nod}, {14, -32}, {12, -26}}, mane);
        poly({{18, -36 + nod}, {18, -42 + nod}, {21, -37 + nod}, {23, -41 + nod}, {22, -34 + nod}}, mane);
        line({24, -30 + nod}, {26, -31 + nod}, 0xe9b175, 1.2);
        line({23, -29 + nod}, {7, -33}, mane, 1.1);
        dot(21, -34 + nod, 1, 1, 0x181a24);
        g.TranslateTransform(0, -beat * .35);
        leg(1, false);
        leg(1, true);
        g.TranslateTransform(0, beat * .35);
        poly({{-12, -28}, {8, -29}, {7, -18}, {-3, -14}, {-12, -19}}, 0x243b45);
        line({-11, -19}, {-3, -15}, 0xd2a45e, 1.3);
        line({-3, -15}, {7, -18}, 0xd2a45e, 1.3);
        if (kind == Packhorse) {
            // Rolled cloth and a strapped wooden pannier.
            rect(-12, -38, 22, 10, 0x563330);
            rect(-10, -37, 19, 7, 0x995435);
            line({-13, -39}, {6, -39}, 0x18434a, 6);
            dot(6, -39, 3, 3, 0x639188);
            dot(6, -39, 1.4, 1.4, 0x1e424a);
            rect(-13, -31, 22, 15, 0x352535);
            rect(-12, -30, 20, 13, 0xa45c30);
            rect(-12, -27, 20, 2, 0xefaf54);
            for (int xx : sides) {
                rect(-3 + xx * 6, -42, 2, 25, 0x4a2a27);
                rect(-3 + xx * 6, -26, 2, 3, 0xffd675);
            }
        } else if (kind == Noble) {
            double fly = 2.4 * sin(phase * tau * .5);
            poly({{-3, -45}, {-18, -36 + fly}, {-30, -35 + fly}, {-17, -27}, {-3, -26}, {5, -31}, {4, -44}}, 0x77253a);
            line({-28, -34 + fly}, {-17, -27}, 0xe79e4b, 1.6);
            line({-17, -27}, {-5, -27}, 0xf6be5e, 1.4);
            poly({{-5, -44}, {2, -46}, {6, -32}, {-5, -30}}, 0xb3373b);
            line({-3, -44}, {6, -43}, 0xffdea1, 3);
            line({0, -41}, {9, -34}, 0x782132, 4);
            line({8, -35}, {11, -35}, 0xefaf72, 2);
            line({-2, -30}, {5, -24}, 0x512436, 5);
            line({5, -24}, {3, -15}, mane, 3);
            line({2, -15}, {7, -15}, mane, 3);
            dot(0, -49, 4.7, 5.4, 0x3e2230);
            rect(1, -51, 4, 6, 0xe29d6b);
            dot(-1, -54, 7, 3.8, 0x722136);
            line({-7, -53}, {6, -53}, 0xe8a34a, 1.6);
            poly({{-3, -55}, {-8, -61}, {-14, -61 + fly}, {-18, -57 + fly}, {-11, -59 + fly}}, 0xffdc91);
        } else {
            // Lance, mantle, hauberk, helm and shield.
            line({7, -20}, {12, -66}, 0x392937, 1.65);
            poly({{10, -64}, {13, -72}, {14, -63}}, 0x626071);
            line({13, -72}, {14, -63}, 0xffda8c, .95);
            poly({{-5, -44}, {-18, -32 + .55 * sway}, {-24, -30 + sway}, {-12, -28}, {0, -32}}, 0x2a3749);
            poly({{-6, -44}, {3, -45}, {7, -31}, {4, -26}, {-8, -28}}, mail);
            line({2, -42}, {9, -35}, mail, 3.8);
            line({9, -35}, {10, -36}, 0xc39262, 2);
            line({-1, -28}, {5, -24}, mail, 4);
            line({5, -24}, {3, -15}, 0x242536, 3);
            line({2, -15}, {7, -15}, mane, 2.8);
            poly({{-5, -45}, {-5, -51}, {0, -55}, {5, -51}, {5, -44}}, 0x484957);
            poly({{0, -55}, {5, -51}, {5, -44}, {2, -45}}, 0xc19d79);
            line({-2, -49}, {6, -49}, 0x171d29, 1.65);
            poly({{-10, -40}, {1, -40}, {0, -32}, {-5, -28}, {-10, -33}}, 0xc79c5e);
            poly({{-9, -39}, {0, -39}, {-1, -33}, {-5, -30}, {-9, -34}}, 0x243b4b);
            line({-8, -34}, {-2, -38}, 0xcaa565, 1.5);
        }
    }
    void walker(Guest kind, double distance) {
        bool monk = kind == Monk, priest = kind == Priest, trader = kind == Merchant;
        C ink = 0x241e2a, skin = 0xe6a069, gold = 0xf1bc63;
        C cloth = monk ? 0x674032 : priest ? 0x282438 : trader ? 0x903d30 : 0x38545a;
        double phase = distance / (28. * 1.03), sway = sin(tau * phase);
        double rise = .95 * sway * sway;
        dot(0, 0, 10, 1.3, 0x603329, 110);
        // Heel remains stationary for the supporting half-stride.
        for (int side : sides) {
            double q = fmod(phase + (side < 0 ? .5 : 0), 1.);
            double foot = 28. * (.25 - q + smooth((q - .5) * 2));
            double lift = q < .5 ? 0 : 4.1 * sin(6.283185 * (q - .5));
            C leg = side < 0 ? ink : 0x402c30;
            P knee(foot * .48 + lift * .86, -10 - lift * .56);
            line({0, -18 - rise}, knee, leg, 4.2);
            line(knee, {foot, -1 - lift}, leg, 3.2);
            line({foot - 1, -1 - lift}, {foot + 3, -1 - lift}, ink, 2.4);
        }
        g.TranslateTransform(0, -rise);
        // Mantle cut, headgear and carried objects remain distinct at icon scale.
        double hem = monk || priest ? -4 : trader ? -12 : -14;
        poly({{-4, -32}, {3, -32}, {5, -24}, {4, -21}, {7, hem}, {-2, hem + 1}, {-9 + sway, hem}, {-5, -23}}, cloth);
        poly({{-4, -31}, {-1, -29}, {-2, -21}, {-4, hem}, {-9 + sway, hem}, {-5, -23}}, mix(cloth, ink, .56));
        line({-6, -21}, {4, -21}, monk ? 0xe1b472 : ink, 1.6);
        if (monk) line({2, -21}, {1 + sway, -10}, 0xe1b472, 1);
        dot(1, -35, 4, 5, 0x36212b);
        poly({{1, -38}, {5, -37}, {6, -34}, {5, -34}, {5, -31}, {1, -31}}, skin);
        if (monk) {
            poly({{-8, -32}, {-4, -40}, {1, -41}, {6, -38}, {2, -37}, {2, -32}, {6, -29}, {2, -26}, {-8, -28}},
                 0x47282a);
            line({-4, -40}, {2, -40}, 0xb46c44, 1.3);
            poly({{2, -33}, {6, -33}, {4, -28}, {2, -30}}, 0xbf9973);
            double grip = 8 + 2 * sway;
            line({grip + 1, -43}, {8 + 5 * sway, rise}, 0x39212a, 1.8);
            dot(grip + 1, -43, 1.6, 1.6, gold);
            line({-1, -30}, {2, -23}, cloth, 6);
            line({1, -24}, {grip, -26}, 0x805038, 4.8);
            dot(grip, -26, 1.8, 1.8, skin);
        } else if (priest) {
            poly({{-4, -37}, {-5, -41}, {-2, -40}, {0, -43}, {2, -41}, {5, -42}, {5, -37}}, ink);
            poly({{-5, -31}, {4, -31}, {7, -16}, {-7, -16}}, 0xe8cda5);
            line({-3, -31}, {-3, -16}, 0x99432e, 2.4);
            line({3, -31}, {4, -16}, 0x99432e, 2.4);
            rect(4, -29, 6, 9, 0x572a2c);
            rect(5, -28, 4, 1, gold);
            line({-2, -28}, {0, -22}, 0xbe9573, 5);
            line({-1, -22}, {6, -24}, 0xf3ddad, 4);
            dot(7, -24, 1.7, 1.6, skin);
        } else {
            if (trader) {
                dot(0, -39, 6, 3.7, 0x762633);
                line({-6, -38}, {5, -38}, 0xc77040, 2);
                poly({{2, -33}, {6, -33}, {4, -28}, {2, -29}}, ink);
                line({4, -31}, {-5, -20}, gold, 1.4);
                rect(-8, -22, 7, 7, 0x4c2832);
                rect(-8, -22, 7, 2, 0xdf9145);
                line({0, -29}, {-3, -23}, cloth, 5);
                line({-3, -23}, {-9, -23}, 0x6d2d2b, 4);
                dot(-9, -23, 1.8, 1.8, skin);
            } else {
                // Sheaf lashed across the back and a broad straw hat.
                poly({{-10, -17}, {-17, -35}, {-8, -38}, {-5, -18}}, 0x784128);
                for (int i = 0; i < 5; i++) {
                    double x = -17 + i * 2.35, y = -36 - (i * 7 % 5);
                    line({-9 + i * .65, -18}, {x, y}, i % 2 ? 0xd08939 : 0xe9b256, 1.6);
                    line({x, y}, {x - 1, y - 3}, 0xffcf70, 1.9);
                }
                line({-14, -28}, {-6, -30}, ink, 2);
                poly({{-10, -37}, {-5, -39}, {-3, -43}, {4, -43}, {6, -39}, {11, -37}}, 0xb57332);
                line({-10, -37}, {11, -37}, 0x422532, 1.8);
                line({-9, -38}, {10, -38}, 0xf8c764, 1.2);
                line({0, -29}, {4, -23}, cloth, 4.2);
                line({4, -23}, {5 + 5 * sway, -18}, 0xbb7051, 3.3);
                dot(5 + 5 * sway, -18, 1.7, 1.8, skin);
            }
        }
    }

    // Route coordinate increases towards the castle. The last bend shortens
    // the side view and the far jamb hides travellers inside the passage.
    struct Pose {
        double x, y, sx, sy;
    };
    Pose pose(const Passage& trip, double advance) {
        double d = trip.entering ? advance : Passage::length - advance;
        double x = d - 46, y = 304 + .00167 * pow(hi(0., 202 - x), 2);
        double turn = sat((x - 1040) / 166.);
        if (turn > 0) {
            x = 1040 + 166 * turn + 41 * turn * turn - 79 * turn * turn * turn;
            y = 304 + 7 * sin(turn * 3.14159265359) - 43 * turn * turn * turn;
        }
        double inside = sat((d - 1252.) / 68.);
        x += 44 * inside * inside + hi(0., d - 1320.);
        y -= 7 * inside;
        double scale = 1.03 - .30 * smooth(turn) - .17 * inside;
        double narrow = 1 - .40 * smooth(turn);
        int face = trip.entering ? 1 : -1;
        return {x, y, face * scale * narrow, scale};
    }
    void traveller(const Passage& trip, double advance, Guest kind) {
        if (advance < 0 || advance > Passage::length) return;
        Pose p = pose(trip, advance);
        auto state = g.Save();
        g.SetClip(RectF(0, 0, 1186, 640));
        g.TranslateTransform(p.x, p.y);
        g.ScaleTransform(p.sx, p.sy);
        if (kind == Knight || kind == Noble || kind == Packhorse) {
            horse(kind, advance);
        } else {
            walker(kind, advance);
        }
        g.Restore(state);
    }
    void traffic(const Passage& trip) {
        double advance = trip.progress(sec);
        if (trip.kind == Merchant && advance >= 0 && advance <= Passage::length + 66) {
            // Keep the rope attached at both ends, including on the bend.
            Pose hand = pose(trip, advance), rein = pose(trip, advance - 66);
            P a(hand.x - 9 * hand.sx, hand.y - 23 * hand.sy);
            P b(rein.x + 24 * rein.sx, rein.y - 29 * rein.sy);
            P sag((a.x + b.x) * .5, (a.y + b.y) * .5 + 3.);
            auto state = g.Save();
            g.SetClip(RectF(0, 0, 1186, 640));
            line(a, sag, 0x513131, 1.15);
            line(sag, b, 0x513131, 1.15);
            g.Restore(state);
            traveller(trip, advance - 66, Packhorse);
        }
        traveller(trip, advance, trip.kind);
    }
    void deckEdge() {
        // Near edge of the deck overlaps the hooves, far stones remain behind.
        if (t >= .66) {
            rect(191, 300, 888, 4, 0x945b46);
            rect(191, 300, 888, 2, 0xffd385);
            rect(191, 304, 888, 4, 0xf6be74);
        }
    }

    enum Layer {
        Flag,
        Light1,
        Light2,
        Light3,
        Light4,
        Light5,
        Doors,
        Left,
        Right,
        People,
        Edge,
        Fir,
        Birds,
        Layers
    };
    void moving(Damage* changes = nullptr) {
        auto layer = [&](Layer id) { g.dirty = changes ? changes + id : nullptr; };
        if (!rich) {
            movingFirs();
            grove();
        }
        layer(Flag);
        pennon();
        layer(Light1);
        candle(1270, 94, 10, 21, 1.8);
        layer(Light2);
        candle(1292, 133, 10, 21, 4.7);
        layer(Light3);
        candle(1055, 167, 10, 23, 2.4);
        layer(Light4);
        candle(1092.63, 201, 6.37, 13, 3.8);
        layer(Light5);
        candle(1230.63, 169, 6.37, 13, 7.1);
        layer(Doors);
        if (!rich || t < 1) courtyard();
        gate();
        if (!rich) return;
        layer(Left);
        movingFirs();
        seed = 1653;
        fir(130, 292, 127, 0x1d343b, true, true);
        layer(Right);
        fir(1325, 379, 181, 0x152832, true, true);
        layer(People);
        traffic(trip);
        layer(Edge);
        deckEdge();
        layer(Fir);
        seed = 377;
        fir(8, 404, 103, 0x152832, true, true);
        layer(Birds);
        // The flock crosses both boundaries completely while out of sight.
        double flight = fmod(sec + 6., 54.);
        if (flight > 24) return;
        for (int i = 0; i < 5; i++) {
            double x = -126 + 72 * flight + i * 25;
            double y = 116 + 23 * sin(.26 * flight) + mag(i - 2) * 9 - 5 * sin(i * 3.1 + flight * .9);
            double h = 2.4 + 4.5 * sin(9 * flight + i * 1.9);
            double w = 9 - mag(i - 2);
            poly({{x - w, y - h},
                  {x - 3, y - h * .8},
                  {x, y - 1},
                  {x + 4, y - h * .7},
                  {x + w, y - h * .91},
                  {x + 3, y - h * .22},
                  {x, y + 2},
                  {x - 4, y - h * .31}},
                 0x45323b);
        }
    }
    void masonry() {
        for (int j = 0; j < 4; j++) support(221 + j * pitch, j == 0 || j == 3);
        for (int j = 0; j < 3; j++) arch(359 + j * pitch, j);
        for (int j = 0; j < 4; j++) pier(221 + j * pitch, j == 0 || j == 3);
        parapet();
    }
};
class Scene {
    int w = 0, h = 0;
    bool rich = false;
    bool built = false;
    bool engraved = false;
    C* bg = nullptr;
    Damage changes[Art::Layers]{};
    C* retained = nullptr;
    static void copy(C* dst, const C* src, int n) {
        if (n <= 0) return;
#ifdef __wasm__
        __builtin_memcpy(dst, src, n * sizeof(C));
#else
        memcpy(dst, src, n * sizeof(C));
#endif
    }
    void restore(C* out) {
        for (auto& d : changes) {
            int x = hi(0, d.x0), n = lo(w, d.x1) - x;
            if (n > 0)
                for (int y = hi(0, d.y0); y < lo(h, d.y1); y++) copy(out + y * w + x, bg + y * w + x, n);
            d = {};
        }
    }
    // The river reflects only the immobile strip below the road. Store
    // the tinted, unshifted rows in the unused bottom of the background.
    void prepareRiver() {
        int base = int(w * 557. / 1440);
        for (int y = base; y < h; y++) {
            double q = (y - base) * 1440. / w;
            int row = hi(0, base - 1 - int((y - base) * 1.25));
            for (int x = 0; x < w; x++)
                bg[y * w + x] = 0xff000000 | mix(bg[row * w + x], packed(0x243b4d), .29 + q * .004);
        }
    }
    void river(C* pixels, double t) {
        int y0 = int(w * 557. / 1440);
        for (int y = y0; y < h; y++) {
            double q = (y - y0) * 1440. / w;
            int k = int(q);
            int shift =
                rich ? int((2 + .12 * q) * w / 1440. * (sin(2.7 * k + rate(1.38) * t) + sin(.67 * k - rate(.73) * t)))
                     : 0;
            if (engraved) {
                C* dst = pixels + y * w;
                const C* src = bg + y * w;
                int left = hi(0, -shift), right = hi(0, shift);
                for (int x = 0; x < left; x++) dst[x] = src[0];
                copy(dst + left, src + right, w - left - right);
                for (int x = w - right; x < w; x++) dst[x] = src[w - 1];
                continue;
            }
            int row = hi(0, y0 - 1 - int((y - y0) * 1.25));
            C* src = pixels + row * w;
            for (int x = 0; x < w; x++) {
                C c = src[bound(x + shift, 0, w - 1)];
                pixels[y * w + x] = 0xff000000 | mix(c, packed(0x243b4d), .29 + q * .004);
            }
        }
        Graphics g(w, h, pixels);
        Art a(g, rich, t, w);
        for (int j = 0; j < (rich ? 178 : 75); j++) {
            double x = 130 + a.rnd() * 1140, b = 558 + a.rnd() * 82;
            double v = rich ? sin(rate(1.54) * t + j) : 0;
            int alpha = int(42 + a.rnd() * 76 + 23 * v);
            double dh = .8 + a.rnd() * 2;
            a.rect(x + v * 5, b, 3 + a.rnd() * 53, dh, j % 3 ? 0xffcd86 : 0x172b37, alpha);
        }
    }

  public:
    // Use a multiple of nine between 90 and Graphics::limit. Caller supplies w*h pixels.
    Scene() = default;
    Scene(int width, bool extended, C* buffer) : w(width), h(width * 4 / 9), rich(extended), bg(buffer) { landscape(); }

  private:
    void landscape() {
        Graphics g(w, h, bg);
        for (int i = 0; i < w * h; i++) bg[i] = packed(0xff263344);
        Art a(g, rich, 0, w);
        a.sky();
        a.land();
        a.foreground();
        if (rich) a.grove();
    }

  public:
    Journey journey{};
    // Only the construction uses unwrapped time. All motion shares a closed clock.
    // The player keeps the output buffer alive across successive frames.
    void drawRetained(C* out, double seconds) {
        double t = rich ? sat(seconds / 5.) : sat(seconds / 4.2) * (4.2 / 3.);
        double phase = rich ? fmod(seconds, period) : t * 3.;
        if ((t < .648 && built) || (t < 1 && engraved)) {
            landscape();
            engraved = built = false;
        }
        if (t >= .648 && !built) {
            Graphics g(w, h, bg);
            Art a(g, rich, t, w);
            a.masonry();
            built = true;
        }
        if (rich && t >= 1 && !engraved) {
            Graphics g(w, h, bg);
            Art a(g, rich, 1, w);
            a.inscription();
            a.courtyard();
            prepareRiver();
            engraved = true;
        }
        if (engraved && out == retained)
            restore(out);
        else {
            copy(out, bg, w * int(w * 557. / 1440));
            for (auto& d : changes) d = {};
        }
        retained = engraved ? out : nullptr;
        {
            Graphics g(w, h, out);
            Art a(g, rich, t, w);
            a.sec = phase;
            if (rich) a.trip = journey.at(phase);
            a.moving(engraved ? changes : nullptr);
            if (!built) a.masonry();
            if (t >= .622 && !engraved) a.inscription();
        }
        river(out, phase);
    }
};
} // namespace Burg
