// =============================================================================
//  圣诞树.cpp  ——  控制台动画圣诞树（C++20）
//
//  画面：夜空 + 星星 + 三层树冠 + 螺旋彩灯 + 树顶星光 + 飘雪 + 树下礼物
//  用法：直接在 Visual Studio 里按 F5 运行；也可以 cl /std:c++20 圣诞树.cpp
//
//  操作：空格 = 暂停 / 继续    Q 或 Esc = 退出
//
//  说明：画布按控制台窗口大小自动缩放，把窗口拉大一点效果更好。
//        需要终端支持 UTF-8 和 ANSI 转义序列（Win10 以上自带控制台即可）。
// =============================================================================

#ifdef _MSC_VER
#  pragma execution_character_set("utf-8")   // 保证字符串以 UTF-8 写进程序
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <csignal>
#include <random>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  include <conio.h>
#else
#  include <sys/select.h>
#  include <termios.h>
#  include <unistd.h>
#endif

// =============================================================================
//  一、基础类型
// =============================================================================

struct RGB {
    unsigned char r = 0, g = 0, b = 0;
};

inline bool operator==(const RGB& a, const RGB& b) {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}
inline bool operator!=(const RGB& a, const RGB& b) { return !(a == b); }

constexpr RGB kBlack{0, 0, 0};

// 浮点 -> 0..255
inline unsigned char toByte(float v) {
    if (v <= 0.0f)   return 0;
    if (v >= 255.0f) return 255;
    return static_cast<unsigned char>(v + 0.5f);
}

// 按系数调暗 / 调亮
inline RGB shade(const RGB& c, float k) {
    return RGB{toByte(c.r * k), toByte(c.g * k), toByte(c.b * k)};
}

// 两色线性插值（t 取 0..1）
inline RGB mix(const RGB& a, const RGB& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return RGB{toByte(a.r + (b.r - a.r) * t),
               toByte(a.g + (b.g - a.g) * t),
               toByte(a.b + (b.b - a.b) * t)};
}

// HSV -> RGB（h 为 0..1 的色相，画彩虹字用）
inline RGB hsv(float h, float s, float v) {
    h -= std::floor(h);
    float f    = h * 6.0f;
    int   i    = static_cast<int>(f) % 6;
    float frac = f - std::floor(f);
    float p = v * (1.0f - s);
    float q = v * (1.0f - frac * s);
    float t = v * (1.0f - (1.0f - frac) * s);

    switch (i) {
        case 0: return RGB{toByte(v * 255), toByte(t * 255), toByte(p * 255)};
        case 1: return RGB{toByte(q * 255), toByte(v * 255), toByte(p * 255)};
        case 2: return RGB{toByte(p * 255), toByte(v * 255), toByte(t * 255)};
        case 3: return RGB{toByte(p * 255), toByte(q * 255), toByte(v * 255)};
        case 4: return RGB{toByte(t * 255), toByte(p * 255), toByte(v * 255)};
        default: return RGB{toByte(v * 255), toByte(p * 255), toByte(q * 255)};
    }
}

// =============================================================================
//  二、画布：一列是 1 个像素，一行字符是 上下 2 个像素（用 "▀" 字符拼）
//     这样每个像素是方的，树的比例才不会变形。
// =============================================================================

inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// 伪随机数：同样的 (x,y) 永远得到同一个值，用来做枝桠纹理
inline float hash2(int x, int y) {
    std::uint32_t h = static_cast<std::uint32_t>(x) * 374761393u
                    + static_cast<std::uint32_t>(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return static_cast<float>(h & 0xFFFFFFu) / static_cast<float>(0xFFFFFFu);
}

struct Canvas {
    int  w = 0, h = 0;                 // 宽、高（像素）
    std::vector<RGB> px;
    std::vector<unsigned char> cover;  // 1 = 这个像素被画过（用于图层叠加）

    void reset(int W, int H) {
        w = W;
        h = H;
        px.assign(static_cast<size_t>(W) * H, kBlack);
        cover.assign(static_cast<size_t>(W) * H, 0);
    }

    bool inside(int x, int y) const {
        return x >= 0 && y >= 0 && x < w && y < h;
    }

    RGB&       at(int x, int y)       { return px[static_cast<size_t>(y) * w + x]; }
    const RGB& at(int x, int y) const { return px[static_cast<size_t>(y) * w + x]; }

    // 不透明地画一个像素
    void plot(int x, int y, const RGB& c) {
        if (!inside(x, y)) return;
        size_t i = static_cast<size_t>(y) * w + x;
        px[i]    = c;
        cover[i] = 1;
    }

    // 叠加发光（加色），用于彩灯、星光、雪花
    void glow(int x, int y, const RGB& c, float a) {
        if (!inside(x, y) || a <= 0.0f) return;
        RGB& p = at(x, y);
        p.r = toByte(p.r + c.r * a);
        p.g = toByte(p.g + c.g * a);
        p.b = toByte(p.b + c.b * a);
    }
};

// =============================================================================
//  三、场景里的各种元素
// =============================================================================

struct Tier { float y0, y1, h0, h1; };          // 一层树冠：上/下边的 y 与半宽
struct Bulb { float x, y, phase, speed; RGB color; };   // 彩灯
struct Flake { float x, y, vy, phase, drift, bright; }; // 雪花
struct Spark { float x, y, phase; };                    // 背景小星星
struct Gift { float x, y; int w, h; RGB box, ribbon; }; // 礼物盒

struct Scene {
    int   W = 0;          // 画布宽（字符列数 = 像素列数）
    int   ROWS = 0;       // 画布高（字符行数）
    int   PH = 0;         // 像素高 = ROWS * 2
    float cx = 0;         // 中轴

    float groundY  = 0;   // 雪地起始
    float treeTop  = 0;   // 树尖
    float treeBase = 0;   // 树底
    float treeHalf = 0;   // 树底半宽
    float starY    = 0;   // 树顶星星的位置（留出光晕的余量，别被顶边切掉）

    std::array<Tier, 3> tiers{};
    Canvas sky;                       // 静态：夜空
    Canvas world;                     // 静态：树 / 树干 / 雪地 / 礼物

    std::vector<Bulb>  bulbs;         // 树上的彩灯
    std::vector<Bulb>  garland;       // 螺旋灯串
    std::vector<Flake> snowBack;      // 远处的雪（在树后面）
    std::vector<Flake> snowFront;     // 近处的雪（在树前面）
    std::vector<Spark> stars;         // 背景星星
    std::vector<Gift>  gifts;
};

// -----------------------------------------------------------------------------
//  树冠几何：判断像素在不在树上，并给出所在层的半宽
// -----------------------------------------------------------------------------
static bool treeAt(const Scene& sc, float x, float y, float& outHalf) {
    bool  hit  = false;
    float best = 0.0f;
    for (int i = 0; i < 3; ++i) {
        const Tier& t = sc.tiers[i];
        if (y < t.y0 || y > t.y1) continue;

        float k    = (y - t.y0) / std::max(1.0f, t.y1 - t.y0);
        float half = t.h0 + (t.h1 - t.h0) * std::pow(k, 0.85f);
        half += 1.0f * std::sin(y * 1.7f + i * 2.1f);   // 枝桠的起伏

        if (std::fabs(x - sc.cx) <= half) {
            hit  = true;
            best = std::max(best, half);
        }
    }
    outHalf = best;
    return hit;
}

// -----------------------------------------------------------------------------
//  画一个礼物盒
// -----------------------------------------------------------------------------
static void drawGift(Canvas& cv, const Gift& g) {
    const int x0 = static_cast<int>(g.x);
    const int y0 = static_cast<int>(g.y);

    // 盒子下方的一小片阴影
    for (int x = x0 - 1; x <= x0 + g.w; ++x)
        for (int y = y0 + g.h; y <= y0 + g.h + 1; ++y)
            if (cv.inside(x, y)) cv.plot(x, y, shade(cv.at(x, y), 0.55f));

    // 盒身（左边亮、右边暗，做出立体感）
    for (int yy = 0; yy < g.h; ++yy) {
        for (int xx = 0; xx < g.w; ++xx) {
            float k = 1.05f - 0.45f * (static_cast<float>(xx) / g.w);
            RGB   c = shade(g.box, k);
            if (yy == 0)                       c = shade(c, 1.25f);  // 顶面
            if (yy == g.h - 1)                 c = shade(c, 0.62f);  // 底面
            cv.plot(x0 + xx, y0 + yy, c);
        }
    }
    // 竖向缎带
    int rb = std::max(1, g.w / 3);
    for (int yy = 0; yy < g.h; ++yy)
        for (int xx = rb; xx < rb + 2 && xx < g.w; ++xx)
            cv.plot(x0 + xx, y0 + yy, shade(g.ribbon, yy == 0 ? 1.15f : 1.0f));
    // 横向缎带
    int rbY = std::max(1, g.h / 2);
    for (int xx = 0; xx < g.w; ++xx)
        cv.plot(x0 + xx, y0 + rbY, g.ribbon);

    // 蝴蝶结：两个小圆
    for (int d = 0; d < 3; ++d) {
        cv.plot(x0 + rb - 1 - d, y0 - 2 + (d > 1 ? 1 : 0), shade(g.ribbon, 1.1f));
        cv.plot(x0 + rb + 2 + d, y0 - 2 + (d > 1 ? 1 : 0), shade(g.ribbon, 1.1f));
    }
    cv.plot(x0 + rb, y0 - 2, shade(g.ribbon, 1.25f));
}

// 这个点是不是压在礼物盒上（灯不要挂到盒子上，否则会像浮在半空）
static bool onGift(const Scene& sc, float x, float y) {
    for (const Gift& g : sc.gifts) {
        if (x >= g.x - 1.0f && x <= g.x + static_cast<float>(g.w) + 1.0f &&
            y >= g.y - 3.0f && y <= g.y + static_cast<float>(g.h) + 1.0f)
            return true;
    }
    return false;
}

// -----------------------------------------------------------------------------
//  搭建静态场景
// -----------------------------------------------------------------------------
static void buildScene(Scene& sc, int cols, int rows, std::mt19937& rng) {
    sc.W    = std::min(std::max(cols - 2, 40), 120);
    sc.ROWS = std::max(rows - 1, 12);
    sc.PH   = sc.ROWS * 2;

    const int W  = sc.W;
    const int PH = sc.PH;
    sc.cx = W * 0.5f;

    sc.groundY  = PH * 0.870f;
    sc.treeTop  = PH * 0.180f;
    sc.treeBase = sc.groundY - 1.5f;      // 树底正好落在雪线附近，被雪一盖就没有生硬的平切边
    sc.treeHalf = std::min(W * 0.30f, (sc.treeBase - sc.treeTop) * 0.62f);
    sc.starY    = std::max(sc.treeTop - 4.0f, 6.5f);

    const float th = std::max(6.0f, sc.treeBase - sc.treeTop);
    // 数量跟着画布走：树大树小，灯的密度看起来才一样
    const float treeArea = sc.treeHalf * th;
    const int   nBulb    = std::clamp(static_cast<int>(treeArea * 0.045f), 16, 54);
    const int   nGarland = std::clamp(static_cast<int>(treeArea * 0.115f), 44, 140);
    const int   nSnowF   = std::clamp(static_cast<int>(W * PH / 155), 24, 50);
    const int   nSnowB   = std::clamp(static_cast<int>(W * PH / 68),  50, 110);
    const int   nStar    = std::clamp(static_cast<int>(W * PH / 92),  40, 80);
    const float yLights  = sc.groundY - 1.5f;   // 灯最低只挂到雪面上沿
    sc.tiers[0] = {sc.treeTop,              sc.treeTop + 0.46f * th, sc.treeHalf * 0.03f, sc.treeHalf * 0.42f};
    sc.tiers[1] = {sc.treeTop + 0.30f * th, sc.treeTop + 0.78f * th, sc.treeHalf * 0.06f, sc.treeHalf * 0.74f};
    sc.tiers[2] = {sc.treeTop + 0.57f * th, sc.treeBase,             sc.treeHalf * 0.10f, sc.treeHalf * 1.00f};

    auto uni = [&]() { return std::uniform_real_distribution<float>(0.0f, 1.0f)(rng); };

    // ---------------- 夜空 ----------------
    sc.sky.reset(W, PH);
    for (int y = 0; y < PH; ++y) {
        float k = static_cast<float>(y) / PH;
        RGB   c = mix(RGB{3, 5, 16}, RGB{10, 14, 34}, std::pow(k, 0.8f));
        for (int x = 0; x < W; ++x) sc.sky.plot(x, y, c);
    }

    // 树顶星星周围的一团暖光
    const float starX = sc.cx, starY = sc.starY;
    for (int y = 0; y < PH; ++y) {
        for (int x = 0; x < W; ++x) {
            float dx = x - starX, dy = (y - starY) * 1.15f;
            float d  = std::sqrt(dx * dx + dy * dy);
            if (d < 26.0f) {
                float a = std::exp(-d * 0.13f) * 0.20f;
                sc.sky.glow(x, y, RGB{255, 210, 120}, a);
            }
        }
    }

    // ---------------- 树冠 ----------------
    sc.world.reset(W, PH);
    for (int y = 0; y < PH; ++y) {
        for (int x = 0; x < W; ++x) {
            float half = 0.0f;
            if (!treeAt(sc, static_cast<float>(x), static_cast<float>(y), half)) continue;

            float d = std::fabs(x - sc.cx) / std::max(1.0f, half);      // 0 中心 .. 1 边缘
            if (d > 0.90f + 0.10f * hash2(x, y)) continue;              // 边缘打碎成针状

            float round_ = std::sqrt(std::max(0.0f, 1.0f - d * d));     // 圆的明暗
            float vNorm  = (y - sc.treeTop) / std::max(1.0f, th);
            float k = (0.32f + 0.68f * round_) * (1.06f - 0.34f * vNorm);
            k *= 0.82f + 0.36f * hash2(x * 3, y * 7);                   // 针叶纹理
            k = clampf(k, 0.0f, 1.0f);

            sc.world.plot(x, y, mix(RGB{5, 32, 18}, RGB{96, 204, 104}, k));
        }
    }

    // ---------------- 树干 ----------------
    {
        int tw = std::max(2, static_cast<int>(sc.treeHalf * 0.11f));
        for (int y = static_cast<int>(sc.treeBase) - 2; y <= static_cast<int>(sc.groundY) + 3; ++y) {
            for (int dx = -tw; dx <= tw; ++dx) {
                float k = 1.0f - 0.35f * std::fabs(static_cast<float>(dx) / tw);
                sc.world.plot(static_cast<int>(sc.cx) + dx, y, mix(RGB{52, 32, 18}, RGB{122, 80, 46}, k));
            }
        }
    }

    // ---------------- 地面积雪 ----------------
    for (int x = 0; x < W; ++x) {
        float wave = 1.8f * std::sin(x * 0.07f) + 1.2f * std::sin(x * 0.023f + 1.3f);
        int   top  = static_cast<int>(sc.groundY + wave);
        // 两侧离树越远越暗，避免一大条纯白压住画面
        float edge = std::fabs(x - sc.cx) / std::max(1.0f, W * 0.5f);
        for (int y = std::max(0, top - 1); y < PH; ++y) {
            float depth = static_cast<float>(y - top) / std::max(1.0f, static_cast<float>(PH - top));
            RGB   c     = mix(RGB{196, 214, 242}, RGB{58, 76, 126}, std::min(1.0f, depth * 0.75f + edge * 0.35f));
            c = shade(c, 0.93f + 0.14f * hash2(x, y));
            if (y == top - 1) c = mix(c, RGB{250, 252, 255}, 0.40f);    // 雪面高光
            sc.world.plot(x, y, c);
        }
    }

    // 树底彩灯洒在雪地上的一小片暖光
    for (int y = static_cast<int>(sc.groundY) - 3; y < PH; ++y) {
        for (int x = 0; x < W; ++x) {
            float dx = (x - sc.cx) / (W * 0.26f);
            float dy = (y - sc.groundY) / 7.0f;
            float d2 = dx * dx + dy * dy;
            if (d2 < 1.0f) sc.world.glow(x, y, RGB{255, 206, 130}, (1.0f - d2) * 0.18f);
        }
    }

    // ---------------- 树下的礼物 ----------------
    sc.gifts.clear();
    {
        const float gy = sc.groundY + 1.0f;
        // 礼物盒的大小跟着树底宽度走，免得小窗口里盒子比树还大
        auto addGift = [&](float wx, float ratio, const RGB& box, const RGB& ribbon) {
            int gw = std::max(5, static_cast<int>(std::lround(sc.treeHalf * ratio)));
            int gh = std::max(4, static_cast<int>(std::lround(gw * 0.82f)));
            sc.gifts.push_back({wx, gy - static_cast<float>(gh), gw, gh, box, ribbon});
        };
        addGift(sc.cx - sc.treeHalf * 0.78f, 0.45f, RGB{196, 42, 58}, RGB{240, 198, 96});
        addGift(sc.cx + sc.treeHalf * 0.54f, 0.32f, RGB{44, 146, 138}, RGB{240, 240, 236});
        addGift(sc.cx + sc.treeHalf * 0.88f, 0.25f, RGB{118, 88, 196}, RGB{240, 198, 96});
        for (const Gift& g : sc.gifts) drawGift(sc.world, g);
    }

    // ---------------- 彩灯（撒在树冠上） ----------------
    sc.bulbs.clear();
    const RGB palette[] = {
        {255,  62,  62}, {255, 196,  64}, { 84, 208, 255},
        {255, 100, 214}, {255, 250, 230}, {255, 140,  44},
        {150, 255, 160}, {190, 150, 255},
    };
    constexpr int NP = static_cast<int>(sizeof(palette) / sizeof(palette[0]));

    for (int i = 0; i < nBulb * 2 && static_cast<int>(sc.bulbs.size()) < nBulb; ++i) {
        float y    = sc.treeTop + 3.0f + uni() * std::max(2.0f, yLights - sc.treeTop - 3.5f);
        float half = 0.0f;
        if (!treeAt(sc, sc.cx, y, half)) continue;
        float x = sc.cx + (uni() * 2.0f - 1.0f) * half * 0.88f;
        if (!treeAt(sc, x, y, half)) continue;
        if (onGift(sc, x, y)) continue;              // 别把灯挂到礼物盒上去
        sc.bulbs.push_back({x, y, uni() * 6.283f, 1.6f + uni() * 3.4f, palette[rng() % NP]});
    }

    // ---------------- 螺旋灯串：绕树一圈圈往上 ----------------
    sc.garland.clear();
    {
        const int   N    = nGarland;
        const float wrap = 5.5f;                       // 绕几圈
        for (int i = 0; i < N; ++i) {
            float u = static_cast<float>(i) / (N - 1);      // 0 底部 .. 1 顶部
            float y = yLights - u * std::max(4.0f, yLights - sc.treeTop - 2.0f);
            float half = 0.0f;
            if (!treeAt(sc, sc.cx, y, half)) continue;

            float ang = u * wrap * 6.283f;
            float s   = std::sin(ang);
            float x   = sc.cx + half * std::cos(ang) * 0.86f;
            if (s < -0.25f) continue;                     // 绕到背面去的就不画了
            if (!treeAt(sc, x, y, half)) continue;
            if (onGift(sc, x, y)) continue;

            float fade = 0.45f + 0.55f * (s * 0.5f + 0.5f);
            RGB   warm = mix(RGB{255, 150, 60}, RGB{255, 226, 150}, fade);
            sc.garland.push_back({x, y, uni() * 6.283f, 2.0f + uni() * 1.6f, shade(warm, 0.55f + 0.45f * fade)});
        }
    }

    // ---------------- 雪 ----------------
    sc.snowBack.clear();
    sc.snowFront.clear();
    for (int i = 0; i < nSnowB; ++i)
        sc.snowBack.push_back({uni() * W, uni() * PH, 4.0f + uni() * 6.0f, uni() * 6.283f, 0.5f + uni() * 1.5f, 0.30f + uni() * 0.25f});
    for (int i = 0; i < nSnowF; ++i)
        sc.snowFront.push_back({uni() * W, uni() * PH, 10.0f + uni() * 14.0f, uni() * 6.283f, 0.8f + uni() * 2.0f, 0.55f + uni() * 0.45f});

    // ---------------- 背景星星 ----------------
    sc.stars.clear();
    for (int i = 0; i < nStar; ++i)
        sc.stars.push_back({uni() * W, uni() * (sc.groundY - 4.0f), uni() * 6.283f});
}

// =============================================================================
//  四、每一帧的绘制
// =============================================================================

// 彩灯：一个亮点 + 周围一圈光晕，亮度按 sin 曲线呼吸
static void drawBulb(Canvas& cv, const Bulb& b, double t) {
    float k = 0.42f + 0.58f * (0.5f + 0.5f * static_cast<float>(std::sin(t * b.speed + b.phase)));
    int   x = static_cast<int>(std::lround(b.x));
    int   y = static_cast<int>(std::lround(b.y));

    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
            if (d > 2.2f) continue;
            float a = std::exp(-d * 1.6f) * 0.55f * k;
            cv.glow(x + dx, y + dy, b.color, a);
        }
    }
    // 灯芯偏白，看起来才像在发光
    cv.plot(x, y, mix(b.color, RGB{255, 255, 255}, 0.32f * k));
}

