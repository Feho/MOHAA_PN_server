// Looks into a MOHAA .bsp without the game: flat colours with the lightmap, no textures, no
// static models. Built and started by `just bspview`, with an absolute path to the map.
//
//   <bsp> render <fog> <r g b> <w> <h> <fov> <out.ppm> <x y z> <pitch yaw> [<x2 y2 z2> <frames>]
//       a picture, or raw RGB frames along a line. Magenta: nothing drawn there, a hole.
//   <bsp> check 0 <x y z> <x2 y2 z2>
//       a camera path: points outside the map, nearest wall, nearest static model
//   <bsp> behind 0 <x y z> <x2 y2 z2> <pitch yaw>
//       share of the view that shows walls from behind, for the same path
//   <bsp> top 0 <x y z>                  the ground below a point, and its texture
//   <bsp> skipped 0                      the textures that are never drawn (caulk, clip...)
//   <bsp> scan <fog> [<x,y,z> ...]       suggests camera paths, in general or towards targets
//   <bsp> pair 0 <x,y,z> <x,y,z> <tol>   suggests camera paths that show both targets
//
// <fog> is the farplane distance, 0 for none.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
using namespace std;
struct V {
    float x, y, z;
    V operator+(V o) const { return {x + o.x, y + o.y, z + o.z}; }
    V operator-(V o) const { return {x - o.x, y - o.y, z - o.z}; }
    V operator*(float s) const { return {x * s, y * s, z * s}; }
};
float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float len(V a) { return sqrtf(dot(a, a)); }
V norm(V a) {
    float l = len(a);
    return l > 0 ? a * (1 / l) : a;
}
struct Vt {
    V p;
    float u, v;
    V n;
    V c;
};
struct Tri {
    Vt a, b, c;
    V e1, e2;
    int lm;
    int sh;
    bool sky;
};
vector<unsigned char> D;
int L[28][2];
template <class T>
T rd(size_t o) {
    T t;
    memcpy(&t, &D[o], sizeof t);
    return t;
}
struct Sh {
    string n;
    int f, c;
    V alb;
    bool skip, sky;
};
vector<Sh> shs;
vector<Tri> T;
struct Nd {
    V lo, hi;
    int l, r, s, n;
};
vector<Nd> N;
vector<int> I;
struct SM {
    string m;
    V o;
};
vector<SM> sms;
V alb(const string& n) {
    auto h = [&](const char* k) { return n.find(k) != string::npos; };
    V c{.55f, .53f, .5f};
    if (h("snow"))
        c = {.92f, .94f, 1};
    else if (h("grass") || h("field"))
        c = {.42f, .5f, .25f};
    else if (h("tree") || h("bush") || h("hedge") || h("ivy") || h("foli"))
        c = {.3f, .42f, .2f};
    else if (h("water") || h("ocean"))
        c = {.25f, .38f, .45f};
    else if (h("brick"))
        c = {.62f, .38f, .3f};
    else if (h("roof") || h("shingle") || h("tile"))
        c = {.5f, .32f, .27f};
    else if (h("wood") || h("plank") || h("door") || h("crate"))
        c = {.52f, .38f, .24f};
    else if (h("dirt") || h("mud") || h("ground") || h("terrain"))
        c = {.5f, .42f, .3f};
    else if (h("metal") || h("steel") || h("rust"))
        c = {.45f, .45f, .48f};
    else if (h("plaster") || h("stucco") || h("wall"))
        c = {.75f, .7f, .58f};
    else if (h("rock") || h("cobble") || h("stone"))
        c = {.55f, .54f, .5f};
    else if (h("sand") || h("beach"))
        c = {.78f, .7f, .5f};
    unsigned q = 7;
    for (char k : n) q = q * 31 + k;
    float j = .88f + .24f * ((q % 100) / 100.f);
    return c * j;
}
Vt vert(int i, V off) {
    size_t o = L[4][0] + i * 44;
    Vt v;
    v.p = rd<V>(o) + off;
    v.u = rd<float>(o + 20);
    v.v = rd<float>(o + 24);
    v.n = rd<V>(o + 28);
    v.c = {D[o + 40] / 255.f, D[o + 41] / 255.f, D[o + 42] / 255.f};
    return v;
}
void add(Vt a, Vt b, Vt c, int lm, int sh) {
    Tri t{a, b, c, b.p - a.p, c.p - a.p, lm, sh, shs[sh].sky};
    if (len(cross(t.e1, t.e2)) < 1e-4) return;
    T.push_back(t);
}
Vt mix(Vt a, Vt b, Vt c, float t) {
    float p = (1 - t) * (1 - t), q = 2 * t * (1 - t), r = t * t;
    Vt o;
    o.p = a.p * p + b.p * q + c.p * r;
    o.u = a.u * p + b.u * q + c.u * r;
    o.v = a.v * p + b.v * q + c.v * r;
    o.n = a.n * p + b.n * q + c.n * r;
    o.c = a.c * p + b.c * q + c.c * r;
    return o;
}
void surf(int k, V off) {
    size_t o = L[3][0] + k * 108;
    int f[27];
    memcpy(f, &D[o], 108);
    Sh& s = shs[f[0]];
    if (s.skip) return;
    if (f[2] == 2) {
        int w = f[24], h = f[25];
        for (int r = 0; r + 2 < h; r += 2)
            for (int c = 0; c + 2 < w; c += 2) {
                const int n = 4;
                Vt g[5][5];
                for (int i = 0; i <= n; i++)
                    for (int j = 0; j <= n; j++) {
                        Vt q[3];
                        for (int a = 0; a < 3; a++) {
                            int b = f[3] + (r + a) * w + c;
                            q[a] = mix(vert(b, off), vert(b + 1, off), vert(b + 2, off), i / (float)n);
                        }
                        g[i][j] = mix(q[0], q[1], q[2], j / (float)n);
                    }
                for (int i = 0; i < n; i++)
                    for (int j = 0; j < n; j++) {
                        add(g[i][j], g[i + 1][j], g[i + 1][j + 1], f[7], f[0]);
                        add(g[i][j], g[i + 1][j + 1], g[i][j + 1], f[7], f[0]);
                    }
            }
        return;
    }
    for (int i = 0; i + 2 < f[6]; i += 3) {
        auto ix = [&](int j) { return f[3] + rd<int>(L[5][0] + 4 * (f[5] + i + j)); };
        add(vert(ix(0), off), vert(ix(1), off), vert(ix(2), off), f[2] == 3 ? -1 : f[7], f[0]);
    }
}
int build(int s, int n) {
    Nd d;
    d.lo = {1e9f, 1e9f, 1e9f};
    d.hi = {-1e9f, -1e9f, -1e9f};
    V cl = d.lo, ch = d.hi;
    auto gr = [](V& a, V& b, V p) {
        a = {min(a.x, p.x), min(a.y, p.y), min(a.z, p.z)};
        b = {max(b.x, p.x), max(b.y, p.y), max(b.z, p.z)};
    };
    for (int i = s; i < s + n; i++) {
        Tri& t = T[I[i]];
        gr(d.lo, d.hi, t.a.p);
        gr(d.lo, d.hi, t.b.p);
        gr(d.lo, d.hi, t.c.p);
        gr(cl, ch, (t.a.p + t.b.p + t.c.p) * (1 / 3.f));
    }
    d.s = s;
    d.n = n;
    d.l = d.r = -1;
    int id = N.size();
    N.push_back(d);
    if (n <= 4) return id;
    V e = ch - cl;
    int ax = e.x > e.y ? (e.x > e.z ? 0 : 2) : (e.y > e.z ? 1 : 2);
    auto k = [&](int i) {
        Tri& t = T[i];
        return ax == 0   ? t.a.p.x + t.b.p.x + t.c.p.x
               : ax == 1 ? t.a.p.y + t.b.p.y + t.c.p.y
                         : t.a.p.z + t.b.p.z + t.c.p.z;
    };
    nth_element(I.begin() + s, I.begin() + s + n / 2, I.begin() + s + n,
                [&](int a, int b) { return k(a) < k(b); });
    int l = build(s, n / 2), r = build(s + n / 2, n - n / 2);
    N[id].l = l;
    N[id].r = r;
    N[id].n = 0;
    return id;
}
thread_local bool CULL = false;
struct Hit {
    float t;
    int tri;
    float u, v;
};
Hit cast(V o, V d, float mx = 1e9) {
    Hit h{mx, -1, 0, 0};
    V iv{1 / (d.x == 0 ? 1e-9f : d.x), 1 / (d.y == 0 ? 1e-9f : d.y), 1 / (d.z == 0 ? 1e-9f : d.z)};
    int st[96], sp = 0;
    st[sp++] = 0;
    while (sp) {
        Nd& n = N[st[--sp]];
        float a = (n.lo.x - o.x) * iv.x, b = (n.hi.x - o.x) * iv.x, c = (n.lo.y - o.y) * iv.y,
              e = (n.hi.y - o.y) * iv.y, f = (n.lo.z - o.z) * iv.z, g = (n.hi.z - o.z) * iv.z;
        float t0 = max({min(a, b), min(c, e), min(f, g), 0.f}),
              t1 = min({max(a, b), max(c, e), max(f, g), h.t});
        if (t0 > t1) continue;
        if (n.l >= 0) {
            st[sp++] = n.l;
            st[sp++] = n.r;
            continue;
        }
        for (int i = n.s; i < n.s + n.n; i++) {
            Tri& t = T[I[i]];
            V p = cross(d, t.e2);
            float q = dot(t.e1, p);
            if (fabsf(q) < 1e-7) continue;
            float r = 1 / q;
            V s = o - t.a.p;
            float u = dot(s, p) * r;
            if (u < 0 || u > 1) continue;
            V w = cross(s, t.e1);
            float v = dot(d, w) * r;
            if (v < 0 || u + v > 1) continue;
            if (CULL && t.lm >= 0 && dot(t.a.n + t.b.n + t.c.n, d) > .02f) continue;
            float x = dot(t.e2, w) * r;
            if (x > .05f && x < h.t) h = {x, I[i], u, v};
        }
    }
    return h;
}
int leaf(V p) {
    int n = 0;
    while (n >= 0) {
        size_t o = L[9][0] + n * 36;
        int pl = rd<int>(o);
        V nn = rd<V>(L[1][0] + pl * 16);
        float d = rd<float>(L[1][0] + pl * 16 + 12);
        n = rd<int>(o + (dot(p, nn) >= d ? 4 : 8));
    }
    return -n - 1;
}
int cluster(V p) { return rd<int>(L[8][0] + leaf(p) * 64); }
bool clearAt(V p, float r) {
    if (cluster(p) < 0) return false;
    for (int i = 0; i < 26; i++) {
        float z = 1 - 2 * (i + .5f) / 26, a = i * 2.39996f, q = sqrtf(1 - z * z);
        Hit h = cast(p, {q * cosf(a), q * sinf(a), z}, r);
        if (h.tri >= 0) return false;
    }
    for (auto& s : sms)
        if (len(s.o + V{0, 0, 40} - p) < r + 70) return false;
    return true;
}
void axes(float pi, float ya, V& f, V& r, V& u) {
    pi *= M_PI / 180;
    ya *= M_PI / 180;
    f = {cosf(pi) * cosf(ya), cosf(pi) * sinf(ya), -sinf(pi)};
    r = {sinf(ya), -cosf(ya), 0};
    u = cross(r, f);
}
bool backface(const Tri& t, V d) {
    V n = t.a.n + t.b.n + t.c.n;
    return dot(n, d) > .02f;
}
// share of the view (80 deg) whose first surface is seen from behind: the camera is in or behind a shell
float behind(V p, float pi, float ya) {
    bool k0 = CULL;
    CULL = false;
    V f, r, u;
    axes(pi, ya, f, r, u);
    float k = tanf(40 * M_PI / 180);
    int n = 0, b = 0;
    for (int y = 0; y < 24; y++)
        for (int x = 0; x < 32; x++) {
            V d = norm(f + r * (((x + .5f) / 32 * 2 - 1) * k) + u * ((1 - (y + .5f) / 24 * 2) * k * .75f));
            Hit h = cast(p, d);
            n++;
            if (h.tri >= 0 && !T[h.tri].sky && T[h.tri].lm >= 0 && backface(T[h.tri], d)) b++;
        }
    CULL = k0;
    return b / (float)n;
}
int main(int c, char** v) {
    {
        ifstream f(v[1], ios::binary);
        D.assign(istreambuf_iterator<char>(f), {});
    }
    int ver = rd<int>(4);
    for (int i = 0; i < 28; i++) {
        L[i][0] = rd<int>(12 + 8 * i);
        L[i][1] = rd<int>(16 + 8 * i);
    }
    if (ver != 19) fprintf(stderr, "bsp version %d\n", ver);
    for (int i = 0; i < L[0][1] / 140; i++) {
        size_t o = L[0][0] + i * 140;
        Sh s;
        s.n = (char*)&D[o];
        for (char& k : s.n) k = tolower(k);
        s.f = rd<int>(o + 64);
        s.c = rd<int>(o + 68);
        auto h = [&](const char* k) { return s.n.find(k) != string::npos; };
        s.sky = (s.f & 4) || h("sky");
        s.skip = !s.sky && ((s.f & 0x80) || h("textures/common/") || h("clip") || h("trigger") ||
                            h("nodraw") || h("caulk"));
        s.alb = alb(s.n);
        shs.push_back(s);
    }
    // entities
    vector<map<string, string>> E;
    {
        string t((char*)&D[L[14][0]], L[14][1]);
        map<string, string> e;
        size_t p = 0;
        vector<string> q;
        while (p < t.size()) {
            if (t[p] == '{') {
                e.clear();
                q.clear();
            } else if (t[p] == '}') {
                for (size_t i = 0; i + 1 < q.size(); i += 2) e[q[i]] = q[i + 1];
                E.push_back(e);
            } else if (t[p] == '"') {
                size_t r = t.find('"', p + 1);
                q.push_back(t.substr(p + 1, r - p - 1));
                p = r;
            }
            p++;
        }
    }
    auto vec = [](const string& s) {
        V o{0, 0, 0};
        sscanf(s.c_str(), "%f %f %f", &o.x, &o.y, &o.z);
        return o;
    };
    for (int k = 0; k < rd<int>(L[13][0] + 28); k++) surf(rd<int>(L[13][0] + 24) + k, {0, 0, 0});
    for (auto& e : E) {
        if (e["model"].size() > 1 && e["model"][0] == '*' && e["classname"].find("trigger") == string::npos) {
            size_t o = L[13][0] + 40 * atoi(e["model"].c_str() + 1);
            for (int k = 0; k < rd<int>(o + 28); k++) surf(rd<int>(o + 24) + k, vec(e["origin"]));
        }
    }
    int nt = L[22][1] / 388;
    for (int i = 0; i < nt; i++) {
        size_t o = L[22][0] + i * 388;
        int sc = D[o + 1];
        if (!sc) continue;
        int sh = rd<unsigned short>(o + 40);
        if (sh >= (int)shs.size() || shs[sh].skip) continue;
        float X = (signed char)D[o + 36] * 64.f, Y = (signed char)D[o + 37] * 64.f;
        short z0 = rd<short>(o + 38);
        short lm = rd<short>(o + 42);
        Vt g[9][9];
        for (int a = 0; a < 9; a++)
            for (int b = 0; b < 9; b++) {
                Vt& t = g[a][b];
                t.p = {X + a * 64, Y + b * 64, (float)z0 + 2 * D[o + 304 + b * 9 + a]};
                t.u = (D[o + 2] + .5f + a * sc) / 128.f;
                t.v = (D[o + 3] + .5f + b * sc) / 128.f;
                t.n = {0, 0, 1};
                t.c = {1, 1, 1};
            }
        for (int a = 0; a < 8; a++)
            for (int b = 0; b < 8; b++) {
                add(g[a][b], g[a + 1][b], g[a + 1][b + 1], lm, sh);
                add(g[a][b], g[a + 1][b + 1], g[a][b + 1], lm, sh);
            }
    }
    for (int i = 0; i < L[25][1] / 164; i++) {
        size_t o = L[25][0] + i * 164;
        sms.push_back({(char*)&D[o], rd<V>(o + 128)});
    }
    I.resize(T.size());
    for (size_t i = 0; i < I.size(); i++) I[i] = i;
    build(0, T.size());
    float fog = atof(v[3]);
    if (!strcmp(v[2], "skipped")) {
        map<string, int> m;
        for (int k = 0; k < L[3][1] / 108; k++) {
            Sh& s = shs[rd<int>(L[3][0] + k * 108)];
            if (s.skip) m[s.n]++;
        }
        for (auto& x : m) printf("%s %d; ", x.first.c_str(), x.second);
        puts("");
        return 0;
    }
    if (!strcmp(v[2], "check")) {
        V a{(float)atof(v[4]), (float)atof(v[5]), (float)atof(v[6])},
            b{(float)atof(v[7]), (float)atof(v[8]), (float)atof(v[9])};
        int bad = 0;
        float mn = 1e9;
        for (int i = 0; i <= 48; i++) {
            V x = a + (b - a) * (i / 48.f);
            if (cluster(x) < 0) bad++;
            for (int j = 0; j < 200; j++) {
                float z = 1 - 2 * (j + .5f) / 200, g = j * 2.39996f, q = sqrtf(1 - z * z);
                Hit h = cast(x, {q * cosf(g), q * sinf(g), z});
                if (h.tri >= 0) mn = min(mn, h.t);
            }
        }
        float sm = 1e9;
        string sn;
        for (auto& m : sms)
            for (int i = 0; i <= 48; i++) {
                V x = a + (b - a) * (i / 48.f);
                float l = len(m.o - x);
                if (l < sm) {
                    sm = l;
                    sn = m.m;
                }
            }
        printf("outside=%d wall=%.0f nearest_model=%.0f %s\n", bad, mn, sm, sn.c_str());
        return 0;
    }
    if (!strcmp(v[2], "render")) {
        CULL = true;
        V fc{(float)atof(v[4]), (float)atof(v[5]), (float)atof(v[6])};
        int W = atoi(v[7]), H = atoi(v[8]);
        float fov = atof(v[9]);
        V p{(float)atof(v[11]), (float)atof(v[12]), (float)atof(v[13])};
        V f, r, u;
        axes(atof(v[14]), atof(v[15]), f, r, u);
        V p0 = p, p1 = p;
        int nf = 1;
        if (c > 19) {
            p1 = {(float)atof(v[16]), (float)atof(v[17]), (float)atof(v[18])};
            nf = atoi(v[19]);
        }
        FILE* o = fopen(v[10], "wb");
        for (int fr = 0; fr < nf; fr++) {
            float e = nf > 1 ? fr / (nf - 1.f) : 0;
            p = p0 + (p1 - p0) * (e * e * (3 - 2 * e));
            vector<unsigned char> out(W * H * 3);
            atomic<int> row{0};
            vector<thread> th;
            float k = tanf(fov * M_PI / 360);
            // markers for static models (geometry not in this pak)
            for (int q = 0; q < 4; q++)
                th.emplace_back([&] {
                    CULL = true;
                    int y;
                    while ((y = row++) < H)
                        for (int x = 0; x < W; x++) {
                            V col{0, 0, 0};
                            for (int s = 0; s < 4; s++) {
                                float sx = ((x + (s & 1 ? .75f : .25f)) / W * 2 - 1) * k,
                                      sy = (1 - (y + (s & 2 ? .75f : .25f)) / H * 2) * k * H / W;
                                V d = norm(f + r * sx + u * sy);
                                Hit h = cast(p, d);
                                V c;
                                V skyc = fog > 0 ? fc : V{.45f, .52f, .62f};
                                if (h.tri < 0)
                                    c = {.9f, 0, .9f};
                                else {
                                    Tri& t = T[h.tri];
                                    if (t.sky)
                                        c = skyc;
                                    else {
                                        float w = 1 - h.u - h.v;
                                        V l{1, 1, 1};
                                        if (t.lm >= 0) {
                                            float U = (t.a.u * w + t.b.u * h.u + t.c.u * h.v) * 128 - .5f,
                                                  Vv = (t.a.v * w + t.b.v * h.u + t.c.v * h.v) * 128 - .5f;
                                            int iu = floorf(U), iv = floorf(Vv);
                                            float fu = U - iu, fv = Vv - iv;
                                            l = {0, 0, 0};
                                            for (int a = 0; a < 2; a++)
                                                for (int b = 0; b < 2; b++) {
                                                    int X = min(127, max(0, iu + a)),
                                                        Y = min(127, max(0, iv + b));
                                                    size_t o =
                                                        L[2][0] + (size_t)t.lm * 49152 + (Y * 128 + X) * 3;
                                                    if ((long)o + 2 < L[2][0] + L[2][1])
                                                        l = l + V{D[o] / 255.f, D[o + 1] / 255.f,
                                                                  D[o + 2] / 255.f} *
                                                                    ((a ? fu : 1 - fu) * (b ? fv : 1 - fv));
                                                }
                                        } else
                                            l = (t.a.c * w + t.b.c * h.u + t.c.c * h.v) * .45f;
                                        if (shs[t.sh].n.find("water") != string::npos ||
                                            shs[t.sh].n.find("river") != string::npos ||
                                            shs[t.sh].n.find("ocean") != string::npos)
                                            l = V{.4f, .4f, .4f};
                                        V n = norm(cross(t.e1, t.e2));
                                        float sd = .85f + .15f * fabsf(n.x * .6f + n.y * .3f + n.z * .7f);
                                        V a = shs[t.sh].alb;
                                        c = {a.x * l.x * 2.2f * sd, a.y * l.y * 2.2f * sd,
                                             a.z * l.z * 2.2f * sd};
                                        if (backface(t, d) && !(shs[t.sh].c & 0)) c = c;
                                        if (fog > 0) {
                                            float q = min(1.f, h.t / fog);
                                            c = c * (1 - q) + fc * q;
                                        }
                                    }
                                }
                                col = col + c * .25f;
                            }
                            auto g = [](float a) {
                                return (unsigned char)(255 * min(1.f, powf(max(0.f, a), 1 / 1.5f)));
                            };
                            unsigned char* o = &out[(y * W + x) * 3];
                            o[0] = g(col.x);
                            o[1] = g(col.y);
                            o[2] = g(col.z);
                        }
                });
            for (auto& t : th) t.join();
            if (nf == 1) fprintf(o, "P6 %d %d 255\n", W, H);
            fwrite(out.data(), 1, out.size(), o);
        }
        fclose(o);
        return 0;
    }
    if (!strcmp(v[2], "behind")) {
        V a{(float)atof(v[4]), (float)atof(v[5]), (float)atof(v[6])},
            b{(float)atof(v[7]), (float)atof(v[8]), (float)atof(v[9])};
        float m = 0;
        for (int i = 0; i <= 8; i++) m = max(m, behind(a + (b - a) * (i / 8.f), atof(v[10]), atof(v[11])));
        printf("behind=%.1f%%\n", m * 100);
        return 0;
    }
    if (!strcmp(v[2], "top")) {
        V p{(float)atof(v[4]), (float)atof(v[5]), (float)atof(v[6])};
        Hit h = cast(p, {0, 0, -1});
        printf("z=%.0f %s\n", p.z - h.t, h.tri < 0 ? "none" : shs[T[h.tri].sh].n.c_str());
        return 0;
    }
    if (!strcmp(v[2], "pair")) {
        V t[2];
        float tol = atof(v[6]);
        for (int i = 0; i < 2; i++) sscanf(v[4 + i], "%f,%f,%f", &t[i].x, &t[i].y, &t[i].z);
        V mid = (t[0] + t[1]) * .5f;
        float sep = len(t[0] - t[1]);
        struct R {
            float s;
            V a, b;
            float pi, ya;
            float d0, d1, x0, x1;
        };
        vector<R> rs[4];
        vector<thread> th;
        for (int q = 0; q < 4; q++)
            th.emplace_back([&, q] {
                unsigned s = 99 + q * 77;
                auto rnd = [&] {
                    s = s * 1664525u + 1013904223u;
                    return ((s >> 8) & 0xffffff) / 16777216.f;
                };
                for (int it = 0; it < 60000; it++) {
                    float an = rnd() * 6.2832f, d = 300 + rnd() * (sep * 1.1f + 900);
                    V p = mid + V{cosf(an) * d, sinf(an) * d, 60 + rnd() * 900};
                    float d0 = len(t[0] - p), d1 = len(t[1] - p);
                    if (d0 < 350 || d1 < 350) continue;
                    auto sees = [&](V x) {
                        for (int i = 0; i < 2; i++) {
                            V e = t[i] - x;
                            float l = len(e);
                            if (cast(x, e * (1 / l), l - tol).tri >= 0) return false;
                        }
                        return true;
                    };
                    if (!sees(p)) continue;
                    V u0 = norm(t[0] - p), u1 = norm(t[1] - p), m = norm(u0 + u1);
                    float ya = atan2f(m.y, m.x) * 57.2958f, pi = -asinf(m.z) * 57.2958f - 5;
                    if (pi > 32) continue;
                    V f, r, u;
                    axes(pi, ya, f, r, u);
                    float k = tanf(40 * M_PI / 180);
                    float x0 = dot(u0, r) / dot(u0, f) / k, x1 = dot(u1, r) / dot(u1, f) / k;
                    if (dot(u0, f) < .3 || dot(u1, f) < .3 || fabsf(x0) > .72f || fabsf(x1) > .72f ||
                        fabsf(x0 - x1) < .3f)
                        continue;
                    V a = p - r * 120, b = p + r * 120;
                    bool ok = true;
                    for (int i = 0; i <= 6 && ok; i++) {
                        V x = a + (b - a) * (i / 6.f);
                        if (!clearAt(x, 40) || !sees(x)) ok = false;
                    }
                    if (!ok) continue;
                    int nr = 0;
                    for (int y = 0; y < 12; y++)
                        for (int x = 0; x < 20; x++) {
                            V dd = norm(f + r * (((x + .5f) / 20 * 2 - 1) * k) +
                                        u * ((1 - (y + .5f) / 12 * 2) * k * .75f));
                            if (cast(p, dd).t < 250) nr++;
                        }
                    if (nr > 30) continue;
                    float sc = -max(d0, d1) / 500 - fabsf(d0 - d1) / 1500 - nr / 25.f +
                               min(.6f, fabsf(x0 - x1)) - pi / 60;
                    rs[q].push_back({sc, a, b, pi, ya, d0, d1, x0, x1});
                }
            });
        for (auto& x : th) x.join();
        vector<R> A;
        for (auto& x : rs) A.insert(A.end(), x.begin(), x.end());
        sort(A.begin(), A.end(), [](const R& a, const R& b) { return a.s > b.s; });
        printf("found %zu\n", A.size());
        vector<R> K;
        for (auto& x : A) {
            bool dup = false;
            for (auto& y : K)
                if (len(y.a - x.a) < 350) dup = true;
            if (dup) continue;
            K.push_back(x);
            printf("%.2f %.0f %.0f %.0f  %.0f %.0f %.0f  %.1f %.1f d=%.0f/%.0f x=%.2f/%.2f\n", x.s, x.a.x,
                   x.a.y, x.a.z, x.b.x, x.b.y, x.b.z, x.pi, x.ya, x.d0, x.d1, x.x0, x.x1);
            if (K.size() >= 6) break;
        }
        return 0;
    }
    // scan
    CULL = true;
    vector<V> tg;
    for (int i = 4; i < c; i++) {
        V o;
        sscanf(v[i], "%f,%f,%f", &o.x, &o.y, &o.z);
        tg.push_back(o);
    }
    vector<V> sp;
    for (auto& e : E)
        if (e["classname"].find("info_player") == 0 || e["classname"].find("info_pathnode") == 0)
            sp.push_back(vec(e["origin"]));
    V lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
    for (V p : sp) {
        lo = {min(lo.x, p.x), min(lo.y, p.y), min(lo.z, p.z)};
        hi = {max(hi.x, p.x), max(hi.y, p.y), max(hi.z, p.z)};
    }
    if (tg.size()) {
        for (V p : tg) {
            lo = {min(lo.x, p.x), min(lo.y, p.y), min(lo.z, p.z)};
            hi = {max(hi.x, p.x), max(hi.y, p.y), max(hi.z, p.z)};
        }
    }
    printf("info tris=%zu terrain=%d statics=%zu spawns=%zu box %.0f %.0f %.0f / %.0f %.0f %.0f\n", T.size(),
           nt, sms.size(), sp.size(), lo.x, lo.y, lo.z, hi.x, hi.y, hi.z);
    struct C {
        char k;
        float s;
        V a, b;
        float pi, ya;
        float sky, nearf, med, back;
        int tgt;
    };
    vector<C> R;
    mutex* mm = nullptr;
    (void)mm;
    vector<C> loc[4];
    vector<thread> th;
    const int NP = 5000;
    for (int q = 0; q < 4; q++)
        th.emplace_back([&, q] {
            CULL = true;
            unsigned s = 1234 + q * 77;
            auto rnd = [&] {
                s = s * 1664525u + 1013904223u;
                return ((s >> 8) & 0xffffff) / 16777216.f;
            };
            for (int it = 0; it < NP / 4; it++) {
                int ti = -1;
                V p;
                if (tg.size() && (it & 1)) {
                    ti = (it / 2) % tg.size();
                    float a = rnd() * 6.2832f, d = 250 + rnd() * 1100;
                    p = tg[ti] + V{cosf(a) * d, sinf(a) * d, 20 + rnd() * 420};
                } else {
                    if (sp.empty()) continue;
                    V b = sp[(int)(rnd() * sp.size())];
                    p = b + V{(rnd() - .5f) * 1400, (rnd() - .5f) * 1400, 30 + rnd() * 650};
                }
                if (!clearAt(p, 48)) continue;
                for (int yi = 0; yi < (ti >= 0 ? 1 : 12); yi++) {
                    float ya, pi;
                    V look;
                    if (ti >= 0) {
                        look = tg[ti] + V{0, 0, 30};
                        V d = look - p;
                        ya = atan2f(d.y, d.x) * 57.2958f;
                        pi = -atan2f(d.z, hypotf(d.x, d.y)) * 57.2958f;
                        if (pi > 45) continue;
                    } else {
                        ya = yi * 30 + rnd() * 30;
                        pi = 2 + rnd() * 16;
                    }
                    V f, r, u;
                    axes(pi, ya, f, r, u);
                    // lateral dolly of 240 units centred on p; the look direction is kept
                    V a = p - r * 120, b = p + r * 120;
                    bool ok = true;
                    for (int i = 0; i <= 8 && ok; i++) {
                        V x = a + (b - a) * (i / 8.f);
                        if (i != 4 && !clearAt(x, 32)) ok = false;
                        if (ok && ti >= 0) {
                            V d = look - x;
                            float l = len(d);
                            if (cast(x, d * (1 / l), l - 24).tri >= 0) ok = false;
                        }
                    }
                    if (!ok) continue;
                    if (behind(a, pi, ya) > .01f || behind(b, pi, ya) > .01f) continue;
                    struct Ev {
                        float sc, sky, nf, med;
                        bool ok;
                    };
                    auto eval = [&](V p) {
                        Ev e{-9, 0, 0, 0, false};
                        int sk = 0, nr = 0, hole = 0, tot = 0;
                        vector<float> dep;
                        map<int, int> mat;
                        map<int, int> tr;
                        int bins[8] = {0};
                        float k = tanf(40 * M_PI / 180);
                        for (int y = 0; y < 12; y++)
                            for (int x = 0; x < 20; x++) {
                                float sx = ((x + .5f) / 20 * 2 - 1) * k,
                                      sy = (1 - (y + .5f) / 12 * 2) * k * .5625f;
                                V d = norm(f + r * sx + u * sy);
                                Hit h = cast(p, d);
                                tot++;
                                if (h.tri < 0) {
                                    hole++;
                                    continue;
                                }
                                Tri& t = T[h.tri];
                                if (t.sky || (fog > 0 && h.t > fog * .85f)) {
                                    sk++;
                                    continue;
                                }
                                if (h.t < 260) nr++;
                                dep.push_back(h.t);
                                mat[t.sh]++;
                                tr[h.tri]++;
                                int bi = (int)(log2f(max(64.f, h.t) / 64) * 1.f);
                                bins[min(7, bi)]++;
                            }
                        if (dep.size() < 60 || hole > 1) return e;
                        for (auto& m : tr)
                            if (m.second > 48 && T[m.first].a.n.z < .5f)
                                return e;  // one big flat face fills the frame
                        sort(dep.begin(), dep.end());
                        float med = dep[dep.size() / 2], n = dep.size(), ent = 0, me = 0;
                        for (int i = 0; i < 8; i++)
                            if (bins[i]) {
                                float q = bins[i] / n;
                                ent -= q * logf(q);
                            }
                        for (auto& m : mat) {
                            float q = m.second / n;
                            me -= q * logf(q);
                        }
                        float skf = sk / (float)tot, nf = nr / (float)tot;
                        if (nf > (ti >= 0 ? .3f : .08f)) return e;
                        float sc = ent * 1.3f + me * .7f - 3 * fabsf(skf - .2f) - 4 * nf -
                                   fabsf(log2f(med / 900)) * .45f;
                        if (ti >= 0) sc = ent + me * .5f - 4 * nf - 1.2f * fabsf(log2f(len(look - p) / 550));
                        return Ev{sc, skf, nf, med, true};
                    };
                    Ev m = eval(p);
                    if (!m.ok || (ti < 0 && m.sc < 2.2f)) continue;
                    Ev ea = eval(a);
                    if (!ea.ok) continue;
                    Ev eb = eval(b);
                    if (!eb.ok) continue;
                    float sc = min({m.sc, ea.sc, eb.sc}), skf = m.sky, nf = max(ea.nf, eb.nf), med = m.med;
                    loc[q].push_back({ti >= 0 ? 'T' : 'S', sc, a, b, pi, ya, skf, nf, med, 0.f, ti});
                }
            }
        });
    for (auto& t : th) t.join();
    for (auto& l : loc) R.insert(R.end(), l.begin(), l.end());
    sort(R.begin(), R.end(), [](const C& a, const C& b) { return a.s > b.s; });
    int cnt[8] = {0};
    printf("found S=%zu T=%zu\n", (size_t)count_if(R.begin(), R.end(), [](C& x) { return x.k == 'S'; }),
           (size_t)count_if(R.begin(), R.end(), [](C& x) { return x.k == 'T'; }));
    vector<C> K;
    for (auto& x : R) {
        int g = x.k == 'S' ? 0 : 1 + x.tgt;
        int lim = x.k == 'S' ? 4 : 2;
        if (g > 7 || cnt[g] >= lim * 3) continue;
        bool dup = false;
        for (auto& y : K)
            if (y.k == x.k && y.tgt == x.tgt && len(y.a - x.a) < 700 &&
                fabsf(remainderf(y.ya - x.ya, 360)) < 70)
                dup = true;
        if (dup) continue;
        K.push_back(x);
        cnt[g]++;
        printf("%c %d %.2f %.0f %.0f %.0f %.0f %.0f %.0f %.1f %.1f sky=%.2f near=%.2f med=%.0f\n", x.k, x.tgt,
               x.s, x.a.x, x.a.y, x.a.z, x.b.x, x.b.y, x.b.z, x.pi, x.ya, x.sky, x.nearf, x.med);
    }
}
