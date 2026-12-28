#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/FrameClock.hpp>
#include <array>
#include <algorithm>
#include <stdio.h>

#if WAVE_MEASURE
extern "C" void beginMeasure();
extern "C" void frameDone();
#endif

// Fixed-camera version of AlphaDemo's ocean. Keep the spatial phase, time
// frequencies, amplitudes, camera and three palettes from waves.slang.
namespace Ocean {
using namespace Alpha::Engine;
using Point = DrawCommand::Point;
using Texel = DrawCommand::TriangleUV::Texel;
constexpr int maxColumns = 16, maxRows = 16;
constexpr double tau = 6.283185307179586;
constexpr int nearest(double x) { return int(x + (x >= 0 ? 0.5 : -0.5)); }
constexpr unsigned phase(double radians) { return unsigned(nearest(radians * 1024 / tau)) & 1023; }

struct Sample {
    short elevation, gradientX, gradientZ;
};
constexpr auto waves = [] consteval {
    std::array<std::array<Sample, 1024>, 3> result{};
    constexpr double weights[] = {.135, .078, .036};
    constexpr double kx[] = {.82, -1.76, 2.68}, kz[] = {1.65, 2.24, 3.30};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 1024; ++j) {
            double a = j * tau / 1024, w = weights[i] * 4096;
            result[i][j] = {short(nearest(w * __builtin_sin(a))), short(nearest(w * kx[i] * __builtin_cos(a))),
                            short(nearest(w * kz[i] * __builtin_cos(a)))};
        }
    }
    return result;
}();

struct Anchor {
    short x, y, rise, halfX, halfZ;
    unsigned short a, b, c;
};

// Intersect the camera rays with y=0 once. Rise is the local projection
// derivative in pixels per unit of wave height.
template<int columns, int rows>
constexpr auto anchors = [] consteval {
    static_assert(columns > 0 && columns <= maxColumns && rows > 0 && rows <= maxRows);
    std::array<Anchor, (columns+1)*(rows+1)> grid{};
    constexpr double sine = __builtin_sin(31*tau/360), cosine = __builtin_cos(31*tau/360);
    constexpr double f = 120 / __builtin_tan(23.5*tau/360);
    for (int j = 0; j <= rows; ++j) {
        double t = double(j) / rows;
        int sy = nearest(-7 + 283 * (t * .44 + t * t * .56));
        double ray = (sy - 120) / f;
        double depth = 2.4 * (cosine - ray*sine) / (sine + ray*cosine);
        double forward = cosine*depth + 2.4*sine;
        for (int i = 0; i <= columns; ++i) {
            int sx = nearest(-10. + 340. * i / columns);
            double x = (sx - 160) * forward / f;
            double u = __builtin_sin(.58 * depth + .36 * x), v = __builtin_cos(.65 * x - .32 * depth);
            double distance = __builtin_sqrt(2.4*2.4 + x*x + depth*depth);
            double h = 2.4 / distance + .204;
            grid[j*(columns+1)+i] = {short(sx), short(sy), short(nearest(64 * f * depth / (forward * forward))),
                short(nearest((-x/distance - .117) * 4096 / h)), short(nearest((depth/distance - .972) * 4096 / h)),
                (unsigned short)phase(.82*x - 1.65*depth + u), (unsigned short)phase(-1.76*x - 2.24*depth + v),
                (unsigned short)phase(2.68*x - 3.3*depth + u - v)};
        }
    }
    return grid;
}();

struct Grid { int columns, rows; const Anchor* data; };
template<int C, int R>
constexpr Grid grid{C, R, anchors<C,R>.data()};
constexpr Grid quality[] = {grid<16,16>, grid<12,10>, grid<8,8>};
static_assert(WAVE_PROFILE >= 0 && WAVE_PROFILE < std::size(quality));

