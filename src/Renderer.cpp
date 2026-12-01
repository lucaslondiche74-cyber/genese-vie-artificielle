#include "Renderer.hpp"
#include <algorithm>
#include <cstdio>

namespace gen {

static const int SPEEDS[] = {1, 2, 4, 8, 16, 32, 64};
static const int NSPEEDS = sizeof(SPEEDS) / sizeof(*SPEEDS);
static const char* COLOR_MODES[] = {"lignée", "régime", "énergie", "génération", "espèce"};
static const int NCOLOR = 5;

static const Color C_TEXT = {225, 230, 240, 255};
static const Color C_DIM = {140, 150, 170, 255};
static const Color C_ACCENT = {255, 190, 90, 255};
static const Color C_HERB = {110, 220, 120, 255};
static const Color C_OMNI = {235, 210, 90, 255};
static const Color C_CARN = {240, 90, 80, 255};
static const Color C_SPEC = {180, 130, 255, 255};

static Color lerpColor(Color a, Color b, float t) {
    t = clampf(t, 0.f, 1.f);
    return {(unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t),
            (unsigned char)(a.b + (b.b - a.b) * t), (unsigned char)(a.a + (b.a - a.a) * t)};
}

static std::string fmt(const char* f, double v) {
    char buf[64];
    std::snprintf(buf, sizeof buf, f, v);
    return buf;
}

// ---------------------------------------------------------------------------
Renderer::Renderer(World& world, bool uncapped) : w(world) {
    unsigned flags = FLAG_WINDOW_RESIZABLE | FLAG_MSAA_4X_HINT | FLAG_WINDOW_HIGHDPI | FLAG_WINDOW_ALWAYS_RUN;
    if (!uncapped) flags |= FLAG_VSYNC_HINT;
    SetConfigFlags(flags);
    InitWindow(1600, 960, "Genèse — vie artificielle");
    SetTargetFPS(uncapped ? 0 : 60);

    // Police avec accents (Latin-1 + quelques symboles)
    const char* candidates[] = {"/System/Library/Fonts/Supplemental/Arial.ttf",
                                "/System/Library/Fonts/Supplemental/Verdana.ttf", "/Library/Fonts/Arial.ttf"};
    std::vector<int> cps;
    for (int c = 32; c < 256; ++c) cps.push_back(c);
    for (int c : {0x2014, 0x2013, 0x2020, 0x2605, 0x2604, 0x2192, 0x2022, 0x2030, 0x2026, 0x2190}) cps.push_back(c);
    for (const char* p : candidates) {
        if (FileExists(p)) {
            font = LoadFontEx(p, 32, cps.data(), (int)cps.size());
            if (font.texture.id != 0) {
                customFont = true;
                SetTextureFilter(font.texture, TEXTURE_FILTER_BILINEAR);
                break;
            }
        }
    }
    if (!customFont) font = GetFontDefault();

    Image img = GenImageColor(w.gw, w.gh, BLACK);
    for (auto& t : foodTex) {
        t = LoadTextureFromImage(img);
        SetTextureFilter(t, TEXTURE_FILTER_BILINEAR);
    }
    UnloadImage(img);
    foodPx.resize((size_t)w.gw * w.gh);
    buildAtlas();
    fitCamera();
}

// Chaque case de 64 px représente un carré de demi-côté 1,6 r centré sur la créature.
static constexpr int ATLAS_CELL = 64;
static constexpr float SPRITE_EXTENT = 1.6f;  // demi-côté du sprite, en rayons de créature

static float segDist(float px, float py, float ax, float ay, float bx, float by) {
    float vx = bx - ax, vy = by - ay, wx = px - ax, wy = py - ay;
    float t = clampf((wx * vx + wy * vy) / (vx * vx + vy * vy), 0.f, 1.f);
    float dx = wx - vx * t, dy = wy - vy * t;
    return std::sqrt(dx * dx + dy * dy);
}

void Renderer::buildAtlas() {
    const int C = ATLAS_CELL, W = C * 8;  // largeur puissance de 2 pour les mipmaps
    std::vector<Color> px((size_t)W * C, Color{255, 255, 255, 0});
    const float k = (C * 0.5f) / SPRITE_EXTENT;  // pixels par rayon
    const float R = k;                           // rayon du corps en pixels
    auto cover = [](float v) { return clampf(v + 0.5f, 0.f, 1.f); };  // anticrénelage
    for (int cell = 0; cell < SPR_COUNT; ++cell)
        for (int y = 0; y < C; ++y)
            for (int x = 0; x < C; ++x) {
                float fx = x + 0.5f - C * 0.5f, fy = y + 0.5f - C * 0.5f;
                float d = std::sqrt(fx * fx + fy * fy), a = 0.f;
                switch (cell) {
                    case SPR_BODY: a = cover(R - d); break;
                    case SPR_NOSE: a = 0.8f * cover(0.09f * R - segDist(fx, fy, 0, 0, 1.35f * R, 0)); break;
                    case SPR_FANGS:
                        for (float sgn : {-1.f, 1.f})
                            a = std::max(a, 0.9f * cover(0.09f * R - segDist(fx, fy, std::cos(0.55f * sgn) * R,
                                                                              std::sin(0.55f * sgn) * R,
                                                                              std::cos(0.19f * sgn) * 1.45f * R,
                                                                              std::sin(0.19f * sgn) * 1.45f * R)));
                        break;
                    case SPR_GLOW: { float t = clampf(1.f - d / (C * 0.5f), 0.f, 1.f); a = t * t; } break;
                    case SPR_RING: a = cover(0.08f * R - std::fabs(d - 1.15f * R)); break;
                }
                px[(size_t)y * W + cell * C + x].a = (unsigned char)(a * 255.f);
            }
    Image img{px.data(), W, C, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    atlas = LoadTextureFromImage(img);
    GenTextureMipmaps(&atlas);
    SetTextureFilter(atlas, TEXTURE_FILTER_TRILINEAR);
}

void Renderer::sprite(Sprite s, Vector2 p, float half, float rotDeg, Color tint) {
    Rectangle src{(float)(s * ATLAS_CELL), 0, (float)ATLAS_CELL, (float)ATLAS_CELL};
    DrawTexturePro(atlas, src, {p.x, p.y, 2 * half, 2 * half}, {half, half}, rotDeg, tint);
}

Renderer::~Renderer() {
    for (auto& t : foodTex) UnloadTexture(t);
    UnloadTexture(atlas);
    if (customFont) UnloadFont(font);
    CloseWindow();
}

void Renderer::fitCamera() {
    float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    cam.zoom = std::min(sw / w.cfg.worldW, sh / w.cfg.worldH) * 0.95f;
    cam.offset = {sw * 0.5f, sh * 0.5f};
    cam.target = {w.cfg.worldW * 0.5f, w.cfg.worldH * 0.5f};
    cam.rotation = 0;
}

void Renderer::text(const std::string& s, float x, float y, float size, Color col) {
    DrawTextEx(font, s.c_str(), {std::round(x), std::round(y)}, size, customFont ? 0.f : 1.f, col);
}

float Renderer::textWidth(const std::string& s, float size) {
    return MeasureTextEx(font, s.c_str(), size, customFont ? 0.f : 1.f).x;
}

void Renderer::panel(Rectangle r) {
    DrawRectangleRounded(r, 0.04f, 6, {12, 14, 22, 215});
    DrawRectangleRoundedLinesEx(r, 0.04f, 6, 1.f, {70, 80, 105, 200});
}

// ---------------------------------------------------------------------------
// Boucle principale
// ---------------------------------------------------------------------------
void Renderer::run(int shotFrame, const char* shotPath, int benchFrames) {
    int frame = 0;
    if (shotFrame > 0) { showHelp = false; turbo = true; }
    if (benchFrames > 0) showHelp = false;
    Timings sum;
    int summed = 0;
    double benchT0 = 0;
    while (!WindowShouldClose()) {
        ++frame;
        if (benchFrames > 0) {
            if (frame == 61) benchT0 = GetTime();
            if (frame > 60) {
                sum.sim += tm.sim; sum.food += tm.food; sum.world += tm.world; sum.ui += tm.ui; sum.present += tm.present;
                summed++;
            }
            if (frame > 60 + benchFrames) {
                double el = GetTime() - benchT0;
                std::printf("BENCH créatures=%zu images=%d ips=%.1f | sim %.2f  nourriture %.2f  monde %.2f  interface %.2f  "
                            "présentation %.2f ms\n",
                            w.creatures.size(), summed, summed / el, sum.sim / summed, sum.food / summed,
                            sum.world / summed, sum.ui / summed, sum.present / summed);
                break;
            }
        }
        if (shotFrame > 0 && frame == shotFrame - 5 && !w.creatures.empty()) {
            turbo = false;
            int best = 0;
            for (int i = 1; i < (int)w.creatures.size(); ++i)
                if (w.creatures[i].generation > w.creatures[best].generation) best = i;
            selectedId = w.creatures[best].id;
            cam.zoom *= 2.2f;
            cam.target = {w.creatures[best].pos.x, w.creatures[best].pos.y};
        }
        if (shotFrame > 0 && frame > shotFrame) {
            TakeScreenshot(shotPath ? shotPath : "capture.png");
            break;
        }
        handleInput();
        double t0 = GetTime();
        stepSim();
        double t1 = GetTime();
        updateFoodTexture();
        double t2 = GetTime();

        BeginDrawing();
        ClearBackground({8, 9, 13, 255});
        BeginMode2D(cam);
        drawWorld();
        EndMode2D();
        double t3 = GetTime();
        drawHUD();
        if (showTree) drawPhylogeny();
        if (showHelp) drawHelp();
        double t4 = GetTime();
        EndDrawing();
        double t5 = GetTime();

        auto ema = [](double& v, double x) { v = v * 0.9 + x * 1000.0 * 0.1; };
        if (benchFrames > 0) {  // valeurs brutes pour la mesure
            tm = {(t1 - t0) * 1000, (t2 - t1) * 1000, (t3 - t2) * 1000, (t4 - t3) * 1000, (t5 - t4) * 1000};
        } else {
            ema(tm.sim, t1 - t0); ema(tm.food, t2 - t1); ema(tm.world, t3 - t2); ema(tm.ui, t4 - t3); ema(tm.present, t5 - t4);
        }
    }
}

void Renderer::stepSim() {
    stepsLastFrame = 0;
    if (paused) return;
    double t0 = GetTime();
    if (turbo) {
        while (GetTime() - t0 < 0.014) {
            w.step();
            stepsLastFrame++;
        }
    } else {
        for (int i = 0; i < SPEEDS[speedIdx]; ++i) {
            w.step();
            stepsLastFrame++;
            if (GetTime() - t0 > 0.03) break;
        }
    }
}

void Renderer::handleInput() {
    if (GetScreenWidth() > 0 && IsWindowResized()) cam.offset = {GetScreenWidth() * 0.5f, GetScreenHeight() * 0.5f};

    if (IsKeyPressed(KEY_SPACE)) paused = !paused;
    if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD) || IsKeyPressed(KEY_PERIOD)) {
        turbo = false;
        speedIdx = std::min(NSPEEDS - 1, speedIdx + 1);
    }
    if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT) || IsKeyPressed(KEY_COMMA)) {
        turbo = false;
        speedIdx = std::max(0, speedIdx - 1);
    }
    if (IsKeyPressed(KEY_T)) turbo = !turbo;
    if (IsKeyPressed(KEY_C)) colorMode = (colorMode + 1) % NCOLOR;
    if (IsKeyPressed(KEY_H)) showHelp = !showHelp;
    if (IsKeyPressed(KEY_G)) showGraphs = !showGraphs;
    if (IsKeyPressed(KEY_P)) { showTree = !showTree; treeHover = -1; }
    if (IsKeyPressed(KEY_O)) showSocial = !showSocial;
    if (IsKeyPressed(KEY_F5)) {
        std::string err;
        w.note(w.save(savePath, &err) ? "Monde sauvegardé dans " + savePath : "⚠ Sauvegarde impossible : " + err);
    }
    if (IsKeyPressed(KEY_V)) { showTruth = !showTruth; foodTick = ~0ull; }
    if (showTree && IsKeyPressed(KEY_L)) { treeLivingOnly = !treeLivingOnly; treeScroll = 0; }
    if (IsKeyPressed(KEY_F)) follow = !follow && selectedId != 0;
    if (IsKeyPressed(KEY_HOME) || IsKeyPressed(KEY_ZERO)) { follow = false; fitCamera(); }
    if (IsKeyPressed(KEY_N)) w.spawnRandom(50);
    if (IsKeyPressed(KEY_R)) {
        w.reset(w.rng.next() % 1000000);
        selectedId = 0;
        follow = false;
    }
    if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressed(KEY_X)) { selectedId = 0; follow = false; }
    if (IsKeyPressed(KEY_TAB) && !w.creatures.empty()) {
        // Sélectionne le descendant de la plus longue lignée
        int best = 0;
        for (int i = 1; i < (int)w.creatures.size(); ++i)
            if (w.creatures[i].generation > w.creatures[best].generation) best = i;
        selectedId = w.creatures[best].id;
    }

    Vector2 mouse = GetMousePosition();
    Vector2 mw = GetScreenToWorld2D(mouse, cam);
    if (IsKeyPressed(KEY_M)) {
        Vec2 p{wrapf(mw.x, w.cfg.worldW), wrapf(mw.y, w.cfg.worldH)};
        w.meteor(p, 120.f);
        flashes.push_back({p, 120.f, GetTime()});
    }

    // Zoom vers le curseur
    float wheel = GetMouseWheelMove();
    if (showTree) {
        // L'arbre capte la molette et le clic ; le monde continue de tourner derrière.
        treeScroll -= wheel * 60.f;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && treeHover >= 0) focusSpecies(treeHover);
        mouseDown = false;
        wheel = 0;
    }
    if (wheel != 0) {
        cam.offset = mouse;
        cam.target = mw;
        cam.zoom = clampf(cam.zoom * std::pow(1.12f, wheel), 0.15f, 12.f);
    }
    // Déplacement : clic droit/milieu glissé, ou clavier
    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
        Vector2 d = GetMouseDelta();
        cam.target.x -= d.x / cam.zoom;
        cam.target.y -= d.y / cam.zoom;
        follow = false;
    }
    float pan = 600.f * GetFrameTime() / cam.zoom;
    if (IsKeyDown(KEY_W) || IsKeyDown(KEY_UP)) { cam.target.y -= pan; follow = false; }
    if (IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN)) { cam.target.y += pan; follow = false; }
    if (IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT)) { cam.target.x -= pan; follow = false; }
    if (IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT)) { cam.target.x += pan; follow = false; }

    // Sélection au clic gauche (hors glisser)
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !showTree) { mouseDown = true; pressPos = mouse; }
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && mouseDown) {
        mouseDown = false;
        if (std::fabs(mouse.x - pressPos.x) + std::fabs(mouse.y - pressPos.y) < 6) {
            Vec2 p{wrapf(mw.x, w.cfg.worldW), wrapf(mw.y, w.cfg.worldH)};
            int idx = w.pick(p, 14.f / cam.zoom);
            selectedId = idx >= 0 ? w.creatures[idx].id : 0;
            if (idx < 0) follow = false;
        }
    }

    // Si l'individu suivi meurt, on suit sa descendance
    if (selectedId != 0 && w.indexOf(selectedId) < 0) {
        uint32_t heir = 0;
        for (const auto& c : w.creatures)
            if (c.parentId == selectedId) { heir = c.id; break; }
        selectedId = heir;
        if (!heir) follow = false;
    }
    if (follow && selectedId) {
        int i = w.indexOf(selectedId);
        if (i >= 0) {
            cam.offset = {GetScreenWidth() * 0.5f, GetScreenHeight() * 0.5f};
            cam.target = {w.creatures[i].pos.x, w.creatures[i].pos.y};
        }
    }
    cam.target.x = clampf(cam.target.x, 0, w.cfg.worldW);
    cam.target.y = clampf(cam.target.y, 0, w.cfg.worldH);
}

