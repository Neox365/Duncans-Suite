#include "Soundstage.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace eq {

namespace {

const double kPi = 3.14159265358979323846;

struct RoomSpec {
    const wchar_t* name;
    const wchar_t* hint;
    int width, cross, depth;       // empfohlene Regler
    double rt60;                   // Nachhallzeit in s
    double preMs;                  // Vorverzoegerung des Halls
    double damp;                   // Daempfung der Hoehen im Hall (0 = hell ... 1 = sehr dunkel)
    double tail;                   // Pegel des Halls
    double er;                     // Pegel der fruehen Reflexionen
    int nEr;
    double erMs[7];
};

const RoomSpec kRooms[kRoomCount] = {
    { L"Aus", L"Kein Raum. Nur Bühnenbreite und Crossfeed wirken.", 100, 0, 0, 0.0, 0.0, 0.0, 0.0, 0.0, 0, {} },
    { L"Gaming / Ortung", L"Enge, präzise Reflexionen ohne Hall-Fahne: Schritte und Richtungen bleiben klar.", 120, 20, 10, 0.12, 2.0, 0.40, 0.35, 0.55, 5, { 3.7, 6.9, 10.4, 14.8, 20.3 } },
    { L"Kino", L"Warmer, breiter Raum mit viel Tiefe, wie ein Heimkino.", 130, 30, 45, 0.55, 12.0, 0.55, 0.80, 0.60, 6, { 8.5, 13.9, 21.7, 30.6, 42.8, 56.1 } },
    { L"Studio", L"Trocken und neutral, wie vor Nahfeld-Monitoren.", 100, 15, 10, 0.18, 3.0, 0.45, 0.45, 0.50, 4, { 2.9, 4.8, 7.6, 11.3 } },
    { L"Konzertsaal", L"Große räumliche Tiefe für Musik und Live-Streams.", 140, 35, 70, 1.60, 28.0, 0.70, 1.00, 0.55, 7, { 17.0, 25.6, 37.9, 52.4, 70.8, 92.7, 118.0 } },
    { L"Wohnzimmer", L"Gemütlich und leicht gedämpft, wie Musik im Wohnzimmer.", 110, 25, 25, 0.38, 6.0, 0.60, 0.55, 0.60, 5, { 2.4, 4.1, 6.6, 9.8, 13.5 } },
    { L"Kathedrale", L"Riesiger, langer Nachhall mit weichen Höhen. Für Orgel, Chor und Ambient.", 150, 30, 80, 2.80, 45.0, 0.75, 1.00, 0.45, 7, { 26.0, 41.0, 58.0, 79.0, 103.0, 131.0, 160.0 } },
    { L"Badezimmer", L"Kleiner, harter, heller Raum, wie Singen unter der Dusche.", 105, 20, 40, 0.90, 1.5, 0.05, 0.70, 0.90, 7, { 1.6, 2.7, 3.9, 5.3, 6.8, 8.6, 10.7 } },
};

struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed) {}
    double next() {                     // gleichverteilt in -1 ... 1 (kleiner LCG, reicht fuer Rauschen)
        s = s * 1664525u + 1013904223u;
        return (static_cast<double>(s >> 8) / 8388608.0) - 1.0;
    }
};

// Tiefpass 2. Ordnung (RBJ, Q = 0,707), angewendet auf eine Folge
void LowpassInPlace(std::vector<double>& x, double fc)
{
    const double w0 = 2.0 * kPi * fc / kStageSampleRate, c = std::cos(w0), al = std::sin(w0) / (2.0 * 0.7071);
    const double a0 = 1.0 + al;
    const double b0 = (1.0 - c) / 2.0 / a0, b1 = (1.0 - c) / a0, b2 = b0, a1 = -2.0 * c / a0, a2 = (1.0 - al) / a0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (double& v : x) {
        const double y = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = v; y2 = y1; y1 = y;
        v = y;
    }
}

// Peak-/Kerbfilter (RBJ), angewendet auf eine Folge
void PeakInPlace(std::vector<double>& x, double fc, double dB, double q)
{
    const double A = std::pow(10.0, dB / 40.0), w0 = 2.0 * kPi * fc / kStageSampleRate, c = std::cos(w0), al = std::sin(w0) / (2.0 * q);
    const double a0 = 1.0 + al / A, b0 = (1.0 + al * A) / a0, b1 = -2.0 * c / a0, b2 = (1.0 - al * A) / a0, a1 = -2.0 * c / a0, a2 = (1.0 - al / A) / a0;
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    for (double& v : x) {
        const double y = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = v; y2 = y1; y1 = y;
        v = y;
    }
}

