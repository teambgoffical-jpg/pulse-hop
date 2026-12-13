// Pulse Hop: C++17 + raylib, сборка под веб (Emscripten) и ПК
#include "raylib.h"
#include "rlgl.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#ifdef PLATFORM_WEB
#include <emscripten/emscripten.h>
EM_JS_DEPS(deps, "$stringToNewUTF8,$UTF8ToString");
EM_JS(void, jsSave, (const char* s), { try { localStorage.setItem('pulsecpp', UTF8ToString(s)); } catch (e) {} });
EM_JS(char*, jsLoad, (), { var s = ""; try { s = localStorage.getItem('pulsecpp') || ""; } catch (e) {} return stringToNewUTF8(s); });
#endif

// ---------- Сохранения ----------
struct Save {
    int skin = 0, color[4] = {50, 80, 0, 100}, lang = 0, music = 50, sfx = 80, best = 0, orbs = 0;
    std::string nick, mail;
    std::map<std::pair<int,int>, int> level;   // (колонка, ряд) -> тип
} S;
static void store() {
    std::ostringstream o;
    o << S.skin << ' ' << S.lang << ' ' << S.music << ' ' << S.sfx << ' ' << S.best << ' ' << S.orbs;
    for (int c : S.color) o << ' ' << c;
    o << '\n' << S.nick << '\n' << S.mail << '\n';
    for (auto& e : S.level) o << e.first.first << ' ' << e.first.second << ' ' << e.second << '\n';
#ifdef PLATFORM_WEB
    jsSave(o.str().c_str());
#else
    SaveFileText("save.txt", (char*)o.str().c_str());
#endif
}
static void load() {
    std::string data;
#ifdef PLATFORM_WEB
    char* p = jsLoad(); data = p; MemFree(p);
#else
    if (FileExists("save.txt")) { char* p = LoadFileText("save.txt"); if (p) { data = p; UnloadFileText(p); } }
#endif
    if (data.empty()) return;
    std::istringstream in(data);
    in >> S.skin >> S.lang >> S.music >> S.sfx >> S.best >> S.orbs;
    for (int& c : S.color) in >> c;
    in.ignore(); std::getline(in, S.nick); std::getline(in, S.mail);
    int c, r, t; while (in >> c >> r >> t) S.level[{c, r}] = t;
}
static const char* T(const char* ru, const char* en) { return S.lang ? en : ru; }

// ---------- Свой пиксельный шрифт 5x7 (строка глифа = символ base32) ----------
static std::map<int, std::string> FONT;
static void addGlyphs(const char* chars, const char* codes) {
    std::istringstream in(codes); std::string g;
    while (*chars && in >> g) { int n = 0; FONT[GetCodepointNext(chars, &n)] = g; chars += n; }
}
static void initFont() {
    addGlyphs("ABCDEFGHIJKLM", "ehhvhhh uhhuhhu ehggghe uhhhhhu vgguggv vgguggg ehgnhhf hhhvhhh e44444e 72222ic hikokih ggggggv hrllhhh");
    addGlyphs("NOPQRSTUVWXYZ", "hhpljhh ehhhhhe uhhuggg ehhhlid uhhukih fgge11u v444444 hhhhhhe hhhhha4 hhhllla hha4ahh hha4444 v1248gv");
    addGlyphs("0123456789", "ehjlphe 4c4444e eh1248v u11e11u 26aiv22 vgu11he 68guhhe v124888 ehhehhe ehhf12c");
    addGlyphs("БГДЖЗИЙЛПУФЦЧШЩЪЫЬЭЮЯ", "vgguhhu vgggggg 6aaaavh lle4ell eh161he hhjlphh a4hjlph 799999h vhhhhhh hhhf11e 4ellle4 iiiiiv1 hhhf111 llllllv lllllv1 o88e99e hhhpllp ggguhhu eh171he illtlli fhhf59h");
    addGlyphs("АВЕКМНОРСТХ", "ehhvhhh uhhuhhu vgguggv hikokih hrllhhh hhhvhhh ehhhhhe uhhuggg ehggghe v444444 hha4ahh");
    addGlyphs(":.-!?<>@_", "0cc0cc0 00000cc 000v000 4444404 eh12404 248g842 8421248 ehnlnge 000000v");
}
static int upper(int c) {
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c >= 0x430 && c <= 0x44F) return c - 32;     // а..я
    if (c == 0x451 || c == 0x401) return 0x415;      // ё -> Е
    return c;
}
static void text(const std::string& s, float x, float y, float px = 4, Color col = WHITE) {
    std::vector<int> cp;
    for (const char* p = s.c_str(); *p;) { int n = 0; cp.push_back(upper(GetCodepointNext(p, &n))); p += n; }
    x -= (cp.size() * 6.f - 1) * px / 2;
    for (int c : cp) {
        auto it = FONT.find(c);
        if (it != FONT.end())
            for (int j = 0; j < 7; j++) {
                char h = it->second[j]; int v = h <= '9' ? h - '0' : h - 'a' + 10;
                for (int i = 0; i < 5; i++)
                    if (v & (16 >> i)) DrawRectangleRec({x + i * px, y + (j - 3.5f) * px, px, px}, col);
            }
        x += 6 * px;
    }
}