// ---------------------------------------------------------------------------
// Monde
// ---------------------------------------------------------------------------
void Renderer::updateFoodTexture() {
    // La végétation évolue lentement : inutile de renvoyer la texture si le monde n'a pas
    // avancé, ni plus de 30 fois par seconde.
    double now = GetTime();
    if (w.tick == foodTick) return;
    bool reset = w.tick < foodTick && foodTick != ~0ull;
    if (!reset && foodTick != ~0ull && now - foodTime < 1.0 / 30.0) return;
    if (reset || soilPx.size() != foodPx.size()) {  // le sol ne change qu'avec un nouveau monde
        const Color soilDry = {34, 28, 22, 255}, soilRich = {22, 34, 28, 255};
        soilPx.resize(foodPx.size());
        for (size_t k = 0; k < soilPx.size(); ++k) soilPx[k] = lerpColor(soilDry, soilRich, w.fertility[k]);
    }
    foodTick = w.tick;
    foodTime = now;
    const float fleshR = 200, fleshG = 50, fleshB = 45;
    // Sorte A : vert ; sorte B : doré. Vue « vérité » (V) : les plantes toxiques en pourpre.
    const float leaf[3][3] = {{46, 168, 70}, {196, 176, 44}, {150, 40, 110}};
    const float invPlant = 1.f / w.cfg.plantMax, invMeat = 1.f / 12.f;
    for (size_t k = 0; k < foodPx.size(); ++k) {
        float tp = std::min(1.f, w.plant[k] * invPlant), tm = std::min(1.f, w.meat[k] * invMeat);
        const Color s0 = soilPx[k];
        const float* L = leaf[showTruth && !w.nourishing((int)k) ? 2 : w.kind[k]];
        float r = s0.r + (L[0] - s0.r) * tp, g = s0.g + (L[1] - s0.g) * tp, b = s0.b + (L[2] - s0.b) * tp;
        r += (fleshR - r) * tm; g += (fleshG - g) * tm; b += (fleshB - b) * tm;
        float tw = w.water[k];  // lacs : bleu profond
        r += (28 - r) * tw; g += (70 - g) * tw; b += (128 - b) * tw;
        float tmn = 0.85f * w.mountain[k];  // montagnes : gris bleuté
        r += (92 - r) * tmn; g += (98 - g) * tmn; b += (118 - b) * tmn;
        float tc = 0.45f * w.cover[k];  // fourrés : vert sombre bleuté
        r += (10 - r) * tc; g += (60 - g) * tc; b += (50 - b) * tc;
        float tk = 0.35f * std::min(1.f, w.marks[k] / w.cfg.markMax);  // marques au sol : violet
        r += (150 - r) * tk; g += (90 - g) * tk; b += (220 - b) * tk;
        foodPx[k] = {(unsigned char)r, (unsigned char)g, (unsigned char)b, 255};
    }
    foodCur ^= 1;
    UpdateTexture(foodTex[foodCur], foodPx.data());
}

