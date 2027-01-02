#include "emote_display.h"

// Standard C++ headers
#include <algorithm>
#include <atomic>
#include <cinttypes>
#include <cmath>
#include <cstring>
#include <memory>
#include <tuple>
#include <unordered_map>

// Standard C headers
#include <sys/time.h>
#include <time.h>

// ESP-IDF headers
#include <esp_lcd_panel_io.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <lvgl.h>

// FreeRTOS headers
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// Project headers
#include "assets.h"
#include "assets/lang_config.h"
#include "board.h"
#include "expression_emote.h"
#include "gfx.h"

namespace emote {

// ============================================================================
// Constants and Type Definitions
// ============================================================================

static const char* TAG = "EmoteDisplay";

// ============================================================================
// Forward Declarations
// ============================================================================

class EmoteDisplay;

// ============================================================================
// Helper Functions
// ============================================================================

static bool OnFlushIoReady(const esp_lcd_panel_io_handle_t panel_io,
                           esp_lcd_panel_io_event_data_t* const edata, void* user_ctx) {
    emote_handle_t handle = static_cast<emote_handle_t>(user_ctx);
    if (handle) {
        emote_notify_flush_finished(handle);
    }
    return true;
}

// Flush bookkeeping, so that a display which has stopped flushing can be noticed.
//
// Nothing in the tree watches the render task: no task is subscribed to the task watchdog and
// CONFIG_ESP_TASK_WDT_PANIC is off, and a task blocked on an event group yields the CPU, so the
// idle-task watchdog sees nothing wrong. These two values are the minimum a board needs to tell
// a live display from a wedged one.
static std::atomic<uint32_t> s_flush_count{0};
static std::atomic<int64_t> s_last_flush_us{0};

// Volume slider overlay: drawn in place over each flushed chunk (no assets,
// no extra gfx object). Coordinates are for the 360x360 round panel, in the
// free band below the mirrored eyes (eyes: y = 110..270).
namespace {

constexpr int kVolBarX0 = 86;
constexpr int kVolBarX1 = 274;
constexpr int kVolBarY0 = 288;
constexpr int kVolBarY1 = 316;
constexpr uint16_t kVolTrackColor = 0x18E3;  // dark gray
constexpr uint16_t kVolFillColor = 0x1E5C;   // azul turquesa (RGB 24,202,230)
constexpr uint16_t kVolKnobColor = 0xFFFF;   // white
constexpr uint16_t kVolKnobRing = 0x1082;    // darker ring

std::atomic<int> s_volume_level{-1};  // -1 = hidden, 0..100 = visible

inline uint16_t Blend565(uint16_t dst, uint16_t src, int alpha256) {
    int dr = (dst >> 11) & 0x1F, dg = (dst >> 5) & 0x3F, db = dst & 0x1F;
    int sr = (src >> 11) & 0x1F, sg = (src >> 5) & 0x3F, sb = src & 0x1F;
    int r = (dr * (256 - alpha256) + sr * alpha256) >> 8;
    int g = (dg * (256 - alpha256) + sg * alpha256) >> 8;
    int b = (db * (256 - alpha256) + sb * alpha256) >> 8;
    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

inline bool InCapsule(int x, int y, int x0, int x1, int y0, int y1) {
    int r = (y1 - y0) / 2;
    int cy = y0 + r;
    int cx_lo = x0 + r;
    int cx_hi = x1 - 1 - r;
    int cx = x < cx_lo ? cx_lo : (x > cx_hi ? cx_hi : x);
    int dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= r * r;
}

// buf holds native (byte-swapped, .swap = true in InitializeEmote) RGB565.
void DrawVolumeOverlay(uint16_t* buf, int x0, int y0, int x1, int y1) {
    const int level = s_volume_level.load(std::memory_order_relaxed);
    if (level < 0) {
        return;
    }
    int cy = (kVolBarY0 + kVolBarY1) / 2;
    int knob_lo = kVolBarX0 + 13, knob_hi = kVolBarX1 - 14;
    int knob_x = knob_lo + (knob_hi - knob_lo) * level / 100;
    int fill_x1 = knob_x < kVolBarX0 + 22 ? kVolBarX0 + 22 : knob_x;

    int bx0 = kVolBarX0 < x0 ? x0 : kVolBarX0;
    int bx1 = kVolBarX1 > x1 ? x1 : kVolBarX1;
    int by0 = kVolBarY0 < y0 ? y0 : kVolBarY0;
    int by1 = kVolBarY1 > y1 ? y1 : kVolBarY1;
    int stride = x1 - x0;
    for (int py = by0; py < by1; ++py) {
        uint16_t* row = buf + (py - y0) * stride;
        for (int px = bx0; px < bx1; ++px) {
            if (!InCapsule(px, py, kVolBarX0, kVolBarX1, kVolBarY0, kVolBarY1)) {
                continue;
            }
            uint16_t c = __builtin_bswap16(row[px - x0]);  // native -> canonical
            c = Blend565(c, kVolTrackColor, 216);
            if (InCapsule(px, py, kVolBarX0 + 4, fill_x1, kVolBarY0 + 5, kVolBarY1 - 5)) {
                c = Blend565(c, kVolFillColor, 256);
            }
            int dx = px - knob_x, dy = py - cy;
            int d2 = dx * dx + dy * dy;
            if (d2 <= 100) {
                c = Blend565(c, kVolKnobColor, 256);
            } else if (d2 <= 121) {
                c = Blend565(c, kVolKnobRing, 256);
            }
            row[px - x0] = __builtin_bswap16(c);  // canonical -> native
        }
    }
}

// Anel de bateria: 8 arcos finos (2 px = metade da versão anterior) colados
// na borda do painel redondo, com antialiasing radial e angular e pontas
// arredondadas — desenhado no mesmo flush do overlay de volume.
std::atomic<int> s_batt_level{-1};  // -1 = sem leitura (escondido)
std::atomic<int> s_batt_state{-1};  // 0 descarregando, 1 carregando, 2 cheio
std::atomic<bool> s_batt_anim{false};
esp_timer_handle_t s_batt_timer = nullptr;
emote_handle_t s_batt_handle = nullptr;

constexpr float kRingCenter = 180.0f;
constexpr float kRingRMid = 175.0f;       // eixo do anel (era 173..177 = 4 px)
constexpr float kRingHalfWidth = 1.0f;    // 2 px de espessura total
constexpr float kRingGapDeg = 8.0f;
constexpr float kRingCapRadius = 0.9f;    // pontas arredondadas (quase meia-lua)
constexpr float kRingRIn2 = 173.0f * 173.0f;  // descarte de chunks (com folga do AA)
constexpr float kRingROut2 = 177.0f * 177.0f;

inline uint16_t Pack565(int r, int g, int b) {
    r = r < 0 ? 0 : (r > 255 ? 255 : r);
    g = g < 0 ? 0 : (g > 255 ? 255 : g);
    b = b < 0 ? 0 : (b > 255 ? 255 : b);
    return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

// mistura source-over em RGB565 (a = opacidade da cor do anel)
inline uint16_t Blend565(uint16_t dst, uint16_t src, float a) {
    if (a >= 0.999f) {
        return src;
    }
    const int dr = (dst >> 11) & 0x1F, dg = (dst >> 5) & 0x3F, db = dst & 0x1F;
    const int sr = (src >> 11) & 0x1F, sg = (src >> 5) & 0x3F, sb = src & 0x1F;
    const int r = dr + static_cast<int>(lrintf((sr - dr) * a));
    const int g = dg + static_cast<int>(lrintf((sg - dg) * a));
    const int b = db + static_cast<int>(lrintf((sb - db) * a));
    const int rc = r < 0 ? 0 : (r > 31 ? 31 : r);
    const int gc = g < 0 ? 0 : (g > 63 ? 63 : g);
    const int bc = b < 0 ? 0 : (b > 31 ? 31 : b);
    return static_cast<uint16_t>((rc << 11) | (gc << 5) | bc);
}

void BatteryAnimTick(void* arg) {
    (void)arg;
    emote_handle_t h = s_batt_handle;
    if (h == nullptr) {
        return;
    }
    if (emote_lock(h) == ESP_OK) {
        emote_notify_all_refresh(h);
        emote_unlock(h);
    }
}

void DrawBatteryRing(uint16_t* buf, int x0, int y0, int x1, int y1) {
    const int level = s_batt_level.load(std::memory_order_relaxed);
    if (level < 0) {
        return;
    }
    const int st = s_batt_state.load(std::memory_order_relaxed);

    int lit = 8;
    uint16_t color;
    if (st == 1) {
        // carregando: todas acesas, vermelho claro pulsando (fade in/out)
        float t = esp_timer_get_time() / 1000000.0f;
        float k = 0.38f + 0.62f * (0.5f + 0.5f * sinf(2.0f * 3.14159265f * t / 1.4f));
        color = Pack565(static_cast<int>(255 * k), static_cast<int>(110 * k),
                        static_cast<int>(110 * k));
    } else if (st == 2) {
        // completamente carregado: mesma cor do slider de volume
        color = 0x1E5C;
    } else {
        // descarregando: verde; <= 25% (duas últimas seções) vermelho
        lit = (level * 8 + 99) / 100;  // ceil(level / 12.5)
        color = level <= 25 ? 0xF800 : 0x07E0;
    }
    if (lit <= 0) {
        return;
    }

    // pula chunks que não tocam a coroa circular (~173..177 px do centro)
    float dx_min = x0 > kRingCenter ? x0 - kRingCenter
                  : (x1 - 1 < kRingCenter ? kRingCenter - (x1 - 1) : 0.0f);
    float dy_min = y0 > kRingCenter ? y0 - kRingCenter
                  : (y1 - 1 < kRingCenter ? kRingCenter - (y1 - 1) : 0.0f);
    if (dx_min * dx_min + dy_min * dy_min > kRingROut2) {
        return;
    }
    float dx_max = (kRingCenter - x0 > x1 - 1 - kRingCenter) ? kRingCenter - x0
                                                             : x1 - 1 - kRingCenter;
    float dy_max = (kRingCenter - y0 > y1 - 1 - kRingCenter) ? kRingCenter - y0
                                                             : y1 - 1 - kRingCenter;
    if (dx_max * dx_max + dy_max * dy_max < kRingRIn2) {
        return;
    }

    constexpr float kDeg2Rad = 0.0174532925f;
    constexpr float kHalfArcDeg = 22.5f - kRingGapDeg * 0.5f;
    const int stride = x1 - x0;
    for (int py = y0; py < y1; ++py) {
        float dy = py + 0.5f - kRingCenter;
        uint16_t* row = buf + (py - y0) * stride;
        for (int px = x0; px < x1; ++px) {
            float dx = px + 0.5f - kRingCenter;
            float d2 = dx * dx + dy * dy;
            if (d2 < kRingRIn2 || d2 > kRingROut2) {
                continue;
            }
            float ang = atan2f(dx, -dy) * 57.2957795f;  // 0 no topo, horário
            if (ang < 0.0f) {
                ang += 360.0f;
            }
            int seg = static_cast<int>(ang / 45.0f);
            if (seg >= lit) {
                continue;
            }
            const float r = sqrtf(d2);
            // distância (px) ao longo do arco a partir do centro da seção
            float arc_x = fabsf((ang - seg * 45.0f - 22.5f) * kDeg2Rad * r);
            const float half_len = kHalfArcDeg * kDeg2Rad * r;
            // rounded box (com pontas arredondadas) em coordenadas locais
            const float rr = kRingCapRadius;
            float qx = arc_x - (half_len - rr);
            float qy = fabsf(r - kRingRMid) - (kRingHalfWidth - rr);
            if (qx > 1.5f || qy > 1.5f) {
                continue;
            }
            float mx = qx > 0.0f ? qx : 0.0f;
            float my = qy > 0.0f ? qy : 0.0f;
            float d = fminf(fmaxf(qx, qy), 0.0f) + sqrtf(mx * mx + my * my) - rr;
            float cov = 0.5f - d;
            if (cov <= 0.0f) {
                continue;
            }
            if (cov > 1.0f) {
                cov = 1.0f;
            }
            uint16_t* cell = &row[px - x0];
            uint16_t dst = __builtin_bswap16(*cell);
            *cell = __builtin_bswap16(Blend565(dst, color, cov));
        }
    }
}

// ---- Indicador de microfone aberto: ícone de mic + VU (nível real do mic) ----
// Desenhado no overlay (como o anel e o slider), então nenhum toast/emoção do
// emote consegue escondê-lo: fica visível exatamente enquanto a escuta está
// ativa (estado listening) e some quando o microfone fecha (idle/falando).
std::atomic<bool> s_mic_visible{false};
std::atomic<int> s_mic_level{0};  // 0..100
std::atomic<int64_t> s_mic_last_refresh_us{0};
std::atomic<bool> s_power_save_{false};
constexpr int kMicPillX0 = 124, kMicPillX1 = 236, kMicPillY0 = 12, kMicPillY1 = 44;

inline bool InRoundRect(float x, float y, float x0, float y0, float x1, float y1, float r) {
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const float hx = (x1 - x0) * 0.5f - r, hy = (y1 - y0) * 0.5f - r;
    const float dx = fabsf(x - cx) - hx, dy = fabsf(y - cy) - hy;
    const float ox = dx > 0.0f ? dx : 0.0f, oy = dy > 0.0f ? dy : 0.0f;
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(dx, dy), 0.0f) - r <= 0.0f;
}

void DrawMicIndicator(uint16_t* buf, int x0, int y0, int x1, int y1) {
    if (!s_mic_visible.load(std::memory_order_relaxed)) {
        return;
    }
    const int bx0 = kMicPillX0 > x0 ? kMicPillX0 : x0;
    const int bx1 = kMicPillX1 < x1 ? kMicPillX1 : x1;
    const int by0 = kMicPillY0 > y0 ? kMicPillY0 : y0;
    const int by1 = kMicPillY1 < y1 ? kMicPillY1 : y1;
    if (bx0 >= bx1 || by0 >= by1) {
        return;
    }
    const int level = s_mic_level.load(std::memory_order_relaxed);
    const int stride = x1 - x0;
    for (int py = by0; py < by1; ++py) {
        uint16_t* row = buf + (py - y0) * stride;
        for (int px = bx0; px < bx1; ++px) {
            const float x = px + 0.5f, y = py + 0.5f;
            if (!InRoundRect(x, y, kMicPillX0, kMicPillY0, kMicPillX1, kMicPillY1, 16.0f)) {
                continue;
            }
            uint16_t c = __builtin_bswap16(row[px - x0]);
            c = Blend565(c, 0x1082, 0.85f);  // pílula escura de fundo
            // microfone
            if (InRoundRect(x, y, 149.0f, 16.0f, 159.0f, 32.0f, 5.0f)) {
                c = Blend565(c, 0xFFFF, 1.0f);
            }
            const float dx = x - 154.0f, dy = y - 28.0f;
            const float d = sqrtf(dx * dx + dy * dy);
            if (y > 28.0f && d >= 9.0f && d <= 11.0f) {
                c = Blend565(c, 0xFFFF, 1.0f);  // arco
            }
            if (x >= 153.0f && x < 155.0f && y >= 37.0f && y < 40.0f) {
                c = Blend565(c, 0xFFFF, 1.0f);  // haste
            }
            if (x >= 146.0f && x < 162.0f && y >= 40.0f && y < 42.0f) {
                c = Blend565(c, 0xFFFF, 1.0f);  // base
            }
            // VU: 5 barras crescentes, em passos de 20%
            for (int i = 0; i < 5; ++i) {
                float f = (static_cast<float>(level) - i * 20.0f) / 20.0f;
                if (f <= 0.02f) {
                    continue;
                }
                if (f > 1.0f) {
                    f = 1.0f;
                }
                const float bx = 172.0f + i * 9.0f;
                const float bh = 6.0f + i * 3.0f;
                if (InRoundRect(x, y, bx, 28.0f - bh * 0.5f, bx + 6.0f, 28.0f + bh * 0.5f, 3.0f)) {
                    c = Blend565(c, kVolFillColor, 0.25f + 0.75f * f);
                }
            }
            row[px - x0] = __builtin_bswap16(c);
        }
    }
}

// ---- Menu em tela cheia (toque duplo com a tela acordada) ----
// Paginas: -1 escondido, 0 principal (6 icones), 1 configuracoes (voltar + Wi-Fi),
// 2 apenas o icone Voltar sobre o QR do modo AP
std::atomic<int> s_menu_page{-1};
std::atomic<int> s_menu_brightness{75};
std::atomic<int> s_menu_lang{0};  // indice do idioma atual (0 pt, 1 en, 2 es, 3 zh)

constexpr int kMenuCx[3] = {98, 180, 262};
constexpr int kMenuCy[3] = {98, 180, 262};
constexpr int kMenuHalf = 36;
constexpr uint16_t kMenuBgColor = 0x0821;
constexpr uint16_t kMenuPlateColor = 0x2945;
constexpr uint16_t kMenuGlyphColor = 0xFFFF;

struct MenuDraw {
    uint16_t* buf;
    int cw;
    int x0, y0, x1, y1;
};

inline void MPut(MenuDraw& d, int x, int y, uint16_t canon, int alpha = 256) {
    if (x < d.x0 || x >= d.x1 || y < d.y0 || y >= d.y1) {
        return;
    }
    uint16_t& px = d.buf[(y - d.y0) * d.cw + (x - d.x0)];
    uint16_t cur = __builtin_bswap16(px);
    px = __builtin_bswap16(alpha >= 256 ? canon : Blend565(cur, canon, alpha));
}

void MFillAll(MenuDraw& d, uint16_t color) {
    const uint16_t native = __builtin_bswap16(color);
    for (int y = d.y0; y < d.y1; ++y) {
        uint16_t* row = d.buf + (y - d.y0) * d.cw;
        for (int x = d.x0; x < d.x1; ++x) {
            row[x - d.x0] = native;
        }
    }
}

void MRoundRect(MenuDraw& d, int cx, int cy, float hx, float hy, float rad,
                uint16_t color, int alpha = 256) {
    int ix0 = static_cast<int>(std::floor(cx - hx)), ix1 = static_cast<int>(std::ceil(cx + hx));
    int iy0 = static_cast<int>(std::floor(cy - hy)), iy1 = static_cast<int>(std::ceil(cy + hy));
    for (int y = iy0; y <= iy1; ++y) {
        for (int x = ix0; x <= ix1; ++x) {
            float dx = std::fabs(x + 0.5f - cx) - (hx - rad);
            float dy = std::fabs(y + 0.5f - cy) - (hy - rad);
            if (dx < 0) dx = 0;
            if (dy < 0) dy = 0;
            if (dx * dx + dy * dy <= rad * rad + 0.25f) {
                MPut(d, x, y, color, alpha);
            }
        }
    }
}

void MDisc(MenuDraw& d, float cx, float cy, float r, uint16_t color) {
    int ri = static_cast<int>(r) + 1;
    for (int y = static_cast<int>(cy) - ri; y <= static_cast<int>(cy) + ri; ++y) {
        for (int x = static_cast<int>(cx) - ri; x <= static_cast<int>(cx) + ri; ++x) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            if (dx * dx + dy * dy <= r * r) {
                MPut(d, x, y, color);
            }
        }
    }
}

void MLine(MenuDraw& d, float x0, float y0, float x1, float y1, float w, uint16_t color) {
    float minx = std::fmin(x0, x1) - w, maxx = std::fmax(x0, x1) + w;
    float miny = std::fmin(y0, y1) - w, maxy = std::fmax(y0, y1) + w;
    float vx = x1 - x0, vy = y1 - y0;
    float len2 = vx * vx + vy * vy;
    if (len2 < 0.01f) {
        return;
    }
    float hw = w * 0.5f;
    for (int y = static_cast<int>(miny); y <= static_cast<int>(maxy); ++y) {
        for (int x = static_cast<int>(minx); x <= static_cast<int>(maxx); ++x) {
            float px = x + 0.5f - x0, py = y + 0.5f - y0;
            float t = (px * vx + py * vy) / len2;
            t = t < 0 ? 0 : (t > 1 ? 1 : t);
            float dx = px - t * vx, dy = py - t * vy;
            if (dx * dx + dy * dy <= hw * hw) {
                MPut(d, x, y, color);
            }
        }
    }
}

void MTri(MenuDraw& d, float ax, float ay, float bx, float by, float cx, float cy,
          uint16_t color) {
    float minx = std::fmin(ax, std::fmin(bx, cx)), maxx = std::fmax(ax, std::fmax(bx, cx));
    float miny = std::fmin(ay, std::fmin(by, cy)), maxy = std::fmax(ay, std::fmax(by, cy));
    auto edge = [](float x0, float y0, float x1, float y1, float px, float py) {
        return (px - x0) * (y1 - y0) - (py - y0) * (x1 - x0);
    };
    for (int y = static_cast<int>(miny); y <= static_cast<int>(maxy); ++y) {
        for (int x = static_cast<int>(minx); x <= static_cast<int>(maxx); ++x) {
            float px = x + 0.5f, py = y + 0.5f;
            float e0 = edge(ax, ay, bx, by, px, py);
            float e1 = edge(bx, by, cx, cy, px, py);
            float e2 = edge(cx, cy, ax, ay, px, py);
            bool neg = e0 < 0 || e1 < 0 || e2 < 0;
            bool pos = e0 > 0 || e1 > 0 || e2 > 0;
            if (!(neg && pos)) {
                MPut(d, x, y, color);
            }
        }
    }
}

// arco: a0/a1 em graus (0 = direita, 90 = cima); aceita a0 negativo (wrap)
void MArc(MenuDraw& d, float cx, float cy, float r, float w, float a0, float a1,
          uint16_t color) {
    int ri = static_cast<int>(r + w) + 1;
    for (int y = static_cast<int>(cy) - ri; y <= static_cast<int>(cy) + ri; ++y) {
        for (int x = static_cast<int>(cx) - ri; x <= static_cast<int>(cx) + ri; ++x) {
            float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
            float dist = std::sqrt(dx * dx + dy * dy);
            if (std::fabs(dist - r) > w * 0.5f) {
                continue;
            }
            float ang = std::atan2(-dy, dx) * 57.2957795f;
            if (ang < 0) {
                ang += 360.0f;
            }
            float aa = ang;
            if (aa < a0) {
                aa += 360.0f;
            }
            if (aa <= a1) {
                MPut(d, x, y, color);
            }
        }
    }
}

// 0 voltar, 1 engrenagem, 2 brilho, 3 status (bateria), 4 rede (wifi),
// 5 versao (chip)
void DrawMenuIcon(MenuDraw& d, int id, int cx, int cy, int brightness, int battery) {
    const uint16_t plate = kMenuPlateColor;
    const uint16_t g = kMenuGlyphColor;
    MRoundRect(d, cx, cy, kMenuHalf, kMenuHalf, 12, plate, 250);
    switch (id) {
    case 0:  // voltar: triangulo apontando para a esquerda
        MTri(d, cx + 12, cy - 16, cx + 12, cy + 16, cx - 14, cy, g);
        break;
    case 1: {  // engrenagem: aro com 8 dentes
        for (int y = cy - 30; y <= cy + 30; ++y) {
            for (int x = cx - 30; x <= cx + 30; ++x) {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float r = std::sqrt(dx * dx + dy * dy);
                if (r < 7.0f || r > 27.0f) {
                    continue;
                }
                float teeth = 20.5f + 4.5f * std::cos(8.0f * std::atan2(dy, dx));
                if (r <= teeth) {
                    MPut(d, x, y, g);
                }
            }
        }
        break;
    }
    case 2: {  // brilho: sol + 5 pontos de nivel
        MDisc(d, cx, cy - 4, 9, g);
        for (int k = 0; k < 8; ++k) {
            float ang = k * 0.785398f;
            float dx = std::cos(ang), dy = std::sin(ang);
            MLine(d, cx + dx * 16, cy - 4 + dy * 16, cx + dx * 23, cy - 4 + dy * 23, 3.2f, g);
        }
        int lit = (brightness + 19) / 20;
        if (lit < 1) lit = 1;
        if (lit > 5) lit = 5;
        for (int i = 0; i < 5; ++i) {
            MDisc(d, cx - 16 + i * 8, cy + 24, 2.6f, i < lit ? g : kMenuPlateColor);
        }
        break;
    }
    case 3: {  // status: bateria com carga proporcional
        MRoundRect(d, cx - 2, cy, 20, 12, 4, g);
        MRoundRect(d, cx - 2, cy, 17, 9, 2, kMenuPlateColor);
        MRoundRect(d, cx + 21, cy, 3, 6, 1, g);
        int lvl = battery < 0 ? 0 : (battery > 100 ? 100 : battery);
        float w = 34.0f * lvl / 100.0f;
        if (w >= 2.0f) {
            MRoundRect(d, cx - 19 + w * 0.5f, cy, w * 0.5f, 6, 2, g);
        }
        break;
    }
    case 4: {  // rede / wifi: tres arcos + ponto
        float ox = cx, oy = cy + 14;
        MArc(d, ox, oy, 11, 4.5f, 45, 135, g);
        MArc(d, ox, oy, 19, 4.5f, 45, 135, g);
        MArc(d, ox, oy, 27, 4.5f, 45, 135, g);
        MDisc(d, ox, oy, 3.6f, g);
        break;
    }
    case 5: {  // versao: chip
        for (int i = -10; i <= 10; i += 10) {
            MLine(d, cx - 27, cy + i, cx - 17, cy + i, 3.2f, g);
            MLine(d, cx + 17, cy + i, cx + 27, cy + i, 3.2f, g);
            MLine(d, cx + i, cy - 27, cx + i, cy - 17, 3.2f, g);
            MLine(d, cx + i, cy + 17, cx + i, cy + 27, 3.2f, g);
        }
        MRoundRect(d, cx, cy, 17, 17, 4, g);
        MRoundRect(d, cx, cy, 11, 11, 2, kMenuPlateColor);
        break;
    }
    case 6: {  // idioma: globo (aro + meridiano + equador)
        MArc(d, cx, cy, 21, 4.0f, 0, 360, g);
        for (int y = cy - 22; y <= cy + 22; ++y) {
            for (int x = cx - 12; x <= cx + 12; ++x) {
                float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                float e = (dx * dx) / 81.0f + (dy * dy) / 441.0f;
                if (e <= 1.12f && e >= 0.80f) {
                    MPut(d, x, y, g);
                }
            }
        }
        MLine(d, cx - 21, cy, cx + 21, cy, 3.2f, g);
        break;
    }
    case 10: {  // bandeira Brasil
        MRoundRect(d, cx, cy, 23, 15, 3, Pack565(0, 158, 70));
        for (int y = cy - 14; y <= cy + 14; ++y) {
            for (int x = cx - 22; x <= cx + 22; ++x) {
                float dx = std::fabs(x + 0.5f - cx), dy = std::fabs(y + 0.5f - cy);
                if (dx / 19.0f + dy / 11.0f <= 1.0f) {
                    MPut(d, x, y, Pack565(255, 223, 0));
                }
            }
        }
        MDisc(d, cx, cy, 5.0f, Pack565(0, 39, 118));
        break;
    }
    case 11: {  // bandeira EUA
        MRoundRect(d, cx, cy, 23, 15, 3, Pack565(255, 255, 255));
        for (int i = 0; i < 7; ++i) {
            int yy = cy - 13 + i * 4;
            MRoundRect(d, cx, yy, 23, 1.2f, 0, Pack565(178, 34, 52));
        }
        MRoundRect(d, cx - 12, cy - 8, 11, 7, 0, Pack565(60, 59, 110));
        break;
    }
    case 12: {  // bandeira Espanha
        MRoundRect(d, cx, cy, 23, 15, 3, Pack565(198, 11, 30));
        MRoundRect(d, cx, cy, 23, 7.0f, 0, Pack565(255, 196, 0));
        break;
    }
    case 13: {  // bandeira China
        MRoundRect(d, cx, cy, 23, 15, 3, Pack565(222, 41, 16));
        MDisc(d, cx - 10, cy - 5, 5.0f, Pack565(255, 222, 0));
        MDisc(d, cx - 3, cy - 10, 1.7f, Pack565(255, 222, 0));
        MDisc(d, cx + 0, cy - 6, 1.7f, Pack565(255, 222, 0));
        MDisc(d, cx + 0, cy - 1, 1.7f, Pack565(255, 222, 0));
        MDisc(d, cx - 3, cy + 3, 1.7f, Pack565(255, 222, 0));
        break;
    }
    default:
        break;
    }
}

void MRoundRectBorder(MenuDraw& d, int cx, int cy, float half, float rad, float thick,
                      uint16_t color) {
    for (int y = cy - static_cast<int>(half) - 2; y <= cy + static_cast<int>(half) + 2; ++y) {
        for (int x = cx - static_cast<int>(half) - 2; x <= cx + static_cast<int>(half) + 2; ++x) {
            auto inside = [cx, cy](int px, int py, float h, float r) {
                float dx = std::fabs(px + 0.5f - cx) - (h - r);
                float dy = std::fabs(py + 0.5f - cy) - (h - r);
                if (dx < 0) dx = 0;
                if (dy < 0) dy = 0;
                return dx * dx + dy * dy <= r * r + 0.25f;
            };
            if (inside(x, y, half, rad) && !inside(x, y, half - thick, rad - thick)) {
                MPut(d, x, y, color);
            }
        }
    }
}

// Numeral de 7 segmentos (para o valor de brilho em %).
void MDigit7(MenuDraw& d, int digit, int cx, int cy, int w, int h, int t, uint16_t color) {
    static const uint8_t seg[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
    if (digit < 0 || digit > 9) {
        return;
    }
    const float x0 = cx - w / 2.0f, x1 = cx + w / 2.0f;
    const float y0 = cy - h / 2.0f, y1 = cy + h / 2.0f, ym = cy;
    const float ht = t / 2.0f;
    auto hseg = [&](float y) { MRoundRect(d, cx, y, w / 2.0f, ht, ht, color); };
    auto vseg = [&](float x, float ya, float yb) {
        MRoundRect(d, x, (ya + yb) / 2.0f, ht, (yb - ya) / 2.0f + ht, ht, color);
    };
    const uint8_t m = seg[digit];
    if (m & 0x01) hseg(y0);          // a
    if (m & 0x02) vseg(x1, y0, ym);  // b
    if (m & 0x04) vseg(x1, ym, y1);  // c
    if (m & 0x08) hseg(y1);          // d
    if (m & 0x10) vseg(x0, ym, y1);  // e
    if (m & 0x20) vseg(x0, y0, ym);  // f
    if (m & 0x40) hseg(ym);          // g
}

// "NN%" / "100%" em digitos de 7 segmentos, centralizado em (cx, cy).
void DrawPercentValue(MenuDraw& d, int value, int cx, int cy) {
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    const int w = 15, h = 30, t = 4, gap = 6, pw = 18;
    int digits[3];
    int n = 0;
    if (value >= 100) {
        digits[n++] = 1;
        digits[n++] = 0;
        digits[n++] = 0;
    } else {
        digits[n++] = value / 10;
        digits[n++] = value % 10;
    }
    const int total = n * w + (n - 1) * gap + gap + pw;
    const int start = cx - total / 2;
    for (int i = 0; i < n; ++i) {
        MDigit7(d, digits[i], start + i * (w + gap) + w / 2, cy, w, h, t, kMenuGlyphColor);
    }
    const int pcx = start + n * (w + gap) + pw / 2;
    MDisc(d, pcx - 5.0f, cy - 9.0f, 3.2f, kMenuGlyphColor);
    MDisc(d, pcx + 5.0f, cy + 9.0f, 3.2f, kMenuGlyphColor);
    MLine(d, pcx + 7.0f, cy - 13.0f, pcx - 7.0f, cy + 13.0f, 3.0f, kMenuGlyphColor);
}

// Slider horizontal de brilho (mesmo estilo do slider de volume).
void DrawBrightnessSlider(MenuDraw& d, int value) {
    const int sx0 = 70, sx1 = 290, sy0 = 174, sy1 = 202;
    const int cy = (sy0 + sy1) / 2;
    const int knob_lo = sx0 + 12, knob_hi = sx1 - 13;
    int v = value < 0 ? 0 : (value > 100 ? 100 : value);
    const int knob_x = knob_lo + (knob_hi - knob_lo) * v / 100;
    const int half = (sy1 - sy0) / 2;
    MRoundRect(d, (sx0 + sx1) / 2.0f, cy, (sx1 - sx0) / 2.0f, half, half, kVolTrackColor);
    const int fill_lo = sx0 + 4;
    const int fill_hi = knob_x < fill_lo + 18 ? fill_lo + 18 : knob_x;
    MRoundRect(d, (fill_lo + fill_hi) / 2.0f, cy, (fill_hi - fill_lo) / 2.0f, half - 4, half - 4,
               kVolFillColor);
    MDisc(d, knob_x, cy, 14.0f, kMenuBgColor);
    MDisc(d, knob_x, cy, 11.0f, kMenuGlyphColor);
    // marcas de 20/40/60/80% abaixo do trilho
    for (int i = 1; i < 5; ++i) {
        const int tx = sx0 + (sx1 - sx0) * i / 5;
        MDisc(d, tx, sy1 + 14.0f, 2.6f, v >= i * 20 ? kMenuGlyphColor : kMenuPlateColor);
    }
}

void DrawMenuOverlay(uint16_t* buf, int x0, int y0, int x1, int y1) {
    const int page = s_menu_page.load(std::memory_order_relaxed);
    if (page < 0) {
        return;
    }
    MenuDraw d{buf, x1 - x0, x0, y0, x1, y1};
    const int bright = s_menu_brightness.load(std::memory_order_relaxed);
    const int batt = s_batt_level.load(std::memory_order_relaxed);
    if (page == 2) {
        // modo AP Wi-Fi: sem fundo (preserva o QR do emote), so o botao Voltar
        DrawMenuIcon(d, 0, kMenuCx[0], kMenuCy[0], bright, batt);
        return;
    }
    MFillAll(d, kMenuBgColor);
    if (page == 0) {
        DrawMenuIcon(d, 0, kMenuCx[0], kMenuCy[0], bright, batt);
        DrawMenuIcon(d, 1, kMenuCx[1], kMenuCy[0], bright, batt);
        DrawMenuIcon(d, 2, kMenuCx[2], kMenuCy[0], bright, batt);
        DrawMenuIcon(d, 3, kMenuCx[0], kMenuCy[1], bright, batt);
        DrawMenuIcon(d, 4, kMenuCx[1], kMenuCy[1], bright, batt);
        DrawMenuIcon(d, 5, kMenuCx[2], kMenuCy[1], bright, batt);
    } else if (page == 1) {
        DrawMenuIcon(d, 0, kMenuCx[0], kMenuCy[0], bright, batt);
        DrawMenuIcon(d, 4, kMenuCx[1], kMenuCy[0], bright, batt);
        DrawMenuIcon(d, 6, kMenuCx[2], kMenuCy[0], bright, batt);
    } else if (page == 3) {
        // pagina de idiomas: Voltar + bandeiras (pt, en, es, zh)
        DrawMenuIcon(d, 0, kMenuCx[0], kMenuCy[0], bright, batt);
        DrawMenuIcon(d, 10, kMenuCx[1], kMenuCy[0], bright, batt);
        DrawMenuIcon(d, 11, kMenuCx[2], kMenuCy[0], bright, batt);
        DrawMenuIcon(d, 12, kMenuCx[0], kMenuCy[1], bright, batt);
        DrawMenuIcon(d, 13, kMenuCx[1], kMenuCy[1], bright, batt);
        static const int kLangX[4] = {kMenuCx[1], kMenuCx[2], kMenuCx[0], kMenuCx[1]};
        static const int kLangY[4] = {kMenuCy[0], kMenuCy[0], kMenuCy[1], kMenuCy[1]};
        int cur = s_menu_lang.load(std::memory_order_relaxed);
        if (cur >= 0 && cur < 4) {
            MRoundRectBorder(d, kLangX[cur], kLangY[cur], kMenuHalf, 12, 3, kMenuGlyphColor);
        }
    } else if (page == 4) {
        // pagina de brilho: Voltar, valor em %, sol e slider (arraste)
        DrawMenuIcon(d, 0, kMenuCx[0], kMenuCy[0], bright, batt);
        DrawMenuIcon(d, 2, kMenuCx[2], kMenuCy[0], bright, batt);
        DrawPercentValue(d, bright, kMenuCx[1], kMenuCy[0]);
        DrawBrightnessSlider(d, bright);
    }
}

}  // namespace

// Flush callback for emote
static void OnFlushCallback(int x_start, int y_start, int x_end, int y_end, const void* data,
                            emote_handle_t handle) {
    esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)emote_get_user_data(handle);