// 树顶的星星：光晕 + 十字光芒 + 斜向短芒
static void drawStar(Canvas& cv, float sx, float sy, double t) {
    float pulse = 0.80f + 0.20f * static_cast<float>(std::sin(t * 2.2));
    int   x0 = static_cast<int>(std::lround(sx));
    int   y0 = static_cast<int>(std::lround(sy));

    for (int dy = -6; dy <= 6; ++dy) {
        for (int dx = -6; dx <= 6; ++dx) {
            float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
            if (d > 6.0f) continue;
            cv.glow(x0 + dx, y0 + dy, RGB{255, 206, 110}, std::exp(-d * 0.62f) * 0.40f * pulse);
        }
    }

    for (int k = 1; k <= 8; ++k) {
        float a = 0.95f * std::pow(1.0f - k / 9.0f, 2.0f) * pulse;
        cv.glow(x0 + k, y0, RGB{255, 232, 160}, a);
        cv.glow(x0 - k, y0, RGB{255, 232, 160}, a);
        cv.glow(x0, y0 + k, RGB{255, 232, 160}, a * 0.85f);
        cv.glow(x0, y0 - k, RGB{255, 232, 160}, a * 0.85f);
    }
    for (int k = 1; k <= 5; ++k) {
        float a = 0.55f * std::pow(1.0f - k / 6.0f, 2.0f) * pulse;
        cv.glow(x0 + k, y0 + k, RGB{255, 220, 140}, a);
        cv.glow(x0 - k, y0 + k, RGB{255, 220, 140}, a);
        cv.glow(x0 + k, y0 - k, RGB{255, 220, 140}, a);
        cv.glow(x0 - k, y0 - k, RGB{255, 220, 140}, a);
    }
    cv.plot(x0, y0, RGB{255, 253, 240});
}