Color Renderer::creatureColor(const Creature& c) const {
    float ef = clampf(c.energy / c.maxEnergy(), 0, 1);
    switch (colorMode) {
        case 1: return ColorFromHSV(120.f * (1.f - c.g.diet), 0.85f, 0.95f);
        case 2: return ColorFromHSV(ef * 130.f, 0.9f, 0.95f);
        case 3: return ColorFromHSV((float)((c.generation * 11) % 360), 0.75f, 0.95f);
        case 4: return ColorFromHSV(w.species[c.species].rep.hue, 0.8f, 0.95f);
        default: return ColorFromHSV(c.g.hue, 0.7f, 0.55f + 0.45f * ef);
    }
}

void Renderer::drawCreature(const Creature& c, bool detail) {
    const float r = c.radius(), half = r * SPRITE_EXTENT;
    const Vector2 p{c.pos.x, c.pos.y};
    const Color col = creatureColor(c);
    const float deg = c.angle * RAD2DEG;
    if (!detail) {  // vue lointaine : un simple disque
        sprite(SPR_BODY, p, half, 0, col);
        return;
    }
    if (c.signal[0] > 0.25f) {
        float g = r + 2.f + 5.f * c.signal[0];
        sprite(SPR_GLOW, p, g, 0, Fade(col, 0.35f));
    }
    sprite(SPR_BODY, p, half, 0, col);
    if (c.g.diet > 0.55f) sprite(SPR_FANGS, p, half, deg, {255, 230, 230, 255});
    else sprite(SPR_NOSE, p, half, deg, WHITE);
    if (c.attacking) sprite(SPR_RING, p, half, 0, {255, 60, 60, 255});
    else if (c.giving) sprite(SPR_RING, p, half, 0, {255, 215, 80, 255});  // don en cours
    else if (c.infected) sprite(SPR_RING, p, half * 0.8f, 0, {150, 220, 60, 230});  // malade
}