// ---------- Звук: синтез без файлов ----------
static Sound tone(float freq, float dur) {
    const int rate = 22050;
    std::vector<short> d(size_t(rate * dur));
    for (size_t i = 0; i < d.size(); i++)
        d[i] = short((std::sin(2 * PI * freq * i / rate) > 0 ? 5000 : -5000) * (1 - float(i) / d.size()));
    Wave w{(unsigned)d.size(), (unsigned)rate, 16, 1, d.data()};
    return LoadSoundFromWave(w);
}
static Sound sJump, sOrb, sDie, kick, bass[4], lead[5];
static void play(Sound s, int vol) { SetSoundVolume(s, vol / 100.f); PlaySound(s); }

// ---------- Состояние игры ----------
enum State { MENU, PLAY, OVER, CUBE, EDIT, SETTINGS };
enum Kind { SPIKE, BLOCK, ORB, ERASE };
struct Obj { int type; float x, y; bool done; };
static State state = MENU;
static std::vector<Obj> objs;
static float py, vy, rot, dist, nextX, acc, musicT;
static bool grounded, custom, won, click;
static int got, tab, tool, scroll, note, field = -1;
static Color paint(int p) { return p < 4 ? Color{13,13,20,255} : p > 96 ? WHITE : ColorFromHSV(p * 3.6f, .75f, 1); }

// ---------- Эффекты ----------
struct Part { float x, y, vx, vy, life, size; Color c; };
static std::vector<Part> parts;
static float shake, flashA, speed = 420;
static bool armed, newBest;
static void burst(float x, float y, int n, Color c, int power) {
    for (int i = 0; i < n; i++)
        parts.push_back({x, y, (float)GetRandomValue(-power, power), (float)GetRandomValue(-power, power / 3),
                         1, (float)GetRandomValue(4, 11), c});
}

static void start(bool isCustom) {
    custom = isCustom; state = PLAY; parts.clear(); shake = flashA = 0; speed = 420; armed = false; py = 515; vy = rot = dist = acc = 0; grounded = true; got = 0; nextX = 1100;
    objs.clear();
    if (custom) for (auto& e : S.level)
        objs.push_back({e.second, 700.f + e.first.first * 50, 490.f - e.first.second * 50, false});
}
static void finish(bool win) {
    state = OVER; won = win;
    newBest = !custom && int(dist / 50) > S.best;
    if (!win) { burst(200, py, 60, paint(S.color[0]), 500); burst(200, py, 30, WHITE, 350); shake = 1; flashA = .7f; }
    if (!custom) S.best = std::max(S.best, int(dist / 50));
    store(); if (!win) play(sDie, S.sfx);
}
static void spawn() {
    int p = GetRandomValue(0, dist > 3000 ? 4 : 3), n = p < 2 ? p + 1 : p == 4 ? 3 : GetRandomValue(1, 3);
    for (int i = 0; i < n; i++) objs.push_back({(p < 2 || p == 4) ? SPIKE : BLOCK, nextX + i * 50, 490, false});
    if (p == 3) objs.push_back({ORB, nextX, 380, false});
    nextX += n * 50 + GetRandomValue(350, 500) * speed / 420;
}
static void tick(float dt) {
    speed = custom ? 420.f : std::min(560.f, 420 + dist / 250);   // разгон
    dist += speed * dt;
    if (!custom) while (nextX < dist + 1100) spawn();
    float prev = py + 25;
    vy += 2800 * dt; py += vy * dt; bool was = grounded; grounded = false;
    auto land = [](float y) { py = y - 25; vy = 0; rot = 0; grounded = true; };
    if (py + 25 >= 540) land(540);
    bool passed = true;
    for (auto& o : objs) {
        float x = o.x - dist; bool sp = o.type == SPIKE;
        if (x >= 100) passed = false;
        if (o.done || !CheckCollisionRecs({175, py - 25, 50, 50},
            {x + (sp ? 15 : 0), o.y + (sp ? 14 : 0), sp ? 20.f : 50.f, sp ? 36.f : 50.f})) continue;
        if (o.type == ORB) { o.done = true; burst(200, py, 24, YELLOW, 300); got++; S.orbs++; play(sOrb, S.sfx); }
        else if (o.type == BLOCK && vy >= 0 && prev <= o.y + 1) land(o.y);
        else { finish(false); return; }
    }
    if (grounded && !was) burst(200, py + 25, 8, ORANGE, 160);
    if (!grounded) rot += 360 * dt / (1800.f / 2800);   // оборот за прыжок
    if (custom && passed) finish(true);
}