// Kopfschatten nach Brown/Duda (Kugelkopf, Radius 8,75 cm): Filter 1. Ordnung, Staerke haengt vom Einfallswinkel zum Ohr ab
void HeadShadowInPlace(std::vector<double>& x, double thetaDeg)
{
    const double alphaMin = 0.1, thetaMin = 150.0;
    const double alpha = 1.0 + alphaMin / 2.0 + (1.0 - alphaMin / 2.0) * std::cos(thetaDeg / thetaMin * kPi);
    const double w0 = 343.0 / 0.0875, tauK = (1.0 / (2.0 * w0)) * 2.0 * kStageSampleRate;      // Bilinear-Transformation
    const double d = 1.0 + tauK, b0 = (1.0 + alpha * tauK) / d, b1 = (1.0 - alpha * tauK) / d, a1 = (1.0 - tauK) / d;
    double x1 = 0, y1 = 0;
    for (double& v : x) {
        const double y = b0 * v + b1 * x1 - a1 * y1;
        x1 = v; y1 = y;
        v = y;
    }
}

std::vector<double> Lowpass(size_t n, double fc)    // Impulsantwort des Tiefpasses
{
    std::vector<double> d(n, 0.0);
    d[0] = 1.0;
    LowpassInPlace(d, fc);
    return d;
}

std::vector<double> Conv(const std::vector<double>& a, const std::vector<double>& b)
{
    std::vector<double> o(a.size() + b.size() - 1, 0.0);
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == 0.0) continue;
        for (size_t j = 0; j < b.size(); ++j) o[i + j] += a[i] * b[j];
    }
    return o;
}

void AddAt(std::vector<double>& dst, const std::vector<double>& src, size_t at, double gain)
{
    if (dst.size() < at + src.size()) dst.resize(at + src.size(), 0.0);
    for (size_t i = 0; i < src.size(); ++i) dst[at + i] += gain * src[i];
}

size_t MsToSamples(double ms) { return static_cast<size_t>(std::lround(ms * kStageSampleRate / 1000.0)); }

// Hall: abklingendes, gedaempftes Rauschen; wird auf Energie 1 gebracht
std::vector<double> Tail(const RoomSpec& r, uint32_t seed)
{
    const size_t len = static_cast<size_t>(r.rt60 * 1.05 * kStageSampleRate) + 1;
    std::vector<double> n(len);
    Rng rng(seed);
    const double a = 1.0 - 0.85 * r.damp;            // Ein-Pol-Tiefpass: dunklere Raeume = kleineres a
    double y = 0.0;
    for (size_t i = 0; i < len; ++i) {
        const double t = static_cast<double>(i) / kStageSampleRate;
        const double env = std::exp(-6.9078 * t / r.rt60);
        const double fade = std::min(1.0, static_cast<double>(i) / 96.0);        // weicher Einsatz, kein Knacken
        y += a * (rng.next() - y);
        n[i] = y * env * fade;
    }
    double e = 0.0;
    for (double v : n) e += v * v;
    if (e > 0.0) for (double& v : n) v /= std::sqrt(e);
    return n;
}

}  // namespace

const wchar_t* RoomName(int room) { return kRooms[std::clamp(room, 0, kRoomCount - 1)].name; }
const wchar_t* RoomHint(int room) { return kRooms[std::clamp(room, 0, kRoomCount - 1)].hint; }

StageSettings RoomDefaults(int room)
{
    const RoomSpec& r = kRooms[std::clamp(room, 0, kRoomCount - 1)];
    StageSettings s;
    s.room = std::clamp(room, 0, kRoomCount - 1);
    s.width = r.width; s.cross = r.cross; s.depth = r.depth;
    return s;
}

void ClampStage(StageSettings& s)
{
    s.room = std::clamp(s.room, 0, kRoomCount - 1);
    s.width = std::clamp(s.width, kStageWidthMin, kStageWidthMax);
    s.cross = std::clamp(s.cross, 0, 100);
    s.depth = std::clamp(s.depth, 0, 100);
    s.level = std::clamp(s.level, 0, kStageLevelMax);
    s.angle = std::clamp(s.angle, kStageAngleMin, kStageAngleMax);
    s.bass = std::clamp(s.bass, -kStageToneMax, kStageToneMax);
    s.voice = std::clamp(s.voice, -kStageToneMax, kStageToneMax);
    s.upmix = std::clamp(s.upmix, 0, 100);
}