void Renderer::drawWorld() {
    Rectangle src{0, 0, (float)w.gw, (float)w.gh};
    Rectangle dst{0, 0, w.gw * w.cfg.cellSize, w.gh * w.cfg.cellSize};
    DrawTexturePro(foodTex[foodCur], src, dst, {0, 0}, 0, WHITE);
    DrawRectangleLinesEx({0, 0, w.cfg.worldW, w.cfg.worldH}, 2.f / cam.zoom, {90, 100, 130, 160});

    Vector2 tl = GetScreenToWorld2D({0, 0}, cam);
    Vector2 br = GetScreenToWorld2D({(float)GetScreenWidth(), (float)GetScreenHeight()}, cam);

    int sel = selectedId ? w.indexOf(selectedId) : -1;
    if (sel >= 0) {  // cône de vision
        const Creature& c = w.creatures[sel];
        Vector2 p{c.pos.x, c.pos.y};
        float a0 = (c.angle - c.g.fov * 0.5f) * RAD2DEG, a1 = (c.angle + c.g.fov * 0.5f) * RAD2DEG;
        DrawCircleSector(p, c.g.sense, a0, a1, 40, {255, 255, 200, 22});
        DrawCircleSectorLines(p, c.g.sense, a0, a1, 40, {255, 255, 200, 90});
    }

    // Petite faune : insectes (points pâles), gibier (brun), poissons (argentés)
    {
        static const Color fc[3] = {{235, 225, 140, 200}, {170, 110, 60, 255}, {190, 215, 235, 230}};
        static const float fr[3] = {1.2f, 2.6f, 2.0f};
        const bool showInsects = cam.zoom > 0.4f;
        for (const auto& f : w.fauna) {
            if (!f.alive || (f.type == World::INSECT && !showInsects)) continue;
            if (f.x < tl.x - 4 || f.x > br.x + 4 || f.y < tl.y - 4 || f.y > br.y + 4) continue;
            sprite(SPR_BODY, {f.x, f.y}, fr[f.type] * SPRITE_EXTENT, 0, fc[f.type]);
        }
    }

    // Niveau de détail : sous ~3 px de rayon à l'écran, les détails (nez, crocs, halo) sont invisibles.
    const bool detail = cam.zoom * 4.f >= 3.f;  // 4 = rayon d'une petite créature
    for (const auto& c : w.creatures) {
        float m = c.radius() * 2.f + 8.f;
        if (c.pos.x < tl.x - m || c.pos.x > br.x + m || c.pos.y < tl.y - m || c.pos.y > br.y + m) continue;
        drawCreature(c, detail);
    }

    if (sel >= 0) {
        const Creature& c = w.creatures[sel];
        Vector2 p{c.pos.x, c.pos.y};
        float pulse = 0.5f + 0.5f * std::sin((float)GetTime() * 6.f);
        DrawCircleLinesV(p, c.radius() + 5.f + 2.f * pulse, C_ACCENT);
        DrawCircleLinesV(p, c.radius() + 6.f + 2.f * pulse, C_ACCENT);
    }

    double now = GetTime();
    for (auto& f : flashes) {
        float t = (float)(now - f.t0);
        if (t > 1.5f) continue;
        float k = t / 1.5f;
        DrawCircleV({f.pos.x, f.pos.y}, f.radius * (0.3f + 0.9f * k), Fade({255, 170, 60, 255}, 0.45f * (1 - k)));
        DrawCircleLinesV({f.pos.x, f.pos.y}, f.radius * (0.5f + 1.2f * k), Fade(WHITE, 1 - k));
    }
    flashes.erase(std::remove_if(flashes.begin(), flashes.end(), [&](const Flash& f) { return now - f.t0 > 1.5; }),
                  flashes.end());
}

// ---------------------------------------------------------------------------
// Interface
// ---------------------------------------------------------------------------
void Renderer::drawHUD() {
    const float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    const StatSample* s = w.history.empty() ? nullptr : &w.history.back();

    // En-tête
    panel({12, 12, 520, 150});
    text("GENÈSE", 26, 20, 26, C_ACCENT);
    text("tick " + std::to_string(w.tick) + "   ·   " + w.seasonName() + " au nord", 140, 26, 17, C_TEXT);
    if (s) {
        float x = 26, y = 54;
        text("Population " + std::to_string(s->pop), x, y, 17, C_TEXT);
        text("herb. " + std::to_string(s->herb), x + 150, y, 17, C_HERB);
        text("omni. " + std::to_string(s->omni), x + 250, y, 17, C_OMNI);
        text("carn. " + std::to_string(s->carn), x + 350, y, 17, C_CARN);
        y += 22;
        text("Espèces " + std::to_string(s->speciesAlive) + " (" + std::to_string(s->speciesEstablished) +
                 " établies)   ·   génération max " + std::to_string(w.maxGeneration),
             x, y, 17, C_TEXT);
        y += 22;
        std::string spd = paused ? "PAUSE" : (turbo ? "TURBO" : "x" + std::to_string(SPEEDS[speedIdx]));
        text("Vitesse " + spd + "  (" + std::to_string(stepsLastFrame) + " ticks/image)   ·   " +
                 std::to_string(GetFPS()) + " ips   ·   " + std::to_string(w.threadCount()) + " threads   ·   " +
                 COLOR_MODES[colorMode],
             x, y, 15, C_DIM);
        y += 20;
        text("sim " + fmt("%.1f", tm.sim) + " ms  ·  monde " + fmt("%.1f", tm.world + tm.food) + " ms  ·  interface " +
                 fmt("%.1f", tm.ui) + " ms  ·  présentation " + fmt("%.1f", tm.present) + " ms",
             x, y, 13, C_DIM);
    }

    // Colonne de droite : inspecteur ou espèces
    const float pw = 360;
    Rectangle right{sw - pw - 12, 12, pw, sh - 24 - (showGraphs ? 190.f : 0.f)};
    int sel = selectedId ? w.indexOf(selectedId) : -1;
    if (sel >= 0) drawInspector(w.creatures[sel], right);
    else drawSpeciesPanel(right);

    if (showGraphs) drawGraphs({12, sh - 190, sw - 24, 178});
    float evH = drawEvents(12, 172);
    if (showSocial) drawObservatory(12, 172 + evH + (evH > 0 ? 10.f : 0.f));
}

float Renderer::drawEvents(float x, float y) {
    int n = std::min<int>(7, (int)w.events.size());
    if (n == 0) return 0.f;
    float h = 30 + n * 20.f;
    panel({x, y, 470, h});
    text("Chronique", x + 14, y + 8, 16, C_ACCENT);
    for (int i = 0; i < n; ++i) {
        const Event& e = w.events[i];
        Color c = i == 0 ? C_TEXT : (e.text.rfind("★", 0) == 0 ? C_ACCENT : C_DIM);
        std::string line = "[" + std::to_string(e.tick) + "] " + e.text;
        if (textWidth(line, 14) > 440) {
            while (line.size() > 4 && textWidth(line + "…", 14) > 440) {
                line.pop_back();
                while (!line.empty() && ((unsigned char)line.back() & 0xC0) == 0x80) line.pop_back();  // UTF-8
                if (!line.empty() && ((unsigned char)line.back() & 0xC0) == 0xC0) line.pop_back();
            }
            line += "…";
        }
        text(line, x + 14, y + 30 + i * 20.f, 14, c);
    }
    return h;
}