// 更新并画雪
static void drawSnow(Canvas& cv, std::vector<Flake>& flakes, std::mt19937& rng,
                     double t, double dt, float alpha, const RGB& color) {
    const float W = static_cast<float>(cv.w);
    const float H = static_cast<float>(cv.h);
    auto        uni = [&rng]() { return std::uniform_real_distribution<float>(0.0f, 1.0f)(rng); };

    for (Flake& f : flakes) {
        f.y += f.vy * static_cast<float>(dt);
        f.x += std::sin(static_cast<float>(t) * 0.9f + f.phase + f.y * 0.05f) * f.drift * static_cast<float>(dt);
        if (f.y > H) { f.y -= H; f.x = uni() * W; }
        if (f.x < 0.0f) f.x += W;
        if (f.x >= W)   f.x -= W;

        int x = static_cast<int>(f.x);
        int y = static_cast<int>(f.y);
        float a = alpha * f.bright;
        cv.glow(x, y, color, a);
        if (f.bright > 0.7f) {                       // 大片的雪花多画一点，看着更近
            cv.glow(x + 1, y, color, a * 0.45f);
            cv.glow(x, y + 1, color, a * 0.30f);
        }
    }
}

// 把一帧画到 frame 上
static void drawFrame(Canvas& frame, Scene& sc, std::mt19937& rng, double t, double dt) {
    frame = sc.sky;                                  // 1. 夜空

    for (const Spark& s : sc.stars) {                // 2. 背景星星
        float k = 0.25f + 0.75f * (0.5f + 0.5f * static_cast<float>(std::sin(t * 1.4 + s.phase)));
        frame.glow(static_cast<int>(s.x), static_cast<int>(s.y), RGB{200, 220, 255}, k * 0.55f);
    }

    drawSnow(frame, sc.snowBack, rng, t, dt, 0.55f, RGB{176, 200, 240});   // 3. 远处的雪

    for (size_t i = 0; i < frame.px.size(); ++i)      // 4. 树 / 地面 / 礼物
        if (sc.world.cover[i]) frame.px[i] = sc.world.px[i];

    for (const Bulb& b : sc.garland) drawBulb(frame, b, t);           // 5. 灯串
    for (const Bulb& b : sc.bulbs)   drawBulb(frame, b, t);           // 6. 彩灯
    drawStar(frame, sc.cx, sc.starY, t);                              // 7. 树顶星

    drawSnow(frame, sc.snowFront, rng, t, dt, 0.85f, RGB{225, 240, 255});  // 8. 近处的雪
}