bool StageActive(const StageSettings& in)
{
    StageSettings s = in;
    ClampStage(s);
    return s.on && (s.surround || s.width != 100 || s.cross > 0 || (s.room > 0 && s.depth > 0));
}

// Weg einer virtuellen Box (Winkel az in Grad, + = rechts, 0 = vorn) zu einem Ohr: Kopfschatten, Laufzeit, Ohrmuschel
std::vector<double> SpeakerToEar(double az, bool rightEar, size_t n)
{
    const double earAz = rightEar ? 100.0 : -100.0;
    double theta = std::fabs(az - earAz);
    if (theta > 180.0) theta = 360.0 - theta;
    const double sa = std::sin(az * kPi / 180.0), lat = std::asin(std::fabs(sa));
    const bool nearEar = std::fabs(sa) > 0.05 && (sa > 0.0) == rightEar;
    const size_t itd = (nearEar || std::fabs(sa) <= 0.05) ? 0 : static_cast<size_t>(std::lround(0.0875 / 343.0 * (lat + std::sin(lat)) * kStageSampleRate));
    std::vector<double> h(n, 0.0);
    h[std::min(itd, n - 1)] = 1.0;
    HeadShadowInPlace(h, theta);
    if (nearEar) PeakInPlace(h, 3200.0, 3.0, 1.0);
    PeakInPlace(h, 8500.0, -5.0, 3.0);
    if (std::fabs(az) > 110.0) PeakInPlace(h, 6500.0, -4.0, 0.7);       // hinten: Hoehen gedaempft (Richtungshinweis)
    return h;
}

StageIr BuildSurroundIr(const StageSettings& s)
{
    const size_t n = 512;
    // Paar bei +-az: Mitte-Anteil (nah + fern) und Seiten-Anteil (nah - fern); ein Lautsprecherpaar braucht so nur zwei Kanaele
    auto pair = [&](double az, std::vector<double>& mid, std::vector<double>& side, double& energy) {
        const std::vector<double> a = SpeakerToEar(az, true, n), b = SpeakerToEar(az, false, n);   // naher (rechts) und ferner Ohrweg der rechten Box
        mid.assign(n, 0.0); side.assign(n, 0.0);
        energy = 0.0;
        for (size_t i = 0; i < n; ++i) { mid[i] = a[i] + b[i]; side[i] = a[i] - b[i]; energy += a[i] * a[i]; }
    };
    std::vector<double> m[3], d[3], c(n, 0.0);
    double e[3] = { 0, 0, 0 };
    pair(s.angle, m[0], d[0], e[0]);          // vorn
    pair(150.0, m[1], d[1], e[1]);            // hinten (RL/RR)
    pair(90.0, m[2], d[2], e[2]);             // seitlich (SL/SR)
    {   // Mitte: gleicher Weg zu beiden Ohren
        c = SpeakerToEar(0.0, true, n);
        for (double& v : c) v *= 0.7071;
    }
    double eFront = e[0];
    const double scale = 1.0 / std::sqrt(std::max(1.0, eFront * 1.2));    // wie beim Stereo-Raumklang: nie lauter als das Original
    StageIr ir;
    ir.channels = kSurroundChannels;
    const std::vector<double>* order[8] = { &m[0], &d[0], &c, nullptr, &m[1], &d[1], &m[2], &d[2] };   // Reihenfolge der Kanaele im Mixformat 7.1
    for (int k = 0; k < 8; ++k) {
        ir.ch[k].assign(n, 0.0f);
        if (order[k]) for (size_t i = 0; i < n; ++i) ir.ch[k][i] = static_cast<float>((*order[k])[i] * scale);
    }
    return ir;
}

bool SurroundFxActive(const StageSettings& in)
{
    StageSettings s = in;
    ClampStage(s);
    return s.on && s.surround && (s.width != 100 || (s.room > 0 && s.depth > 0));
}

StageIr BuildSurroundFxIr(const StageSettings& in)
{
    StageSettings s = in;
    ClampStage(s);
    s.surround = false; s.cross = 0; s.head = false;           // Kopfmodell steckt schon im Surround
    return BuildStereoFxIr(s);
}