void Renderer::drawObservatory(float x, float y) {
    const auto& h = w.history;
    if (h.empty()) return;
    const StatSample& s = h.back();
    const float pw = 470, rowH = 28;
    struct Row {
        const char* label;
        std::string value;
        float (*series)(const StatSample&);
        float maxV;
        Color col;
    };
    auto pct = [](float v) { return fmt("%.0f %%", 100.0 * v); };
    std::vector<Row> rows = {
        {"Vie en groupe", fmt("parenté ×%.1f", s.kinAggregation) + fmt("  (tous ×%.1f)", s.allAggregation),
         [](const StatSample& q) { return q.kinAggregation; }, 6.f, C_HERB},
        {"Chasse à plusieurs", pct(s.coopKill) + "  des mises à mort",
         [](const StatSample& q) { return q.coopKill; }, 1.f, C_CARN},
        {"Attaques sur les siens", pct(s.intraAttack) + "  (hasard " + pct(s.contactKin) + ")",
         [](const StatSample& q) { return q.intraAttack; }, 1.f, {240, 140, 90, 255}},
        {"Dons", fmt("%.1f ‰", s.giftRate) + "  · aux siens " + pct(s.giftKin) + " · réciproques " + pct(s.giftReciprocal),
         [](const StatSample& q) { return q.giftRate; }, 10.f, {250, 205, 90, 255}},
        {"Sens des signaux", fmt("%.2f", s.signalMeaning) + "  (0 = bruit, 1 = parfait)",
         [](const StatSample& q) { return q.signalMeaning; }, 1.f, C_SPEC},
        {"Marquage du sol", pct(s.markRate) + "  des créatures",
         [](const StatSample& q) { return q.markRate; }, 1.f, {170, 120, 240, 255}},
        {"Faune", fmt("insectes %.0f", (double)s.insects) + fmt(" · gibier %.0f", (double)s.game) + fmt(" · poissons %.0f", (double)s.fish) +
                      fmt(" · prises %.0f", (double)(s.caught[0] + s.caught[1] + s.caught[2])) + fmt(" · soif %.0f %%", 100.0 * s.thirsty),
         [](const StatSample& q) { return (float)q.game; }, 1500.f, {170, 110, 60, 255}},
        {"Maladies", fmt("%.0f %% malades", 100.0 * s.prevalence) + fmt(" · virulence %.2f", s.avgVirulence) +
                         fmt(" · diversité %.2f", s.markerDiversity),
         [](const StatSample& q) { return q.prevalence; }, 0.5f, {150, 220, 60, 255}},
        {"Dialectes régionaux", fmt("écart %.3f", s.dialect) + fmt("  (hasard %.3f)", s.dialectChance),
         [](const StatSample& q) { return q.dialectChance > 0 ? q.dialect / q.dialectChance : 0.f; }, 4.f, {255, 150, 200, 255}},
        {"Cerveau", fmt("%.1f neurones", s.avgNeurons) + fmt("  · plasticité %.2f", s.avgPlasticity),
         [](const StatSample& q) { return q.avgNeurons; }, (float)NHID_MAX, {120, 200, 255, 255}},
        {"Choix de nourriture", fmt("%.0f %% bonnes", 100.0 * s.foodChoice) + fmt(" (hasard %.0f %%)", 100.0 * s.foodChance) +
                                    (s.choiceSample >= 10 ? fmt(" · jeunes %.0f %%", 100.0 * s.choiceYoung) + fmt(" → adultes %.0f %%", 100.0 * s.choiceOld)
                                                          : std::string("")),
         [](const StatSample& q) { return q.foodChoice; }, 1.f, {200, 230, 90, 255}},
        {"Apprentissage", (s.learningIndex > 0 ? fmt("×%.2f sur une vie", s.learningIndex) : std::string("pas encore mesurable")) +
                              fmt("  · enfance %.0f ticks", s.avgMaturity),
         [](const StatSample& q) { return q.learningIndex; }, 2.f, {120, 240, 200, 255}},
    };
    float ph = 54 + rows.size() * rowH;
    panel({x, y, pw, ph});
    text("Observatoire social", x + 14, y + 8, 16, C_ACCENT);
    std::string ms = "jalons " + std::to_string(w.milestonesDone()) + " / " + std::to_string(w.milestonesTotal());
    text(ms, x + pw - 14 - textWidth(ms, 13), y + 11, 13, w.milestonesDone() ? C_ACCENT : C_DIM);
    text("indicateurs mesurés, jamais imposés · O pour masquer", x + 14, y + 28, 12, C_DIM);
    const int n = std::min<int>((int)h.size(), 160);
    const size_t start = h.size() - n;
    const float sx = x + pw - 14 - 150, sw = 150;
    for (size_t r = 0; r < rows.size(); ++r) {
        float ry = y + 50 + r * rowH;
        text(rows[r].label, x + 14, ry, 14, C_TEXT);
        text(rows[r].value, x + 14, ry + 16, 12, C_DIM);
        DrawRectangleRec({sx, ry + 2, sw, rowH - 8}, {30, 34, 48, 160});
        for (int i = 1; i < n; ++i) {
            float a = clampf(rows[r].series(h[start + i - 1]) / rows[r].maxV, 0, 1);
            float b = clampf(rows[r].series(h[start + i]) / rows[r].maxV, 0, 1);
            float x0 = sx + sw * (i - 1) / (float)(n - 1), x1 = sx + sw * i / (float)(n - 1);
            float y0 = ry + rowH - 7 - a * (rowH - 10), y1 = ry + rowH - 7 - b * (rowH - 10);
            DrawLineV({x0, y0}, {x1, y1}, rows[r].col);
        }
    }
}

void Renderer::drawGraphs(Rectangle r) {
    panel(r);
    const auto& h = w.history;
    text("Population", r.x + 14, r.y + 8, 15, C_TEXT);
    text("— totale", r.x + 110, r.y + 8, 14, C_TEXT);
    text("— herbivores", r.x + 180, r.y + 8, 14, C_HERB);
    text("— omnivores", r.x + 280, r.y + 8, 14, C_OMNI);
    text("— carnivores", r.x + 375, r.y + 8, 14, C_CARN);
    text("— espèces vivantes (échelle droite)", r.x + 480, r.y + 8, 14, C_SPEC);
    if (h.size() < 2) return;

    float x0 = r.x + 50, gwid = r.width - 100, y0 = r.y + r.height - 14, gh = r.height - 46;
    int n = std::min<int>((int)h.size(), (int)gwid);
    size_t start = h.size() - n;
    int maxPop = 10, maxSp = 5;
    for (size_t i = start; i < h.size(); ++i) {
        maxPop = std::max(maxPop, h[i].pop);
        maxSp = std::max(maxSp, h[i].speciesAlive);
    }
    for (int g = 0; g <= 4; ++g) {
        float y = y0 - gh * g / 4.f;
        DrawLineV({x0, y}, {x0 + gwid, y}, {60, 70, 90, 90});
        text(std::to_string(maxPop * g / 4), r.x + 8, y - 8, 12, C_DIM);
        text(std::to_string(maxSp * g / 4), x0 + gwid + 8, y - 8, 12, C_SPEC);
    }
    auto X = [&](int i) { return x0 + gwid * (float)i / (float)(n - 1); };
    auto Y = [&](float v, float m) { return y0 - gh * v / m; };
    for (int i = 1; i < n; ++i) {
        const StatSample &a = h[start + i - 1], &b = h[start + i];
        DrawLineV({X(i - 1), Y(a.speciesAlive, maxSp)}, {X(i), Y(b.speciesAlive, maxSp)}, Fade(C_SPEC, 0.7f));
        DrawLineV({X(i - 1), Y(a.herb, maxPop)}, {X(i), Y(b.herb, maxPop)}, C_HERB);
        DrawLineV({X(i - 1), Y(a.omni, maxPop)}, {X(i), Y(b.omni, maxPop)}, C_OMNI);
        DrawLineV({X(i - 1), Y(a.carn, maxPop)}, {X(i), Y(b.carn, maxPop)}, C_CARN);
        DrawLineEx({X(i - 1), Y(a.pop, maxPop)}, {X(i), Y(b.pop, maxPop)}, 1.5f, C_TEXT);
    }
    text("tick " + std::to_string(h[start].tick), x0, r.y + 26, 12, C_DIM);
    std::string last = "tick " + std::to_string(h.back().tick);
    text(last, x0 + gwid - textWidth(last, 12), r.y + 26, 12, C_DIM);
}