// =============================================================================
//  五、编码成一屏 ANSI 文本
// =============================================================================

static void appendSGR(std::string& out, const RGB& fg, const RGB& bg, bool setFg, bool setBg) {
    char buf[64];
    if (setFg && setBg) {
        std::snprintf(buf, sizeof buf, "\033[38;2;%d;%d;%d;48;2;%d;%d;%dm",
                      fg.r, fg.g, fg.b, bg.r, bg.g, bg.b);
        out += buf;
    } else {
        std::snprintf(buf, sizeof buf, setFg ? "\033[38;2;%d;%d;%dm" : "\033[48;2;%d;%d;%dm",
                      setFg ? fg.r : bg.r, setFg ? fg.g : bg.g, setFg ? fg.b : bg.b);
        out += buf;
    }
}

// 把画布转成一整屏带颜色和光标的字符串；offsetX 是左边留白
static void encodeFrame(std::string& out, const Canvas& frame, int offsetX,
                        double t, bool paused, int cols) {
    out.clear();
    out.reserve(static_cast<size_t>(frame.w) * frame.h * 6 + 4096);

    RGB curFg{1, 2, 3}, curBg{3, 2, 1};   // 一个不可能出现的初始值

    for (int row = 0; row < frame.h / 2; ++row) {
        // 每次都显式定位光标：不换行就不会让终端滚动，画面才不闪
        out += "\033[";
        out += std::to_string(row + 1);
        out += ";";
        out += std::to_string(offsetX + 1);
        out += "H";

        for (int x = 0; x < frame.w; ++x) {
            RGB top = frame.at(x, row * 2);
            RGB bot = frame.at(x, row * 2 + 1);

            if (top == kBlack && bot == kBlack) {
                if (curBg != kBlack) { appendSGR(out, curFg, kBlack, false, true); curBg = kBlack; }
                out += ' ';
                continue;
            }
            if (top != curFg || bot != curBg) {
                appendSGR(out, top, bot, top != curFg, bot != curBg);
                curFg = top;
                curBg = bot;
            }
            out += "\u2580";      // "▀" 上半块：上面画 top，下面画 bot
        }
    }

    // ---- 最后一行：彩虹色的 MERRY CHRISTMAS ----
    const std::string text = "MERRY CHRISTMAS";
    int pad = std::max(0, (cols - static_cast<int>(text.size())) / 2);
    out += "\033[";
    out += std::to_string(frame.h / 2 + 1);
    out += ";1H";
    appendSGR(out, RGB{200, 200, 200}, kBlack, false, true);   // 先把底色刷黑，否则会露出上一行的雪
    out.append(pad, ' ');

    RGB last{1, 2, 3};
    for (size_t i = 0; i < text.size(); ++i) {
        float hue = static_cast<float>(i) * 0.055f + static_cast<float>(t) * 0.06f;
        RGB   c   = hsv(hue, 0.75f, 1.0f);
        if (c != last) { appendSGR(out, c, kBlack, true, false); last = c; }
        out += text[i];
    }

    std::string hint = paused ? "[空格]继续  [Q]退出" : "[空格]暂停  [Q]退出";
    if (cols >= 96) {                       // 右边角落里的小提示
        out.append(static_cast<size_t>(std::max(1, cols - pad * 2 - static_cast<int>(text.size()) - 2)), ' ');
        appendSGR(out, RGB{96, 108, 140}, kBlack, true, false);
        out += hint;
    }
    appendSGR(out, RGB{220, 220, 220}, kBlack, true, false);
    out += "\033[K";                        // 清掉这一行剩下的格子
}