StageIr BuildStereoFxIr(const StageSettings& in)
{
    StageSettings s = in;
    ClampStage(s);
    s.surround = false;
    const StageIr st = BuildStageIr(s);                        // symmetrisch: LL = ch[0], LR = ch[1]
    StageIr ir;
    ir.channels = 2;
    ir.ch[0].resize(st.length()); ir.ch[1].resize(st.length());
    for (size_t i = 0; i < st.length(); ++i) {
        ir.ch[0][i] = st.ch[0][i] + st.ch[1][i];               // Mitte: LL + LR
        ir.ch[1][i] = st.ch[0][i] - st.ch[1][i];               // Seite: LL - LR
    }
    return ir;
}

StageIr BuildStageIr(const StageSettings& in)
{
    StageSettings s = in;
    ClampStage(s);
    if (s.surround) return BuildSurroundIr(s);
    const size_t kBase = 1024;

    // 1. Buehnenbreite: Seitensignal ueber 120 Hz mit Faktor w, darunter unveraendert (Bass bleibt in der Mitte)
    const double w = s.width / 100.0;
    std::vector<double> lp120 = Lowpass(kBase, 120.0);
    std::vector<double> F(kBase);
    for (size_t i = 0; i < kBase; ++i) F[i] = (1.0 - w) * lp120[i] + (i == 0 ? w : 0.0);
    std::vector<double> A(kBase), B(kBase);          // gleiche Seite / andere Seite
    for (size_t i = 0; i < kBase; ++i) {
        const double d = i == 0 ? 1.0 : 0.0;
        A[i] = (d + F[i]) / 2.0;
        B[i] = (d - F[i]) / 2.0;
    }

    // 2. Crossfeed: der andere Kanal kommt ~0,27 ms spaeter und ohne Hoehen (Tiefpass 700 Hz) leiser ans Ohr
    const double c = s.cross / 100.0;
    std::vector<double> LL = A, LR = B;
    if (c > 0.0) {
        // Weg zum eigenen Ohr (ipsi) und zum anderen Ohr (contra) je Lautsprecher
        std::vector<double> ipsi(kBase, 0.0), contra(kBase, 0.0);
        if (s.head) {
            // Kopfmodell: Lautsprecher bei +-Winkel (Standard 30 Grad), Ohren bei +-100 Grad -> Einfallswinkel 100-w (nah) und 100+w (fern)
            const double wr = s.angle * kPi / 180.0;
            const size_t itd = static_cast<size_t>(std::lround(0.0875 / 343.0 * (wr + std::sin(wr)) * kStageSampleRate));   // Woodworth: 30 Grad = 13 Abtastwerte = 0,27 ms
            std::vector<double> hi(kBase, 0.0), hc(kBase, 0.0);
            hi[0] = 1.0; hc[itd] = 1.0;
            HeadShadowInPlace(hi, 100.0 - s.angle);
            HeadShadowInPlace(hc, 100.0 + s.angle);
            PeakInPlace(hi, 3200.0, 3.0, 1.0);                          // Ohrmuschel: Betonung um 3 kHz am nahen Ohr
            PeakInPlace(hi, 8500.0, -5.0, 3.0);                         // und eine Kerbe um 8,5 kHz (Richtungshinweis)
            PeakInPlace(hc, 8500.0, -5.0, 3.0);
            for (size_t i = 0; i < kBase; ++i) { ipsi[i] = (i == 0 ? 1.0 - c : 0.0) + c * hi[i]; contra[i] = c * hc[i]; }
        } else {
            const double direct = 1.0 - 0.25 * c, k = 0.5 * c;
            std::vector<double> lp = Lowpass(kBase - 13, 700.0);
            for (size_t i = 0; i < lp.size(); ++i) contra[i + 13] = k * lp[i];     // 13 Abtastwerte bei 48 kHz = 0,27 ms
            ipsi[0] = direct;
        }
        std::vector<double> iA = Conv(ipsi, A), iB = Conv(ipsi, B), cA = Conv(contra, A), cB = Conv(contra, B);
        LL.assign(iA.size(), 0.0);
        LR.assign(iA.size(), 0.0);
        for (size_t i = 0; i < iA.size(); ++i) { LL[i] = iA[i] + cB[i]; LR[i] = iB[i] + cA[i]; }
    }
    std::vector<double> T[4] = { LL, LR, LR, LL };    // L->L, L->R, R->L, R->R (symmetrisch)

    // 3. Raum: fruehe Reflexionen (mit einfacher Kopf-Naeherung fuer das fernere Ohr) und Hall, parallel zum Direktsignal
    if (s.room > 0 && s.depth > 0) {
        const RoomSpec& r = kRooms[s.room];
        const double wet = s.depth / 100.0;
        const std::vector<double> head = Lowpass(48, 3500.0);      // fernes Ohr: weniger Hoehen
        std::vector<double> W[4];
        for (int inp = 0; inp < 2; ++inp) {
            const int same = inp == 0 ? 0 : 3, other = inp == 0 ? 1 : 2;       // Kanalnummern L->L / R->R und L->R / R->L
            for (int i = 0; i < r.nEr; ++i) {
                const double side = (i % 2 == 0) ? 1.0 : -1.0;               // abwechselnd links/rechts einfallend
                const double t = r.erMs[i] * (inp == 0 ? 1.0 : 1.06);
                const double g = r.er * wet * std::pow(0.78, i);
                const bool toSame = side > 0;                                  // fuer beide Eingaenge gleich, sonst waere ein Ohr lauter
                const double gNear = toSame ? 1.0 : 0.55, gFar = toSame ? 0.55 : 1.0;
                AddAt(W[same], { 1.0 }, MsToSamples(t), g * gNear);
                AddAt(W[other], head, MsToSamples(t) + MsToSamples(0.25), g * gFar);
            }
            const std::vector<double> a = Tail(r, 1234u + 17u * inp), b = Tail(r, 98765u + 31u * inp);
            const size_t pre = MsToSamples(r.preMs);
            AddAt(W[same], a, pre, r.tail * wet * 0.5);
            AddAt(W[other], b, pre, r.tail * wet * 0.5);
        }
        for (int k = 0; k < 4; ++k) {
            if (T[k].size() < W[k].size()) T[k].resize(W[k].size(), 0.0);
            for (size_t i = 0; i < W[k].size(); ++i) T[k][i] += W[k][i];
        }
    }

    // 4. Pegel: nie lauter als das Original (Zeilenenergie je Ausgang <= 1), damit nichts uebersteuert
    size_t len = 0;
    for (auto& t : T) len = std::max(len, t.size());
    for (auto& t : T) t.resize(len, 0.0);
    double e[2] = { 0.0, 0.0 };
    for (size_t i = 0; i < len; ++i) {
        e[0] += T[0][i] * T[0][i] + T[2][i] * T[2][i];          // Ausgang L: von L und von R
        e[1] += T[1][i] * T[1][i] + T[3][i] * T[3][i];
    }
    const double emax = std::max(e[0], e[1]);
    const double scale = emax > 1.0 ? 1.0 / std::sqrt(emax) : 1.0;
    while (len > 64 && std::fabs(T[0][len - 1]) < 1e-6 && std::fabs(T[1][len - 1]) < 1e-6 && std::fabs(T[2][len - 1]) < 1e-6 && std::fabs(T[3][len - 1]) < 1e-6) --len;

    StageIr ir;
    for (int k = 0; k < 4; ++k) {
        ir.ch[k].resize(len);
        for (size_t i = 0; i < len; ++i) ir.ch[k][i] = static_cast<float>(T[k][i] * scale);
    }
    return ir;
}