    // Overlays: menu em tela cheia, anel de bateria (borda) e slider de volume
    if (data != nullptr) {
        uint16_t* buf = const_cast<uint16_t*>(static_cast<const uint16_t*>(data));
        const int menu_page = s_menu_page.load(std::memory_order_relaxed);
        if (menu_page >= 0) {
            DrawMenuOverlay(buf, x_start, y_start, x_end, y_end);
        }
        if (s_batt_level.load(std::memory_order_relaxed) >= 0) {
            DrawBatteryRing(buf, x_start, y_start, x_end, y_end);
        }
        if (menu_page < 0 && s_volume_level.load(std::memory_order_relaxed) >= 0) {
            DrawVolumeOverlay(buf, x_start, y_start, x_end, y_end);
        }
        if (menu_page < 0) {
            DrawMicIndicator(buf, x_start, y_start, x_end, y_end);
        }
    }

    // Every exit from here must end in a flush-finished report, one way or the other.
    //
    // The renderer clears the flush-done bit, calls this, then waits on that bit with
    // portMAX_DELAY (esp_emote_gfx, gfx_render.c) - and the only thing that sets it is
    // emote_notify_flush_finished, which is reached only from the panel's on_color_trans_done
    // callback. So a block that never reaches the bus is not a dropped frame: the render task
    // waits for it forever, holding the graphics lock, and every caller of gfx_emote_lock
    // queues up behind it. The device keeps answering pings and WebSocket pongs the whole
    // time, because those are other tasks - so it looks alive and the screen is simply frozen
    // on one frame. Reporting completion here is safe: the bit is set before the renderer
    // reaches its wait, and a pre-set bit makes that wait return at once.
    if (panel == nullptr) {
        emote_notify_flush_finished(handle);
        return;
    }

