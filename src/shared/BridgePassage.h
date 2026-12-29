/* SteadfastPDF | Abendwind. License: GPLv3 */
namespace Burg {
enum Guest {
    Knight,
    Farmer,
    Merchant,
    Priest,
    Monk,
    Noble,
    GuestCount,
    Packhorse
};
constexpr double period = 432.;
constexpr double tau = 6.283185307179586;
// Round angular velocities to a whole number of turns over one period.
constexpr double rate(double radians) {
    return int(radians * period / tau + .5) * (tau / period);
}
struct Passage {
    Guest kind = Knight;
    bool entering = true;
    double start = 2;
    static constexpr double length = 1320;
    double pace() const {
        constexpr double speeds[] = {37, 38, 38, 37, 36, 36};
        return speeds[kind];
    }
    double train() const { return kind == Merchant ? 66. : 0.; }
    double duration() const { return (length + train()) / pace(); }
    double progress(double now) const { return pace() * (now - start); }
    double opening(double now) const {
        double elapsed = now - start;
        double before = entering ? duration() - (270 + train()) / pace() : -1.7;
        double after = entering ? duration() + .2 : (225 + train()) / pace();
        return smooth((elapsed - before) / 1.6) * smooth((after + 1.6 - elapsed) / 1.6);
    }
};
// Choose once per opening, never roll the dice at a frame boundary.
struct Journey {
    Passage trips[GuestCount];
    explicit Journey(unsigned seed = 193) {
        auto random = [&]() {
            seed = 1664525u * seed + 1013904223u;
            return seed >> 8;
        };
        for (int i = 1; i < GuestCount; i++) {
            int other = 1 + int(random() % i);
            trips[i].kind = trips[other].kind;
            trips[other].kind = Guest(i);
            trips[i].entering = (random() & 1) != 0;
            trips[i].start = i * 72. + 2. + (int(random() % 10001) - 5000) * .001;
        }
        trips[3].entering = false;
    }
    const Passage& at(double phase) const {
        for (int i = GuestCount - 1; i >= 1; i--)
            if (phase >= trips[i].start - 2.) return trips[i];
        return trips[0];
    }
};
} // namespace Burg