// =============================================================================
//  六、终端控制
// =============================================================================

static int  g_oldCP   = -1;
static bool g_inAlt   = false;

#ifdef _WIN32
static DWORD g_oldMode = 0;
static bool  g_modeSet = false;
#endif

static void restoreTerminal() {
    if (g_inAlt) {
        std::fputs("\033[0m\033[?25h\033[?1049l", stdout);
        std::fflush(stdout);
        g_inAlt = false;
    }
#ifdef _WIN32
    if (g_modeSet) {                       // 控制台模式也还原，别把用户的终端搞坏
        SetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), g_oldMode);
        g_modeSet = false;
    }
    if (g_oldCP > 0) SetConsoleOutputCP(static_cast<UINT>(g_oldCP));
#endif
}

#ifdef _WIN32
static bool terminalBegin(int& cols, int& rows) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);

    DWORD mode = 0;
    if (GetConsoleMode(h, &mode)) {
        g_oldMode = mode;
        // 打开 VT 转义序列，同时关掉"写到行尾自动换行"（否则右下角容易触发滚屏）
        DWORD want = mode | 0x0004;      // ENABLE_VIRTUAL_TERMINAL_PROCESSING
        want &= ~0x0002;                 // ENABLE_WRAP_AT_EOL_OUTPUT
        if (SetConsoleMode(h, want)) g_modeSet = true;
    }

    g_oldCP = static_cast<int>(GetConsoleOutputCP());
    SetConsoleOutputCP(65001);                      // 控制台按 UTF-8 解释

    CONSOLE_SCREEN_BUFFER_INFO csbi{};
    if (GetConsoleScreenBufferInfo(h, &csbi)) {
        cols = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        rows = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
        // 把缓冲区改成和窗口一样高，这样光标能稳定停在可视区，不会滚动
        COORD size{static_cast<SHORT>(cols), static_cast<SHORT>(rows)};
        SetConsoleScreenBufferSize(h, size);
    } else {
        cols = 104;
        rows = 32;
    }

    std::fputs("\033[?1049h\033[2J\033[?25l", stdout);   // 备用屏幕 + 清屏 + 藏光标
    std::fflush(stdout);
    g_inAlt = true;
    return true;
}