// PS1 interpolates texture coordinates. One axis is crest brightness,
// the other measures distance from the specular half-vector.
constexpr int shades = 128, shine = 64;
alignas(4) std::uint16_t colors[shine * shades];
constexpr int palettes[][3][3]{
    {{2,14,46},{2,87,133},{36,240,217}},
    {{14,2,36},{97,31,173},{250,128,245}},
    {{38,5,11},{191,36,10},{255,184,69}}
};
void makePalette(unsigned scheme) {
    auto& p = palettes[scheme];
    for (int y=0; y<shine; ++y) for (int x=0; x<shades; ++x) {
        const int a = std::min(128, (x*5)>>2), b = (x*x*106)>>14;
        const int light = std::max(0, y-18);
        const int core = std::max(0, y-49);
        auto channel = [&](int k, int sun, int hot) {
            int sea = p[0][k] + ((a*(p[1][k]-p[0][k]))>>7);
            sea += (b*(p[2][k]-sea))>>7;
            return unsigned(std::min(255, sea + ((light*light*sun)>>11) + ((core*core*hot)>>7)));
        };
        colors[y*shades+x] = pixel(channel(0,140,255)<<16 | channel(1,86,236)<<8 | channel(2,30,173));
    }
}
struct Vertex { Point point; Texel uv; };
struct Surface {
    unsigned phaseA{}, phaseB{}, phaseC{}, scheme{}, revision=1;
    int amplitude = 16;
    bool paused{};
    unsigned detail = WAVE_PROFILE;
    void update(GameDevice& runtime, float seconds) {
        auto keys = runtime.input();
        if (keys.down(GameButton::Triangle)) detail = (detail + 1) % std::size(quality);
        if (keys.down(GameButton::Select)) {
            auto settings = runtime.settings();
            if (!settings.setMaxFps(settings.maxFps() ? 0 : 60)) printf("Cannot change frame limit\n");
        }
        if (keys.down(GameButton::Start)) paused = !paused;
        if (keys.down(GameButton::Cross)) {
            scheme = (scheme+1)%3;
            makePalette(scheme);
            ++revision;
        }
        if (keys.down(GameButton::Up)) amplitude = std::min(20,amplitude+2);
        if (keys.down(GameButton::Down)) amplitude = std::max(0,amplitude-2);
        if (paused) return;
        // Use fixed-point phase increments even with the frame limiter off.
        const unsigned elapsed = unsigned(seconds * 65536.f + .5f);
        constexpr auto step = [](double f) { return unsigned(nearest(f * 65536. / tau)); };
        phaseA += step(1.72) * elapsed;
        phaseB += step(2.34) * elapsed;
        phaseC += step(2.96) * elapsed;
    }
    [[gnu::always_inline]] inline Vertex project(const Anchor& anchor) const {
        auto a = waves[0][(anchor.a-(phaseA>>22))&1023];
        auto b = waves[1][(anchor.b-(phaseB>>22))&1023];
        auto c = waves[2][(anchor.c-(phaseC>>22))&1023];
        int y = ((a.elevation+b.elevation+c.elevation)*amplitude)>>4;
        int nx = -((a.gradientX+b.gradientX+c.gradientX)*amplitude>>4);
        int nz = -((a.gradientZ+b.gradientZ+c.gradientZ)*amplitude>>4);
        int height = anchor.y - ((y*anchor.rise + 131072)>>18);
        int crest = std::clamp(((y*32 + nz*6 - nx*3)>>8)+50,0,127);
        int dx = (nx-anchor.halfX)>>5, dz = (nz-anchor.halfZ)>>5;
        int spec = std::max(0,63-((dx*dx+dz*dz)>>4));
        return {{anchor.x,short(height)},{static_cast<unsigned char>(crest),static_cast<unsigned char>(spec)}};
    }
    std::array<DrawCommand,2*maxRows*maxColumns> triangles{};
    Surface() {
        for (auto& tri : triangles) {
            tri.color = 0xffffff;
            tri.w = shades;
            tri.h = shine;
            tri.mapping.mapped = true;
        }
    }
    [[gnu::noinline]] RenderFrame draw() {
        auto [columns,rows,source] = quality[detail];
        Vertex lines[2][maxColumns+1];
        auto* next = triangles.data();
        const auto emit = [&](const Vertex& a,const Vertex& b,const Vertex& c) {
            auto& tri = *next++;
            tri.points[0]=a.point; tri.points[1]=b.point; tri.points[2]=tri.points[3]=c.point;
            tri.mapping.corners[0]=a.uv; tri.mapping.corners[1]=b.uv; tri.mapping.corners[2]=c.uv;
        };
        for (int j=0;j<=rows;++j) {
            auto& current = lines[j&1];
            auto& last = lines[1-(j&1)];
            for (int i=0;i<=columns;++i) current[i]=project(*source++);
            if (!j) continue;
            for (int i=0;i<columns;++i) {
                emit(last[i],last[i+1],current[i+1]);
                emit(last[i],current[i+1],current[i]);
            }
        }
        return {{colors,shades,shine,revision},triangles.data(),unsigned(next - triangles.data())};
    }
};
}
int Alpha::Engine::runGame(GameDevice& runtime) {
    static Ocean::Surface ocean;
    Ocean::makePalette(0);
#if WAVE_MEASURE
    beginMeasure();
#endif
    FrameClock clock;
    while (!runtime.shouldQuit()) {
        const float dt = clock.tick();
        ocean.update(runtime, dt);
        if (!runtime.tick(dt,ocean.draw())) { printf("Wave tick failed\n"); return 1; }
#if WAVE_MEASURE
        frameDone();
#endif
    }
    return 0;
}
