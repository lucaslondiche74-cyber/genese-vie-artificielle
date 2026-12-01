#pragma once
#include "World.hpp"
#include "raylib.h"
#include <string>
#include <vector>

namespace gen {

// Fenêtre d'observation temps réel (raylib). Le moteur World n'en dépend pas.
class Renderer {
public:
    explicit Renderer(World& w, bool uncapped = false);
    ~Renderer();
    // shotFrame>0 : capture puis quitte ; benchFrames>0 : mesure le rendu puis quitte
    void run(int shotFrame = 0, const char* shotPath = nullptr, int benchFrames = 0);
    void setTreeOpen(bool open) { showTree = open; }
    void setZoom(float z) { if (z > 0) cam.zoom = z; }
    void setSavePath(std::string p) { savePath = std::move(p); }

private:
    struct Flash {
        Vec2 pos;
        float radius;
        double t0;
    };

    World& w;
    Camera2D cam{};
    Texture2D foodTex[2]{};  // double tampon : on n'écrit jamais la texture que le GPU est en train de lire
    int foodCur = 0;
    std::vector<Color> foodPx, soilPx;
    uint64_t foodTick = ~0ull;
    double foodTime = -1.0;

    // Atlas de sprites : toutes les créatures sont dessinées avec UNE seule texture,
    // donc en un seul lot envoyé au GPU (au lieu de milliers de triangles calculés au CPU).
    enum Sprite { SPR_BODY = 0, SPR_NOSE, SPR_FANGS, SPR_GLOW, SPR_RING, SPR_COUNT };
    Texture2D atlas{};
    void buildAtlas();
    void sprite(Sprite s, Vector2 p, float half, float rotDeg, Color tint);
    Font font{};
    bool customFont = false;

    uint32_t selectedId = 0;
    bool follow = false;
    int colorMode = 0;
    bool paused = false, turbo = false;
    int speedIdx = 0;
    std::string savePath = "genese.sav";
    bool showHelp = true, showGraphs = true, showSocial = true, showTruth = false;

    // Arbre phylogénétique
    bool showTree = false, treeLivingOnly = true;
    float treeScroll = 0.f;
    int treeHover = -1;

    std::vector<int> topSpecies;  // classement mis en cache (recalculé 4 fois par seconde)
    double topSpeciesTime = -1.0;
    bool mouseDown = false;
    Vector2 pressPos{};
    int stepsLastFrame = 0;

    // Chronométrage des phases d'une image (ms, moyenne glissante)
    struct Timings {
        double sim = 0, food = 0, world = 0, ui = 0, present = 0;
    } tm;
    std::vector<Flash> flashes;

    void handleInput();
    void stepSim();
    void updateFoodTexture();
    void fitCamera();

    void drawWorld();
    void drawCreature(const Creature& c, bool detail);
    void drawHUD();
    float drawEvents(float x, float y);  // retourne la hauteur occupée
    void drawObservatory(float x, float y);
    void drawGraphs(Rectangle r);
    void drawSpeciesPanel(Rectangle r);
    void drawInspector(const Creature& c, Rectangle r);
    void drawBrain(const Creature& c, Rectangle r);
    void drawHelp();
    void drawPhylogeny();
    void focusSpecies(int sp);

    void text(const std::string& s, float x, float y, float size, Color col);
    float textWidth(const std::string& s, float size);
    Color creatureColor(const Creature& c) const;
    void panel(Rectangle r);
};

} // namespace gen