    esp_err_t err = esp_lcd_panel_draw_bitmap(panel, x_start, y_start, x_end, y_end, data);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "draw_bitmap failed (%s) for (%d,%d)-(%d,%d); reporting flush done so the "
                      "render task is not left waiting for a transfer that never started",
                 esp_err_to_name(err), x_start, y_start, x_end, y_end);
        emote_notify_flush_finished(handle);
        return;
    }

    s_flush_count.fetch_add(1, std::memory_order_relaxed);
    s_last_flush_us.store(esp_timer_get_time(), std::memory_order_relaxed);
}

uint32_t GetFlushCount() {
    return s_flush_count.load(std::memory_order_relaxed);
}

int64_t GetMicrosecondsSinceLastFlush() {
    int64_t last = s_last_flush_us.load(std::memory_order_relaxed);
    if (last == 0) {
        return -1;  // nothing has been flushed yet; not the same as "a long time ago"
    }
    return esp_timer_get_time() - last;
}

// ============================================================================
// Graphics Initialization Functions
// ============================================================================

static emote_handle_t InitializeEmote(const esp_lcd_panel_handle_t panel, const int width,
                                      const int height) {
    if (!panel) {
        ESP_LOGE(TAG, "Invalid panel");
        return nullptr;
    }

    emote_config_t emote_cfg = {
        .flags =
            {
                .swap = true,
                .double_buffer = true,
                .buff_dma = false,
            },
        .gfx_emote =
            {
                .h_res = width,
                .v_res = height,
                .fps = 30,
            },
        .buffers =
            {
                .buf_pixels = static_cast<size_t>(width * 16),
            },
        .task =
            {
                .task_priority = 5,
                .task_stack = 6 * 1024,
                .task_affinity = 0,
                .task_stack_in_ext = false,
            },
        .flush_cb = OnFlushCallback,
        .user_data = (void*)panel,
    };

    emote_handle_t emote_handle = emote_init(&emote_cfg);
    if (!emote_handle) {
        ESP_LOGE(TAG, "Failed to initialize emote");
        return nullptr;
    }

    return emote_handle;
}