void Renderer::drawSpeciesPanel(Rectangle r) {
    double now = GetTime();
    if (now - topSpeciesTime > 0.25 || topSpeciesTime < 0) {
        topSpeciesTime = now;
        topSpecies.clear();
        for (int i = 0; i < (int)w.species.size(); ++i)
            if (w.species[i].alive > 0) topSpecies.push_back(i);
        auto cmp = [&](int a, int b) { return w.species[a].alive > w.species[b].alive; };
        size_t k = std::min<size_t>(16, topSpecies.size());
        std::partial_sort(topSpecies.begin(), topSpecies.begin() + k, topSpecies.end(), cmp);
        topSpecies.resize(k);
    }
    std::vector<const Species*> alive;
    for (int i : topSpecies)
        if (i < (int)w.species.size() && w.species[i].alive > 0) alive.push_back(&w.species[i]);
    int rows = std::min<int>((int)alive.size(), std::max(1, (int)((r.height - 60) / 40)));
    rows = std::min(rows, 16);
    Rectangle pr{r.x, r.y, r.width, 50 + rows * 40.f};
    panel(pr);
    text("Espèces dominantes", r.x + 14, r.y + 10, 18, C_ACCENT);
    text("clic : inspecter une créature", r.x + 180, r.y + 13, 13, C_DIM);
    for (int i = 0; i < rows; ++i) {
        const Species* s = alive[i];
        float y = r.y + 42 + i * 40.f;
        DrawCircleV({r.x + 24, y + 12}, 8, ColorFromHSV(s->rep.hue, 0.8f, 0.95f));
        Color dc = s->rep.diet < 0.35f ? C_HERB : (s->rep.diet < 0.65f ? C_OMNI : C_CARN);
        text(s->name, r.x + 42, y, 17, C_TEXT);
        text(std::to_string(s->alive), r.x + r.width - 14 - textWidth(std::to_string(s->alive), 17), y, 17, C_TEXT);
        std::string sub = std::string(dietLabel(s->rep.diet)) + " · taille " + fmt("%.1f", s->rep.size) +
                          " · âge " + std::to_string(w.tick - s->born);
        if (s->parent >= 0) sub += " · ← " + w.species[s->parent].name;
        text(sub, r.x + 42, y + 19, 13, dc);
    }
}

void Renderer::drawInspector(const Creature& c, Rectangle r) {
    panel(r);
    const Species& sp = w.species[c.species];
    float x = r.x + 14, y = r.y + 10;
    DrawCircleV({x + 10, y + 12}, 9, creatureColor(c));
    text(sp.name, x + 28, y, 22, C_ACCENT);
    text("#" + std::to_string(c.id), r.x + r.width - 14 - textWidth("#" + std::to_string(c.id), 15), y + 5, 15, C_DIM);
    y += 30;
    Color dc = c.g.diet < 0.35f ? C_HERB : (c.g.diet < 0.65f ? C_OMNI : C_CARN);
    text(std::string(dietLabel(c.g.diet)) + "  ·  génération " + std::to_string(c.generation) + "  ·  âge " +
             std::to_string(c.age),
         x, y, 15, dc);
    y += 26;

    auto bar = [&](const char* label, float v, Color col) {
        text(label, x, y, 14, C_DIM);
        Rectangle b{x + 70, y + 3, r.width - 98, 11};
        DrawRectangleRec(b, {40, 45, 60, 255});
        DrawRectangleRec({b.x, b.y, b.width * clampf(v, 0, 1), b.height}, col);
        y += 20;
    };
    bar("Énergie", c.energy / c.maxEnergy(), {250, 200, 70, 255});
    bar("Santé", c.health, {90, 220, 140, 255});
    y += 4;

    auto row = [&](const std::string& a, const std::string& b) {
        text(a, x, y, 14, C_DIM);
        text(b, x + 150, y, 14, C_TEXT);
        y += 18;
    };
    row("Taille", fmt("%.2f", c.g.size));
    row("Vitesse max", fmt("%.2f", c.g.speed));
    row("Vision", fmt("%.0f", c.g.sense) + "  ·  champ " + fmt("%.0f°", c.g.fov * RAD2DEG));
    row("Régime (0→1)", fmt("%.2f", c.g.diet));
    row("Seuil / investiss.", fmt("%.0f%%", c.g.reproFrac * 100) + " / " + fmt("%.0f%%", c.g.investFrac * 100));
    row("Sexualité", fmt("%.0f%%", c.g.sexual * 100));
    row("Taux de mutation", fmt("%.3f", c.g.mutRate));
    row("Cerveau", std::to_string(c.g.neurons) + " neurones · plasticité " + fmt("%.2f", c.g.plasticity()));
    row("Enfance", fmt("%.0f ticks", c.g.maturity));
    row("Immunité", fmt("type %.2f", c.g.marker) +
                        (c.infected ? fmt(" · MALADE (virulence %.2f)", c.virulence) : (c.immune ? std::string(" · immunisé") : std::string(""))));
    row("Descendants / proies", std::to_string(c.children) + " / " + std::to_string(c.kills));
    {
        int friends = 0, foes = 0;
        for (const auto& m : c.mem)
            if (m.id && std::fabs(m.score) > 0.02f) { friends += m.score > 0; foes += m.score < 0; }
        row("Dons / souvenirs", std::to_string(c.gifts) + " / " + std::to_string(friends) + " amis, " +
                                    std::to_string(foes) + " ennemis");
    }
    if (sp.parent >= 0) row("Espèce mère", w.species[sp.parent].name);
    y += 6;
    text(follow ? "F : arrêter de suivre   ·   X : désélectionner" : "F : suivre   ·   X : désélectionner", x, y, 13,
         C_DIM);
    y += 24;

    float bh = r.y + r.height - y - 10;
    if (bh > 160) drawBrain(c, {r.x + 6, y, r.width - 12, bh});
}