static bool keyPressed(int& key) {
    if (_kbhit()) { key = _getch(); return true; }
    return false;
}

#else   // ------------------------------------------------------------------

static termios g_oldTerm{};
static bool    g_rawSet = false;

static bool terminalBegin(int& cols, int& rows) {
    const char* c = std::getenv("COLUMNS");
    const char* r = std::getenv("LINES");
    cols = c ? std::atoi(c) : 100;
    rows = r ? std::atoi(r) : 34;

    tcgetattr(STDIN_FILENO, &g_oldTerm);
    termios raw = g_oldTerm;
    raw.c_lflag &= ~(ICANON | ECHO);
    raw.c_cc[VMIN]  = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
    g_rawSet = true;

    std::fputs("\033[?1049h\033[2J\033[?25l", stdout);
    std::fflush(stdout);
    g_inAlt = true;
    return true;
}

static void terminalEnd() {
    if (g_rawSet) { tcsetattr(STDIN_FILENO, TCSANOW, &g_oldTerm); g_rawSet = false; }
}

static bool keyPressed(int& key) {
    fd_set set;
    FD_ZERO(&set);
    FD_SET(STDIN_FILENO, &set);
    timeval tv{0, 0};
    if (select(STDIN_FILENO + 1, &set, nullptr, nullptr, &tv) > 0) {
        char ch = 0;
        if (read(STDIN_FILENO, &ch, 1) == 1) { key = static_cast<unsigned char>(ch); return true; }
    }
    return false;
}
#endif