// ============================================================================
// EmoteDisplay Class Implementation
// ============================================================================

EmoteDisplay::EmoteDisplay(const esp_lcd_panel_handle_t panel,
                           const esp_lcd_panel_io_handle_t panel_io, const int width,
                           const int height) {
    emote_handle_ = InitializeEmote(panel, width, height);
    panel_ = panel;
    s_batt_handle = emote_handle_;

    const esp_lcd_panel_io_callbacks_t cbs = {
        .on_color_trans_done = OnFlushIoReady,
    };
    esp_lcd_panel_io_register_event_callbacks(panel_io, &cbs, emote_handle_);
}

EmoteDisplay::~EmoteDisplay() {
    if (s_batt_timer != nullptr) {
        esp_timer_stop(s_batt_timer);
        esp_timer_delete(s_batt_timer);
        s_batt_timer = nullptr;
    }
    s_batt_anim.store(false);
    if (s_batt_handle == emote_handle_) {
        s_batt_handle = nullptr;
    }
    if (emote_handle_) {
        emote_deinit(emote_handle_);
        emote_handle_ = nullptr;
    }
}

bool EmoteDisplay::SetEmotion(const char* const emotion) {
    ESP_LOGI(TAG, "SetEmotion: %s", emotion);
    if (emote_handle_ == nullptr || emotion == nullptr || strlen(emotion) == 0) {
        return false;
    }
    // The result was already being produced and discarded. An emotion the mounted asset pack
    // does not carry fails inside emote_set_emoji_animation, and callers had no way to find
    // out: an MCP tool, a server-driven emotion or a board's own avatar mapping all saw the
    // same silence as a success.
    esp_err_t err = emote_set_anim_emoji(emote_handle_, emotion);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "emotion \"%s\" not set: %s", emotion, esp_err_to_name(err));
        return false;
    }
    return true;
}