void Renderer::drawBrain(const Creature& c, Rectangle r) {
    text("Cerveau (activations en direct)", r.x + 8, r.y, 15, C_ACCENT);
    float top = r.y + 26, hgt = r.height - 32;
    float xi = r.x + 74, xh = r.x + r.width * 0.55f, xo = r.x + r.width - 92;
    auto yIn = [&](int i) { return top + hgt * (i + 0.5f) / (float)NIN; };
    const int nh = c.g.neurons;
    auto yHid = [&](int h) { return top + hgt * (h + 0.5f) / (float)nh; };
    auto yOut = [&](int o) { return top + hgt * (o + 0.5f) / (float)NOUT; };
    auto actCol = [](float v) {
        return v >= 0 ? lerpColor({50, 55, 70, 255}, {255, 165, 60, 255}, v)
                      : lerpColor({50, 55, 70, 255}, {80, 160, 255, 255}, -v);
    };
    const Brain& b = c.brain;

    for (int h = 0; h < nh; ++h)
        for (int i = 0; i < NIN; ++i) {
            float v = b.wi[h * NIN + i];  // connexions apprises (plastiques)
            float sig = std::fabs(v * b.in[i]);
            if (std::fabs(v) < 0.7f) continue;
            Color col = v > 0 ? Color{255, 165, 60, 255} : Color{80, 160, 255, 255};
            DrawLineV({xi, yIn(i)}, {xh, yHid(h)}, Fade(col, clampf(0.05f + sig * 0.5f, 0.05f, 0.7f)));
        }
    for (int o = 0; o < NOUT; ++o)
        for (int h = 0; h < nh; ++h) {
            float v = b.wo[o * NHID_MAX + h];
            float sig = std::fabs(v * b.hid[h]);
            if (std::fabs(v) < 0.5f) continue;
            Color col = v > 0 ? Color{255, 165, 60, 255} : Color{80, 160, 255, 255};
            DrawLineV({xh, yHid(h)}, {xo, yOut(o)}, Fade(col, clampf(0.05f + sig * 0.5f, 0.05f, 0.8f)));
        }
    for (int i = 0; i < NIN; ++i) {
        DrawCircleV({xi, yIn(i)}, 5, actCol(b.in[i]));
        const float fs = std::min(12.f, hgt / (float)NIN * 1.15f);  // police adaptée à l'espacement
        text(INPUT_NAMES[i], r.x + 4, yIn(i) - fs * 0.55f, fs, C_DIM);
    }
    for (int h = 0; h < nh; ++h) DrawCircleV({xh, yHid(h)}, 6, actCol(b.hid[h]));
    for (int o = 0; o < NOUT; ++o) {
        DrawCircleV({xo, yOut(o)}, 8, actCol(b.out[o]));
        text(OUTPUT_NAMES[o], xo + 13, yOut(o) - 8, 13, b.out[o] > 0 ? C_TEXT : C_DIM);
    }
}

// ---------------------------------------------------------------------------
// Arbre phylogénétique
// Chaque espèce est une ligne horizontale, de sa naissance à son extinction (ou à
// aujourd'hui). Un trait vertical la relie à l'espèce mère au moment où elle s'en détache.
// ---------------------------------------------------------------------------
void Renderer::focusSpecies(int sp) {
    for (const auto& c : w.creatures) {
        if (c.species != sp) continue;
        selectedId = c.id;
        follow = true;
        cam.zoom = std::max(cam.zoom, 1.5f);
        showTree = false;
        return;
    }
}