// ---------- Отрисовка и интерфейс ----------
static void cube(float x, float y, float size, float angle, int skin) {
    rlPushMatrix(); rlTranslatef(x, y, 0); rlRotatef(angle, 0, 0, 1); rlScalef(size / 50, size / 50, 1);
    Color o = paint(S.color[0]), in = paint(S.color[1]), line = paint(S.color[2]), d = paint(S.color[3]);
    DrawRectangle(-27, -27, 54, 54, line); DrawRectangle(-24, -24, 48, 48, o);
    if (skin == 0) { DrawPoly({0, 0}, 4, 18, 0, in); DrawRectangle(-5, -5, 10, 10, d); }
    else {
        DrawRectangle(-19, -17, 38, 15, in); DrawRectangle(5, -14, 10, 9, d);
        DrawRectangle(-14, 7, 9, 5, d); DrawRectangle(-5, 12, 10, 5, d); DrawRectangle(5, 7, 9, 5, d);
    }
    rlPopMatrix();
}
static void item(int type, float x, float y) {
    float pulse = 1 + .15f * std::sin(GetTime() * 8);
    Color glow = type == SPIKE ? Color{255,60,130,90} : type == ORB ? Color{255,230,60,140} : Color{80,220,255,60};
    DrawCircleGradient(int(x) + 25, int(y) + 28, 42 * pulse, glow, Fade(glow, 0));
    if (type == BLOCK) { DrawRectangleRec({x, y, 50, 50}, ORANGE); DrawRectangleRec({x+3, y+3, 44, 44}, {51,38,79,255}); }
    else if (type == SPIKE) { DrawTriangle({x+25, y}, {x, y+50}, {x+50, y+50}, WHITE); DrawTriangle({x+25, y+9}, {x+6, y+47}, {x+44, y+47}, {230,51,107,255}); }
    else DrawCircle(int(x) + 25, int(y) + 25, 14, YELLOW);
}
static bool hit(Rectangle r) {
    if (!click || !CheckCollisionPointRec(GetMousePosition(), r)) return false;
    click = false; return true;
}
static bool button(const std::string& s, float x, float y, float w, bool on = false) {
    Rectangle r{x - w / 2, y - 34, w, 68};
    DrawRectangleRounded({r.x, r.y + 7, r.width, r.height}, .35f, 6, {0,0,0,100});
    DrawRectangleRounded(r, .35f, 6, on ? ORANGE : Color{86,56,140,255}); text(s, x, y, 3);
    return hit(r);
}
static void slider(const char* label, float y, int& v) {
    text(label, 220, y, 3);
    DrawRectangle(400, int(y) - 6, 400, 12, {51,38,79,255}); DrawRectangle(382 + v * 4, int(y) - 20, 36, 40, paint(v));
    Vector2 m = GetMousePosition();
    if (IsMouseButtonDown(0) && CheckCollisionPointRec(m, {380, y - 30, 440, 60}))
        v = std::clamp(int((m.x - 400) / 4), 0, 100);
    if (IsMouseButtonReleased(0)) store();
}
static void input(int id, const char* hint, std::string& s, float y) {
    Rectangle r{230, y - 30, 500, 60};
    if (hit(r)) field = id;
    DrawRectangleRec(r, field == id ? Color{80,60,120,255} : Color{51,38,79,255});
    text(s.empty() ? hint : s, 480, y, 3);
    if (field != id) return;
    for (int c; (c = GetCharPressed()) > 0;)
        if (s.size() < 24) { int n = 0; const char* u = CodepointToUTF8(c, &n); s.append(u, n); store(); }
    if (IsKeyPressed(KEY_BACKSPACE) && !s.empty()) {
        while (s.size() > 1 && (s.back() & 0xC0) == 0x80) s.pop_back();   // UTF-8
        s.pop_back(); store();
    }
}
static void frame() {
    float dt = std::min(GetFrameTime(), 0.05f);
    click = IsMouseButtonPressed(0);
    if (state == PLAY && (musicT += dt) > .14f) {
        static const int seq[16] = {0,2,3,2,4,3,2,1,0,2,4,2,3,1,2,1};
        musicT = 0; int i = note++ % 32;
        if (i % 4 == 0) play(kick, S.music);
        if (i % 4 == 2) play(bass[(i / 8) % 4], S.music / 2);
        play(lead[seq[i % 16]], S.music / 5);
    }
    BeginDrawing(); ClearBackground({30,18,55,255});
    float t = float(GetTime()), run = (state == PLAY || state == OVER) ? dist : t * 60;
    float hue = std::fmod(250 + run * .006f, 360.f);       // цвет меняется по дороге
    DrawRectangleGradientV(0, 0, 960, 640, ColorFromHSV(hue, .75f, .16f), ColorFromHSV(std::fmod(hue + 60, 360.f), .75f, .5f));
    DrawCircleGradient(720, 360, 190, {255,190,90,170}, {255,70,150,0});
    for (int i = 0; i < 40; i++)                            // звёзды
        DrawCircle(int(std::fmod(i * 197 + 960000 - run * .05f, 960.f)), (i * 83) % 330, 1 + i % 3 * .6f, Fade(WHITE, .35f + .3f * std::sin(t * 2 + i)));
    for (int layer = 1; layer <= 2; layer++) {              // два слоя города
        float sc = run * .15f * layer; int base = int(sc / 110);
        for (int i = 0; i < 11; i++) {
            int h = 60 * layer + ((i + base) * 37 % 5) * 30;
            DrawRectangle(int(i * 110 - std::fmod(sc, 110.f)), 540 - h + (layer == 1 ? -70 : 0), 90, h + 170, {12,5,30,(unsigned char)(70 * layer)});
        }
    }
    auto back = [] { if (button("<", 60, 56, 80)) state = MENU; };

    if (state == MENU) {
        text("PULSE HOP", 488, 108, 12, {230,51,107,255}); text("PULSE HOP", 480, 100 + std::sin(t * 3) * 4, 12, ORANGE); cube(480, 205, 60, float(GetTime()) * 60, S.skin);
        if (button(T("Играть","Play"), 480, 300, 360)) start(false);
        if (button(T("Кубик","Cube"), 480, 385, 360)) state = CUBE;
        if (button(T("Редактор","Editor"), 480, 470, 360)) state = EDIT;
        if (button(T("Настройки","Settings"), 480, 555, 360)) state = SETTINGS;
    } else if (state == PLAY || state == OVER) {
        rlPushMatrix();
        rlTranslatef(GetRandomValue(-14, 14) * shake, GetRandomValue(-14, 14) * shake, 0);
        DrawRectangle(-20, 540, 1000, 130, {16,8,34,255});
        for (float x = -std::fmod(dist, 80.f); x < 960; x += 80) DrawRectangleLines(int(x), 552, 72, 80, Fade(ColorFromHSV(hue, .5f, 1), .35f));
        DrawRectangle(-20, 540, 1000, 5, ColorFromHSV(std::fmod(hue + 120, 360.f), .5f, 1));
        for (auto& o : objs) if (!o.done && o.x - dist < 960 && o.x - dist > -60) item(o.type, o.x - dist, o.y);
        if (state == PLAY) parts.push_back({178, py + 16, -speed * .6f, -40, .6f, 14, paint(S.color[1])});   // шлейф
        for (auto& p : parts) {
            p.x += p.vx * dt; p.y += p.vy * dt; p.vy += 500 * dt; p.life -= 1.6f * dt;
            float k = std::max(p.life, 0.f);
            DrawRectangle(int(p.x), int(p.y), int(p.size * k) + 1, int(p.size * k) + 1, Fade(p.c, k));
        }
        parts.erase(std::remove_if(parts.begin(), parts.end(), [](const Part& p) { return p.life <= 0; }), parts.end());
        if (state == PLAY || won) cube(200, py, 50, rot, S.skin);
        rlPopMatrix();
        shake = std::max(0.f, shake - 2 * dt);
        DrawRectangle(0, 0, 960, 640, Fade(WHITE, flashA)); flashA = std::max(0.f, flashA - 3 * dt);
        text(std::to_string(int(dist / 50)) + " M   " + T("СФЕРЫ","ORBS") + ": " + std::to_string(got), 480, 40, 3);
        if (state == PLAY) {
            if (button("<", 60, 56, 80)) state = custom ? EDIT : MENU;
            else if (click) armed = true;
            if (!IsMouseButtonDown(0)) armed = false;
            if (state == PLAY && grounded && (armed || IsKeyDown(KEY_SPACE))) { vy = -900; grounded = false; play(sJump, S.sfx); }
            // фиксированный шаг физики
            for (acc += dt; state == PLAY && acc >= 1.f / 240; acc -= 1.f / 240) tick(1.f / 240);
        } else {
            DrawRectangle(0, 0, 960, 640, {0,0,0,170});
            text(won ? T("УРОВЕНЬ ПРОЙДЕН","LEVEL COMPLETE") : "GAME OVER", 480, 170, 6);
            if (newBest) text(T("НОВЫЙ РЕКОРД!","NEW BEST!"), 480, 225, 4, YELLOW);
            text(std::string(T("Рекорд: ","Best: ")) + std::to_string(S.best), 480, 270);
            if (button(T("Заново","Retry"), 480, 380, 360)) start(custom);
            if (button(T("В меню","Menu"), 480, 470, 360)) state = MENU;
        }
    } else if (state == CUBE) {
        back(); cube(480, 110, 110, 0, S.skin);
        for (int i = 0; i < 5; i++) {
            float x = 280.f + i * 100;
            if (i < 2) { cube(x, 250, 64, 0, i); if (hit({x-40, 210, 80, 80})) { S.skin = i; store(); } }
            else { DrawRectangle(int(x) - 32, 218, 64, 64, {51,38,79,255}); text("?", x, 250, 5, GRAY); }
        }
        const char* names[] = {T("Внешний","Outer"), T("Внутренний","Inner"), T("Обводка","Outline"), T("Внутренности","Details")};
        for (int i = 0; i < 4; i++) slider(names[i], 350.f + i * 75, S.color[i]);
    } else if (state == SETTINGS) {
        back();
        if (button(T("Звуки","Sound"), 360, 120, 220, tab == 0)) tab = 0;
        if (button(T("Аккаунт","Account"), 600, 120, 220, tab == 1)) tab = 1;
        if (tab == 0) { slider(T("Музыка","Music"), 280, S.music); slider(T("Эффекты","Effects"), 380, S.sfx); }
        else { input(0, T("Ник","Nickname"), S.nick, 280); input(1, "E-mail", S.mail, 380); }
        if (button(T("Язык: RU","Language: EN"), 480, 540, 340)) { S.lang ^= 1; store(); }
    } else {                                   // редактор уровней
        back();
        const char* names[] = {T("Шип","Spike"), T("Блок","Block"), T("Сфера","Orb"), T("Стереть","Erase")};
        for (int i = 0; i < 4; i++) if (button(names[i], 200.f + i * 190, 56, 175, tool == i)) tool = i;
        for (int c = 0; c < 20; c++) for (int r = 0; r < 8; r++) {
            Rectangle cell{c * 50.f - 20, 490.f - r * 50, 50, 50};
            std::pair<int,int> key{c + scroll, r};
            if (hit(cell)) { if (tool == ERASE) S.level.erase(key); else S.level[key] = tool; store(); }
            DrawRectangleLinesEx(cell, 1, {255,255,255,30});
            if (S.level.count(key)) item(S.level[key], cell.x, cell.y);
        }
        if (button("<", 100, 590, 140)) scroll = std::max(0, scroll - 10);
        if (button(">", 260, 590, 140)) scroll += 10;
        if (button(T("Играть уровень","Play level"), 690, 590, 460) && !S.level.empty()) start(true);
    }
    EndDrawing();
}
int main() {
    InitWindow(960, 640, "Pulse Hop"); InitAudioDevice();
    initFont(); load();
    sJump = tone(440, .1f); sOrb = tone(880, .15f); sDie = tone(80, .4f);
    const float low[] = {110, 87, 131, 98}, high[] = {440, 523, 587, 659, 784};
    for (int i = 0; i < 4; i++) bass[i] = tone(low[i], .22f);
    for (int i = 0; i < 5; i++) lead[i] = tone(high[i], .11f);
    kick = tone(55, .09f);
#ifdef PLATFORM_WEB
    emscripten_set_main_loop(frame, 0, 1);
#else
    SetTargetFPS(60);
    while (!WindowShouldClose()) frame();
    CloseAudioDevice(); CloseWindow();
#endif
}