void EmoteDisplay::SetChatMessage(const char* const role, const char* const content) {
    ESP_LOGI(TAG, "SetChatMessage: %s, %s", role, content);
    if (emote_handle_ && content && strlen(content) > 0) {
        if ((std::strcmp(role, "system") == 0) && std::strstr(content, "xiaozhi.me")) {
            size_t len = strlen(content);
            char* new_content = new char[len + 1];
            strcpy(new_content, content);
            std::replace(new_content, new_content + len, static_cast<char>(0x0A),
                         static_cast<char>(0x20));
            emote_set_event_msg(emote_handle_, EMOTE_MGR_EVT_SYS, new_content);
            delete[] new_content;
        } else {
            emote_set_event_msg(emote_handle_, EMOTE_MGR_EVT_SPEAK, content);
        }
    }
}

void EmoteDisplay::SetStatus(const char* const status) {
    ESP_LOGI(TAG, "SetStatus: %s", status);
    if (emote_handle_ && status && strlen(status) > 0) {
        if (std::strcmp(status, Lang::Strings::LISTENING) == 0) {
            // O VU nativo do emote (EMOTE_MGR_EVT_LISTEN) é escondido por
            // qualquer outro evento (texto do STT, toast, emoção). O indicador
            // de mic agora é desenhado pelo overlay (SetMicIndicator).
        } else if (std::strcmp(status, Lang::Strings::STANDBY) == 0) {
            emote_set_event_msg(emote_handle_, EMOTE_MGR_EVT_IDLE, NULL);
        } else if (std::strcmp(status, Lang::Strings::SPEAKING) == 0) {
            emote_set_event_msg(emote_handle_, EMOTE_MGR_EVT_SPEAK, NULL);
        } else if (std::strcmp(status, Lang::Strings::ERROR) == 0) {
            emote_set_event_msg(emote_handle_, EMOTE_MGR_EVT_SET, NULL);
        }
    }
}