void Renderer::drawPhylogeny() {
    const float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
    const auto& S = w.species;
    const int n = (int)S.size();
    Rectangle r{16, 16, sw - 32, sh - 32};
    DrawRectangleRec({0, 0, sw, sh}, {0, 0, 0, 120});
    DrawRectangleRounded(r, 0.015f, 6, {10, 12, 19, 245});
    DrawRectangleRoundedLinesEx(r, 0.015f, 6, 1.f, {70, 80, 105, 220});

    // 1. Filtrage : les espèces qui comptent, plus tous leurs ancêtres pour garder l'arbre connexe.
    //    Une espèce a toujours un id plus grand que sa mère : un parcours décroissant suffit.
    std::vector<char> liveDesc(n, 0), incl(n, 0), hl(n, 0);
    for (int s = n - 1; s >= 0; --s) {
        if (S[s].alive > 0) liveDesc[s] = 1;
        if (liveDesc[s] && S[s].parent >= 0) liveDesc[S[s].parent] = 1;
    }
    for (int s = n - 1; s >= 0; --s) {
        bool base = treeLivingOnly ? (S[s].alive >= 5 || (S[s].established && liveDesc[s])) : S[s].established;
        if (base) incl[s] = 1;
        if (incl[s] && S[s].parent >= 0) incl[S[s].parent] = 1;
    }
    int selIdx = selectedId ? w.indexOf(selectedId) : -1;
    if (selIdx >= 0)  // lignée de la créature sélectionnée
        for (int s = w.creatures[selIdx].species; s >= 0; s = S[s].parent) hl[s] = 1, incl[s] = 1;

    // 2. Ordre des lignes : parcours en profondeur (les filles juste sous leur mère).
    std::vector<int> head(n, -1), sib(n, -1), roots, lane(n, -1), order;
    for (int s = n - 1; s >= 0; --s) {
        if (!incl[s]) continue;
        if (S[s].parent >= 0 && incl[S[s].parent]) { sib[s] = head[S[s].parent]; head[S[s].parent] = s; }
        else roots.push_back(s);
    }
    std::reverse(roots.begin(), roots.end());
    std::vector<int> stack;
    for (int root : roots) {
        stack.push_back(root);
        while (!stack.empty()) {
            int s = stack.back();
            stack.pop_back();
            lane[s] = (int)order.size();
            order.push_back(s);
            std::vector<int> kids;
            for (int k = head[s]; k >= 0; k = sib[k]) kids.push_back(k);
            for (auto it = kids.rbegin(); it != kids.rend(); ++it) stack.push_back(*it);
        }
    }

    // En-tête
    int nLive = 0, nExt = 0;
    for (int s : order) (S[s].alive > 0 ? nLive : nExt)++;
    text("Arbre phylogénétique", r.x + 20, r.y + 14, 24, C_ACCENT);
    text(std::string(treeLivingOnly ? "lignées vivantes" : "toutes les espèces établies") + "  ·  " +
             std::to_string(nLive) + " vivantes, " + std::to_string(nExt) + " éteintes  ·  " +
             std::to_string(n) + " espèces apparues depuis le début",
         r.x + 270, r.y + 21, 15, C_TEXT);
    std::string hint = "L : vivantes / toutes   ·   C : couleurs   ·   molette : défiler   ·   clic : suivre   ·   P : fermer";
    text(hint, r.x + r.width - 20 - textWidth(hint, 13), r.y + 48, 13, C_DIM);
    if (order.empty()) {
        text("Aucune espèce établie pour l'instant : laisse le monde évoluer un peu.", r.x + 20, r.y + 90, 17, C_DIM);
        treeHover = -1;
        return;
    }

    // 3. Géométrie
    const float labelW = 190.f;
    Rectangle area{r.x + 20, r.y + 76, r.width - 40 - labelW, r.height - 120};
    const float laneH = clampf(area.height / (float)order.size(), 4.f, 20.f);
    const float contentH = laneH * order.size();
    treeScroll = clampf(treeScroll, 0.f, std::max(0.f, contentH - area.height));
    const double t0 = 0, t1 = std::max<double>(1.0, (double)w.tick);
    auto X = [&](double t) { return area.x + (float)((t - t0) / (t1 - t0)) * area.width; };
    auto Y = [&](int s) { return area.y + lane[s] * laneH + laneH * 0.5f - treeScroll; };
    int maxPeak = 1;
    for (int s : order) maxPeak = std::max(maxPeak, S[s].peak);
    auto colorOf = [&](int s) {
        const Species& sp = S[s];
        float v = sp.alive > 0 ? 0.95f : 0.45f;
        if (colorMode == 1) return ColorFromHSV(120.f * (1.f - sp.rep.diet), 0.8f, v);
        return ColorFromHSV(sp.rep.hue, sp.alive > 0 ? 0.7f : 0.35f, v);
    };

    // Axe du temps
    for (int g = 0; g <= 5; ++g) {
        float x = area.x + area.width * g / 5.f;
        DrawLineV({x, area.y}, {x, area.y + area.height}, {50, 58, 78, 120});
        std::string lbl = "tick " + std::to_string((uint64_t)(t1 * g / 5));
        text(lbl, x - textWidth(lbl, 12) * 0.5f, area.y + area.height + 8, 12, C_DIM);
    }

    // 4. Dessin (découpé à la zone de l'arbre)
    Vector2 mouse = GetMousePosition();
    treeHover = -1;
    BeginScissorMode((int)area.x - 6, (int)area.y, (int)(area.width + labelW + 12), (int)area.height);
    for (int s : order) {  // filiations d'abord, sous les lignes
        int p = S[s].parent;
        if (p < 0 || !incl[p]) continue;
        float x = X((double)S[s].born), y0 = Y(p), y1 = Y(s);
        if (std::max(y0, y1) < area.y || std::min(y0, y1) > area.y + area.height) continue;
        DrawLineEx({x, y0}, {x, y1}, hl[s] ? 2.f : 1.f, hl[s] ? C_ACCENT : Fade(colorOf(s), 0.55f));
    }
    for (int s : order) {
        float y = Y(s);
        if (y < area.y - laneH || y > area.y + area.height + laneH) continue;
        const Species& sp = S[s];
        bool alive = sp.alive > 0;
        float x0 = X((double)sp.born), x1 = X(alive ? t1 : (double)sp.extinct);
        x1 = std::max(x1, x0 + 1.f);
        float th = std::min(laneH * 0.8f, 1.f + 6.f * std::sqrt((float)sp.peak / maxPeak));
        Color col = colorOf(s);
        if (hl[s]) DrawLineEx({x0, y}, {x1, y}, th + 3.f, C_ACCENT);
        DrawLineEx({x0, y}, {x1, y}, th, col);
        if (alive) {
            DrawCircleV({x1, y}, std::min(laneH * 0.5f, 2.f + 4.f * std::sqrt((float)sp.alive / maxPeak)), col);
            if (laneH >= 11.f)
                text(sp.name + "  " + std::to_string(sp.alive), x1 + 8, y - 7, 13, hl[s] ? C_ACCENT : C_TEXT);
        } else {
            DrawLineEx({x1, y - th}, {x1, y + th}, 1.f, Fade(col, 0.8f));
        }
        bool over = mouse.y >= y - laneH * 0.5f && mouse.y < y + laneH * 0.5f && mouse.x >= x0 - 4 &&
                    mouse.x <= (alive ? x1 + labelW : x1 + 4) && mouse.y >= area.y && mouse.y <= area.y + area.height;
        if (over) treeHover = s;
    }
    EndScissorMode();

    // Barre de défilement
    if (contentH > area.height) {
        float bh = area.height * area.height / contentH;
        float by = area.y + (area.height - bh) * (treeScroll / (contentH - area.height));
        DrawRectangleRounded({r.x + r.width - 10, by, 4, bh}, 1.f, 4, {120, 130, 160, 160});
    }

    // 5. Infobulle
    if (treeHover >= 0) {
        const Species& sp = S[treeHover];
        std::vector<std::pair<std::string, Color>> lines;
        lines.push_back({sp.name + "  (" + dietLabel(sp.rep.diet) + ")", C_ACCENT});
        lines.push_back({"apparue au tick " + std::to_string(sp.born) +
                             (sp.parent >= 0 ? ", issue des " + S[sp.parent].name : ", génération spontanée"),
                         C_TEXT});
        if (sp.alive > 0)
            lines.push_back({"vivante : " + std::to_string(sp.alive) + " individus", C_HERB});
        else
            lines.push_back({"éteinte au tick " + std::to_string(sp.extinct) + " après " +
                                 std::to_string(sp.extinct - sp.born) + " ticks", C_CARN});
        lines.push_back({"pic " + std::to_string(sp.peak) + "  ·  " + std::to_string(sp.totalBorn) + " individus en tout",
                         C_DIM});
        lines.push_back({"souche : taille " + fmt("%.2f", sp.rep.size) + " · vitesse " + fmt("%.2f", sp.rep.speed) +
                             " · vision " + fmt("%.0f", sp.rep.sense) + " · régime " + fmt("%.2f", sp.rep.diet),
                         C_DIM});
        if (sp.alive > 0) lines.push_back({"clic : suivre un individu", C_DIM});
        float tw = 0;
        for (auto& l : lines) tw = std::max(tw, textWidth(l.first, 14));
        float bw = tw + 24, bh = 14 + lines.size() * 19.f;
        float bx = std::min(mouse.x + 16, sw - bw - 8), by = std::min(mouse.y + 16, sh - bh - 8);
        panel({bx, by, bw, bh});
        for (size_t i = 0; i < lines.size(); ++i) text(lines[i].first, bx + 12, by + 8 + i * 19.f, 14, lines[i].second);
    }
}

void Renderer::drawHelp() {
    const char* lines[] = {
        "Espace              pause / reprise",
        "+ / -               vitesse (x1 à x64)",
        "T                   mode turbo (maximum)",
        "Molette / clic droit zoom / déplacement",
        "WASD ou flèches     déplacer la caméra",
        "0                   recadrer le monde",
        "Clic gauche         inspecter une créature",
        "Tab                 plus longue lignée",
        "F                   suivre la créature",
        "C                   mode de couleur",
        "M                   météorite sous la souris",
        "N                   +50 organismes primordiaux",
        "R                   nouveau monde",
        "P                   arbre phylogénétique",
        "O                   observatoire social",
        "V                   vérité : plantes toxiques",
        "F5                  sauvegarder le monde",
        "G / H               graphiques / cette aide",
    };
    const int n = sizeof(lines) / sizeof(*lines);
    float pw = 410, ph = 50 + n * 21.f;
    float x = GetScreenWidth() * 0.5f - pw * 0.5f, y = 160;
    panel({x, y, pw, ph});
    text("Commandes", x + 16, y + 12, 19, C_ACCENT);
    text("H pour masquer", x + pw - 16 - textWidth("H pour masquer", 13), y + 16, 13, C_DIM);
    for (int i = 0; i < n; ++i) {
        std::string l = lines[i];
        std::string k = l.substr(0, 20), d = l.substr(20);
        text(k, x + 16, y + 44 + i * 21.f, 15, C_TEXT);
        text(d, x + 170, y + 44 + i * 21.f, 15, C_DIM);
    }
}

} // namespace gen