// =============================================================================
//  七、主循环
// =============================================================================

int main() {
    std::atexit(restoreTerminal);
    std::signal(SIGINT, [](int) {          // Ctrl+C 也要把终端还原回去
        restoreTerminal();
        std::_Exit(0);
    });

    int cols = 104, rows = 32;
    terminalBegin(cols, rows);

    std::mt19937 rng(20261225u);           // 固定种子：每次运行画面都一样

    Canvas frame;
    std::string out;

    const double kFrame = 1.0 / 25.0;      // 25 FPS
    auto         prev   = std::chrono::steady_clock::now();
    auto         next   = prev;
    double       animTime = 0.0;
    bool         paused   = false;
    bool         firstDraw = true;

    Scene sc;
    buildScene(sc, cols, rows, rng);

    int  key = 0;
    bool quit = false;

    while (!quit) {
        // ---------- 处理按键 ----------
        while (keyPressed(key)) {
            if (key == 'q' || key == 'Q' || key == 27) { quit = true; break; }
            if (key == ' ') paused = !paused;
        }
        if (quit) break;

        // ---------- 计算时间 ----------
        auto now = std::chrono::steady_clock::now();
        double dt = std::chrono::duration<double>(now - prev).count();
        prev = now;
        if (dt > 0.2) dt = 0.2;            // 拖窗口 / 卡顿时别让雪瞬移
        if (!paused) animTime += dt;

        // ---------- 画 ----------
        drawFrame(frame, sc, rng, animTime, paused ? 0.0 : dt);
        encodeFrame(out, frame, (cols - sc.W) / 2, animTime, paused, cols);

        if (firstDraw) {
            std::fputs("\033[2J", stdout);
            firstDraw = false;
        }
        std::fwrite(out.data(), 1, out.size(), stdout);
        std::fflush(stdout);

        // ---------- 控制帧率 ----------
        next += std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(kFrame));
        if (next < now) next = now;
        std::this_thread::sleep_until(next);
    }

#ifndef _WIN32
    terminalEnd();
#endif
    return 0;
}