void EmoteDisplay::ShowNotification(const char* notification, int duration_ms) {
    ESP_LOGI(TAG, "ShowNotification: %s", notification);
    if (emote_handle_ && notification && strlen(notification) > 0) {
        emote_set_event_msg(emote_handle_, EMOTE_MGR_EVT_SYS, notification);
    }
}

void EmoteDisplay::UpdateStatusBar(bool update_all) {
    ESP_LOGD(TAG, "UpdateStatusBar: %s", update_all ? "true" : "false");
    if (!emote_handle_) {
        return;
    }
}

void EmoteDisplay::SetPowerSaveMode(bool on) {
    ESP_LOGI(TAG, "SetPowerSaveMode: %s", on ? "ON" : "OFF");
    if (emote_handle_ == nullptr || panel_ == nullptr) {
        return;
    }
    s_power_save_.store(on);
    // tela apagada: DISPOFF no painel (para de dirigir a matriz); o GRAM
    // mantém o último quadro e volta com DISPON, sem reinit.
    esp_lcd_panel_disp_on_off(panel_, !on);
}

void EmoteDisplay::SetVolumeSlider(int level, bool visible) {
    if (emote_handle_ == nullptr) {
        return;
    }
    int v = visible ? (level < 0 ? 0 : (level > 100 ? 100 : level)) : -1;
    if (s_volume_level.exchange(v) == v) {
        return;
    }
    // Força um refresh completo (o overlay é desenhado no flush; a animação
    // pode estar parada quando o overlay aparece/muda/esconde).
    if (emote_lock(emote_handle_) == ESP_OK) {
        emote_notify_all_refresh(emote_handle_);
        emote_unlock(emote_handle_);
    }
}