StageIr ResampleIr(const StageIr& ir, int rate)
{
    if (rate == kStageSampleRate || rate < kMinIrRate || rate > kMaxIrRate) return ir;
    int a = rate, b = kStageSampleRate;
    while (b) { const int t = a % b; a = b; b = t; }
    const int up = rate / a, down = kStageSampleRate / a;                          // rate / 48000 als gekuerzter Bruch
    const double cut = 0.96 * std::min(1.0, static_cast<double>(rate) / kStageSampleRate);      // Grenze knapp unter der kleineren halben Abtastrate
    const int half = static_cast<int>(std::ceil(48.0 / cut));                      // halbe Filterlaenge in 48-kHz-Schritten
    std::vector<double> table(static_cast<size_t>(up) * 2 * half);                 // je Zwischenstelle ein gefensterter Sinc
    for (int p = 0; p < up; ++p) {
        double sum = 0.0;
        for (int k = 0; k < 2 * half; ++k) {
            const double x = (k - half + 1) - static_cast<double>(p) / up, u = x / half;
            const double sinc = std::fabs(x) < 1e-9 ? cut : std::sin(kPi * cut * x) / (kPi * x);
            const double v = std::fabs(u) >= 1.0 ? 0.0 : sinc * (0.42 + 0.5 * std::cos(kPi * u) + 0.08 * std::cos(2.0 * kPi * u));
            table[static_cast<size_t>(p) * 2 * half + k] = v;
            sum += v;
        }
        for (int k = 0; k < 2 * half; ++k) table[static_cast<size_t>(p) * 2 * half + k] *= static_cast<double>(down) / up / sum;     // Pegel bleibt gleich
    }
    const long long n = static_cast<long long>(ir.length());
    const size_t len = static_cast<size_t>((n + 2 * half) * up / down) + 1;
    StageIr o;
    o.channels = ir.channels;
    for (int c = 0; c < ir.channels; ++c) {
        o.ch[c].resize(len);
        for (size_t i = 0; i < len; ++i) {
            const long long num = static_cast<long long>(i) * down, at = num / up - half;      // um "half" verspaetet, damit der Vorlauf des Filters Platz hat
            const double* h = &table[static_cast<size_t>(num % up) * 2 * half];
            double y = 0.0;
            for (int k = 0; k < 2 * half; ++k) {
                const long long j = at + k - half + 1;
                if (j >= 0 && j < n) y += h[k] * ir.ch[c][static_cast<size_t>(j)];
            }
            o.ch[c][i] = static_cast<float>(y);
        }
    }
    return o;
}