void EmoteDisplay::SetMicIndicator(bool visible) {
    if (emote_handle_ == nullptr) {
        return;
    }
    if (s_mic_visible.exchange(visible) == visible) {
        return;
    }
    if (!visible) {
        s_mic_level.store(0);
    }
    if (emote_lock(emote_handle_) == ESP_OK) {
        emote_notify_all_refresh(emote_handle_);
        emote_unlock(emote_handle_);
    }
}

void EmoteDisplay::SetMicLevel(int level) {
    if (emote_handle_ == nullptr || !s_mic_visible.load(std::memory_order_relaxed)) {
        return;
    }
    if (level < 0) {
        level = 0;
    } else if (level > 100) {
        level = 100;
    }
    const int prev = s_mic_level.exchange(level);
    if (s_power_save_.load(std::memory_order_relaxed)) {
        return;  // tela apagada: guarda o nível, sem forçar refresh
    }
    const int64_t now = esp_timer_get_time();
    const int64_t last = s_mic_last_refresh_us.load(std::memory_order_relaxed);
    // ~10 Hz no máximo, e só quando o nível muda de forma visível (ou a cada
    // 250 ms para o VU decair quando o som acaba).
    if (abs(level - prev) < 5 && (now - last) < 250000) {
        return;
    }
    s_mic_last_refresh_us.store(now, std::memory_order_relaxed);
    if (emote_lock(emote_handle_) == ESP_OK) {
        emote_notify_all_refresh(emote_handle_);
        emote_unlock(emote_handle_);
    }
}

void EmoteDisplay::SetBatteryRing(int level, bool charging, bool full) {
    if (emote_handle_ == nullptr) {
        return;
    }
    if (level < 0) {
        level = 0;
    } else if (level > 100) {
        level = 100;
    }
    const int st = full ? 2 : (charging ? 1 : 0);
    const bool changed = s_batt_level.exchange(level) != level ||
                         s_batt_state.exchange(st) != st;

    // Animação de pulso só enquanto carrega (10 Hz de refresh completo)
    const bool want_anim = (st == 1);
    if (want_anim && !s_batt_anim.exchange(true)) {
        if (s_batt_timer == nullptr) {
            esp_timer_create_args_t args = {};
            args.callback = BatteryAnimTick;
            args.arg = nullptr;
            args.dispatch_method = ESP_TIMER_TASK;
            args.name = "batt_anim";
            if (esp_timer_create(&args, &s_batt_timer) != ESP_OK) {
                s_batt_timer = nullptr;
            }
        }
        if (s_batt_timer != nullptr) {
            esp_timer_start_periodic(s_batt_timer, 100000);
        }
    } else if (!want_anim && s_batt_anim.exchange(false)) {
        if (s_batt_timer != nullptr) {
            esp_timer_stop(s_batt_timer);
        }
    }

    if (changed) {
        if (emote_lock(emote_handle_) == ESP_OK) {
            emote_notify_all_refresh(emote_handle_);
            emote_unlock(emote_handle_);
        }
    }
}

void EmoteDisplay::SetMenuState(int page, int brightness) {
    if (emote_handle_ == nullptr) {
        return;
    }
    bool changed = s_menu_page.exchange(page) != page;
    if (s_menu_brightness.exchange(brightness) != brightness) {
        changed = true;
    }
    if (changed) {
        if (emote_lock(emote_handle_) == ESP_OK) {
            emote_notify_all_refresh(emote_handle_);
            emote_unlock(emote_handle_);
        }
    }
}

void EmoteDisplay::SetMenuLanguage(int lang_index) {
    if (s_menu_lang.exchange(lang_index) == lang_index || emote_handle_ == nullptr) {
        return;
    }
    if (s_menu_page.load(std::memory_order_relaxed) == 3) {
        if (emote_lock(emote_handle_) == ESP_OK) {
            emote_notify_all_refresh(emote_handle_);
            emote_unlock(emote_handle_);
        }
    }
}

void EmoteDisplay::ShowWifiQr(const std::string& payload, const std::string& text) {
    if (emote_handle_ == nullptr) {
        return;
    }
    emote_set_anim_visible(emote_handle_, false);  // esconde os olhos
    if (!text.empty()) {
        emote_set_event_msg(emote_handle_, EMOTE_MGR_EVT_SYS, text.c_str());
    }
    emote_set_qrcode_data(emote_handle_, payload.c_str());
    if (emote_lock(emote_handle_) == ESP_OK) {
        emote_notify_all_refresh(emote_handle_);
        emote_unlock(emote_handle_);
    }
    ESP_LOGI(TAG, "Wi-Fi QR: %s", payload.c_str());
}

void EmoteDisplay::HideWifiQr() {
    if (emote_handle_ == nullptr) {
        return;
    }
    emote_set_obj_visible(emote_handle_, EMT_DEF_ELEM_QRCODE, false);
    emote_set_anim_visible(emote_handle_, true);
    if (emote_lock(emote_handle_) == ESP_OK) {
        emote_notify_all_refresh(emote_handle_);
        emote_unlock(emote_handle_);
    }
    ESP_LOGI(TAG, "Wi-Fi QR fechado");
}

void EmoteDisplay::SetPreviewImage(const void* image) {
    if (image) {
        ESP_LOGI(TAG, "SetPreviewImage: Preview image not supported, using default icon");
    }
}

bool EmoteDisplay::MountAssets(const char* partition_label) {
    if (emote_handle_ == nullptr || partition_label == nullptr) {
        return false;
    }
    const emote_data_t data = {
        .type = EMOTE_SOURCE_PARTITION,
        .source =
            {
                .partition_label = partition_label,
            },
        .flags =
            {
                .mmap_enable = true,
            },
    };
    return emote_mount_assets(emote_handle_, &data) == ESP_OK;
}

void EmoteDisplay::UnmountAssets() {
    if (emote_handle_ != nullptr) {
        emote_unmount_assets(emote_handle_);
    }
}

bool EmoteDisplay::GetAssetData(const std::string& name, const uint8_t*& data, size_t& size) {
    if (emote_handle_ == nullptr) {
        return false;
    }
    return emote_get_asset_data_by_name(emote_handle_, name.c_str(), &data, &size) == ESP_OK;
}

void EmoteDisplay::LoadAssets() {
    if (emote_handle_ != nullptr) {
        emote_load_assets(emote_handle_);
    }
}

void EmoteDisplay::SetTheme(Theme* const theme) { ESP_LOGI(TAG, "SetTheme: %p", theme); }

bool EmoteDisplay::Lock(const int timeout_ms) {
    (void)timeout_ms;
    return true;
}

void EmoteDisplay::Unlock() {}

bool EmoteDisplay::StopAnimDialog() {
    ESP_LOGI(TAG, "StopAnimDialog");
    if (emote_handle_) {
        // esp_err_t, where ESP_OK is 0: returned as bool it reports false on success and true on
        // failure. GetAssetData and SetEmotion compare against ESP_OK for the same reason.
        return emote_stop_anim_dialog(emote_handle_) == ESP_OK;
    }
    return false;
}

bool EmoteDisplay::InsertAnimDialog(const char* emoji_name, uint32_t duration_ms) {
    ESP_LOGI(TAG, "InsertAnimDialog: %s, %" PRIu32, emoji_name, duration_ms);
    if (emote_handle_ && emoji_name) {
        return emote_insert_anim_dialog(emote_handle_, emoji_name, duration_ms) == ESP_OK;
    }
    return false;
}

void EmoteDisplay::RefreshAll() {
    if (emote_handle_) {
        emote_notify_all_refresh(emote_handle_);
        return;
    }
}

}  // namespace emote