std::string StageIrWav(const StageIr& ir, int rate)
{
    const uint32_t n = static_cast<uint32_t>(ir.length()), ch = static_cast<uint32_t>(ir.channels), bytes = n * ch * 4;
    std::string o;
    auto u32 = [&](uint32_t v) { o.append(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { o.append(reinterpret_cast<const char*>(&v), 2); };
    o += "RIFF"; u32(36 + bytes); o += "WAVEfmt "; u32(16);
    u16(3); u16(static_cast<uint16_t>(ch)); u32(static_cast<uint32_t>(rate)); u32(static_cast<uint32_t>(rate) * ch * 4); u16(static_cast<uint16_t>(ch * 4)); u16(32);
    o += "data"; u32(bytes);
    o.reserve(o.size() + bytes);
    for (uint32_t i = 0; i < n; ++i)
        for (int k = 0; k < ir.channels; ++k) o.append(reinterpret_cast<const char*>(&ir.ch[k][i]), 4);
    return o;
}

std::string StageTestWav()
{
    const int rate = kStageSampleRate;
    const double pans[] = { -1.0, -0.5, 0.0, 0.5, 1.0, 0.5, 0.0, -0.5, -1.0, 0.0 };       // links ... rechts ... zurueck ... Mitte
    const size_t burst = rate * 22 / 100, gap = rate * 10 / 100, tail = rate * 15 / 10;
    const size_t n = sizeof(pans) / sizeof(pans[0]) * (burst + gap) + tail;
    std::vector<int16_t> pcm(n * 2, 0);
    Rng rng(4711u);
    size_t pos = 0;
    for (double pan : pans)
    {
        std::vector<double> b(burst);
        for (double& v : b) v = rng.next();
        LowpassInPlace(b, 6000.0);
        const double th = (pan + 1.0) * kPi / 4.0, gl = std::cos(th), gr = std::sin(th);
        for (size_t i = 0; i < burst; ++i)
        {
            const double edge = static_cast<double>(std::min(i, burst - 1 - i));
            const double env = std::min(1.0, edge / (0.012 * rate));                       // weicher Ein- und Ausklang
            const double v = b[i] * env * 0.45;
            pcm[(pos + i) * 2] = static_cast<int16_t>(std::lround(std::clamp(v * gl, -1.0, 1.0) * 32767.0));
            pcm[(pos + i) * 2 + 1] = static_cast<int16_t>(std::lround(std::clamp(v * gr, -1.0, 1.0) * 32767.0));
        }
        pos += burst + gap;
    }
    const uint32_t bytes = static_cast<uint32_t>(pcm.size() * 2);
    std::string o;
    auto u32 = [&](uint32_t v) { o.append(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { o.append(reinterpret_cast<const char*>(&v), 2); };
    o += "RIFF"; u32(36 + bytes); o += "WAVEfmt "; u32(16);
    u16(1); u16(2); u32(rate); u32(rate * 4); u16(4); u16(16);
    o += "data"; u32(bytes);
    o.append(reinterpret_cast<const char*>(pcm.data()), bytes);
    return o;
}

}  // namespace eq
