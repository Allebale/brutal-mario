// The mod in a made-up game with stand-in enemies: their bodies measured, guns held, shots, Mario hit, guns dropped.
// g++ -std=c++11 -O2 -Isdk/include tests/enemy_guns_test.cpp src/mp3.cpp -o /tmp/eg/test && /tmp/eg/test /tmp/eg
#define private public
#include "../src/brutal_mario.cpp"
#undef private
#include <assert.h>
#include <stdarg.h>
struct Fake { const char* cls; uint32_t type, flags; V at; float yaw, scale; float hr, hh; std::vector<V> pts; std::vector<SmsCorner> skin; uint32_t col; float rootTurn, hop; bool dead; };
static std::vector<Fake*> foes; static double clk = 50; static SmsPlayer pl; static int hurts, clips; static BrutalMario* mod;
static V turnY(V p, float a) { return v(p.x * cosf(a) + p.z * sinf(a), p.y, -p.x * sinf(a) + p.z * cosf(a)); }
static void ball(Fake& f, V c, V r, uint32_t rgb, int n = 18) { for (int i = 0; i < n; i++) for (int j = 0; j < n * 2; j++) { V q[4]; for (int k = 0; k < 4; k++) { const float a = (i + (k == 1 || k == 2)) * kPi / n, b = (j + (k >= 2)) * kPi / n; q[k] = v(sinf(a) * cosf(b), cosf(a), sinf(a) * sinf(b)); } const int o[6] = {0, 1, 2, 0, 2, 3}; for (int k = 0; k < 6; k++) { const V m = q[o[k]]; const float l = 0.6f + 0.3f * m.y + 0.15f * m.z; SmsCorner s; s.x = c.x + m.x * r.x, s.y = c.y + m.y * r.y, s.z = c.z + m.z * r.z, s.r = (uint8_t)fminf(255, (rgb >> 16) * l), s.g = (uint8_t)fminf(255, ((rgb >> 8) & 255) * l), s.b = (uint8_t)fminf(255, (rgb & 255) * l), s.a = 255; f.skin.push_back(s); } f.pts.push_back(v(c.x + q[0].x * r.x, c.y + q[0].y * r.y, c.z + q[0].z * r.z)); } }
static void eyes(Fake& f, float y, float z, float x, float r) { for (int s = -1; s < 2; s += 2) ball(f, v(s * x, y, z), v(r, r * 1.3f, r * 0.7f), 0xFFFFFF, 8), ball(f, v(s * x, y, z + r * 0.5f), v(r * 0.5f, r * 0.7f, r * 0.4f), 0x101010, 8); }
static Fake* F(SmsObject o) { return (Fake*)o; }
static V body(const Fake& f) { return add(f.at, v(0, f.hop, 0)); }
static int a_near(const SmsVec3* p, float r, uint32_t, SmsObject* o, int most) { int n = 0; for (size_t i = 0; i < foes.size(); i++) if (!foes[i]->dead && len(sub(foes[i]->at, of(*p))) < r && n < most) o[n++] = (SmsObject)foes[i]; return n; }
static uint32_t a_flags(SmsObject o) { return F(o)->flags | (F(o)->dead ? SMS_ACTOR_FLAG_DEAD : 0); }
static int a_size(SmsObject o, float* r, float* h) { *r = F(o)->hr, *h = F(o)->hh; return 1; }
static const char* a_class(SmsObject o) { return F(o)->cls; }
static int a_colors(SmsObject o, SmsColor* c, int) { c[0] = F(o)->col << 8 | 200, c[1] = 0x202020FF; return 2; }
static int a_points(SmsObject o, SmsVec3* p, int most) { int n = 0; const Fake& f = *F(o); const size_t st = f.pts.size() / most + 1; for (size_t i = 0; i < f.pts.size() && n < most; i += st) p[n++] = to3(add(body(f), turnY(mul(f.pts[i], f.scale), f.yaw))); return n; }
static int a_setpos(SmsObject, const SmsVec3*) { return 1; } static int a_two(SmsObject, float) { return 1; } static int a_vel(SmsObject, const SmsVec3*) { return 1; }
static uint32_t g_type(SmsObject o) { return F(o)->type; }
static int g_pos(SmsObject o, SmsVec3* p) { *p = to3(F(o)->at); return 1; }
static int g_info(uint32_t lo, uint32_t hi, const char*, int i, SmsObjectInfo* q) { int n = 0; for (size_t k = 0; k < foes.size(); k++) if (foes[k]->type >= lo && foes[k]->type <= hi && n++ == i) { q->position = to3(foes[k]->at), q->rotation.x = q->rotation.z = 0, q->rotation.y = foes[k]->yaw * 180 / kPi; return 1; } return 0; }
static int g_ray(const SmsVec3* a, const SmsVec3* b, SmsVec3* h) { if (a->y > 0 && b->y < 0) { const float t = a->y / (a->y - b->y); if (h) h->x = a->x + (b->x - a->x) * t, h->y = 0, h->z = a->z + (b->z - a->z) * t; return 1; } return 0; }
static int g_ground(const SmsVec3*, SmsGround* g) { g->floor = 0; g->roof = 1e5f; return 1; }
static int g_wall(const SmsVec3*, float, SmsVec3*) { return 0; } static int g_tint(SmsObject, SmsColor) { return 1; } static void g_state(SmsGameState* s) { s->ticks_per_second = 30; }
static int j_joint(SmsObject o, const char* n, float m[3][4]) { const Fake& f = *F(o); const bool root = !n || !*n || !strcmp(n, "root"); const float a = f.yaw + (root ? f.rootTurn : 0.7f); const V x = turnY(v(f.scale, 0, 0), a), z = turnY(v(0, 0, f.scale), a), c = root ? body(f) : add(body(f), v(0, f.hh * 0.4f, 0)); const float q[3][4] = {{x.x, 0, z.x, c.x}, {0, f.scale, 0, c.y}, {x.z, 0, z.z, c.z}}; memcpy(m, q, sizeof q); return 1; }
static int j_count(SmsObject) { return 2; } static const char* j_name(SmsObject, int i) { return i ? "body" : "root"; } static SmsObject j_part(int) { return 0; }
static int p_get(SmsPlayer* o) { *o = pl; return 1; } static int p_vel(const SmsVec3* q) { pl.velocity = *q; return 1; } static int p_hurt(int n) { hurts += n; return 1; } static int p_health(int) { return 1; } static int p_hide(uint32_t) { return 1; } static int p_f(float) { return 1; }
static std::vector<std::vector<SmsCorner> > meshes; static FILE* rec; static long tris; static int draws;
static SmsMesh m_create(SmsMod*, const SmsCorner* c, int n) { meshes.push_back(std::vector<SmsCorner>(c, c + n)); return (SmsMesh)(uintptr_t)meshes.size(); } static void m_destroy(SmsMod*, SmsMesh) {}
static void put(const float f[3][4], const std::vector<SmsCorner>& c) { if (rec) { int h[2] = {0, (int)c.size()}; fwrite(h, 4, 2, rec); fwrite(f, 4, 12, rec); fwrite(c.data(), 16, c.size(), rec); } }
static int m_draw(SmsMesh m, int, int, const float f[3][4]) { for (int i = 0; i < 12; i++) assert(f[i / 4][i % 4] == f[i / 4][i % 4]); draws++, tris += (long)meshes[(uintptr_t)m - 1].size() / 3; put(f, meshes[(uintptr_t)m - 1]); return 1; }
static int m_tri(const SmsCorner*, int) { return 1; } static int texs; static std::string dir;
static SmsTexture m_tex(SmsMod*, const uint8_t* px, int w, int h) { texs++; if (w == 64 && h == 64) { FILE* f = fopen((dir + "/tex" + std::to_string(texs) + ".rgba").c_str(), "wb"); fwrite(px, 4, w * h, f); fclose(f); } return (SmsTexture)(uintptr_t)texs; } static int m_texup(SmsMod*, SmsTexture, const uint8_t*) { return 1; }
static int m_drawt(const SmsTexCorner* c, int n, SmsTexture t, int b) { if (rec) { int h[2] = {(int)(uintptr_t)t + b * 1000, n}; fwrite(h, 4, 2, rec); fwrite(c, 24, n, rec); } return 1; }
static void c_log(SmsMod*, int, const char* f, ...) { va_list a; va_start(a, f); printf("   log: "); vprintf(f, a); puts(""); va_end(a); }
static double c_time() { return clk; } struct Sub { uint32_t type; SmsEventFn fn; void* user; }; static std::vector<Sub> subs;
static int c_sub(SmsMod*, uint32_t t, SmsEventFn f, void* u, int) { Sub s = {t, f, u}; subs.push_back(s); return (int)subs.size(); }
static uint32_t c_event(const char* n) { uint32_t h = 5000; for (; *n; n++) h = h * 31 + *n; return h; } static int c_emit(SmsMod*, uint32_t, void*, uint32_t) { return 1; } static const char* c_dir(SmsMod*) { return "mod"; }
static std::map<std::string, int> opts; static int cf_int(SmsMod*, const char* k, int d) { return opts.count(k) ? opts[k] : d; } static void cf_add(SmsMod*, const SmsOption* o) { assert(strlen(o->label) <= 80); }
static void a_at(uint32_t, const SmsVec3*) {} static void a_sys(uint32_t) {} static int a_clip(const int16_t*, int, int, float vol) { assert(vol >= 0 && vol < 3); clips++; return 1; }
static void fire(uint32_t t, void* d, uint32_t n) { SmsEvent e; memset(&e, 0, sizeof e); e.type = t, e.data = d, e.size = n; for (size_t i = 0; i < subs.size(); i++) if (subs[i].type == t) subs[i].fn(0, &e, subs[i].user); }
static void step(float s) { for (int i = 0; i < (int)(s * 30); i++) { clk += 1 / 30.0; pl.velocity.x = pl.velocity.y = pl.velocity.z = 0; for (size_t k = 0; k < foes.size(); k++) { Fake& f = *foes[k]; if (f.dead) continue; f.hop = fabsf(sinf((float)clk * 5 + k)) * f.hh * 0.08f; if (f.flags & SMS_ACTOR_FLAG_WALKS) f.at = add(f.at, turnY(v(0, 0, 1.2f), f.yaw)); } SmsEvTick t; memset(&t, 0, sizeof t); t.dt = 1 / 30.0f; fire(SMS_EV_TICK, &t, sizeof t); } }
static void shoot(const char* name, V e, V at)
{
	SmsEvDrawScene s; memset(&s, 0, sizeof s); auto cr = [](V a, V b) { return v(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }; const V f = norm(sub(at, e)), r = norm(cr(f, v(0, 1, 0))), u = cr(r, f); const V m[3] = {r, u, mul(f, -1)}; for (int i = 0; i < 3; i++) s.view_mtx[i][0] = m[i].x, s.view_mtx[i][1] = m[i].y, s.view_mtx[i][2] = m[i].z; s.eye = to3(e);
	rec = fopen((dir + "/" + name + ".rec").c_str(), "wb"); fwrite(&e, 4, 3, rec); fwrite(&at, 4, 3, rec);
	for (size_t i = 0; i < foes.size(); i++) if (!foes[i]->dead) { const Fake& q = *foes[i]; const V x = turnY(v(q.scale, 0, 0), q.yaw), z = turnY(v(0, 0, q.scale), q.yaw), c = body(q); const float w[3][4] = {{x.x, 0, z.x, c.x}, {0, q.scale, 0, c.y}, {x.z, 0, z.z, c.z}}; put(w, q.skin); }
	draws = 0, tris = 0; fire(SMS_EV_DRAW_SCENE, &s, sizeof s); fclose(rec), rec = 0; printf("   picture %s: %d draws, %ld triangles\n", name, draws, tris);
}
static Fake* add_(const char* cls, V at, float yaw, float hr, float hh, uint32_t flags, uint32_t col, float scale = 1, uint32_t type = SMS_ACTOR_ENEMY) { Fake* f = new Fake(); f->cls = cls, f->at = at, f->yaw = yaw, f->hr = hr, f->hh = hh, f->flags = flags | SMS_ACTOR_FLAG_SMALL_ENEMY, f->col = col, f->scale = scale, f->type = type + 2 + (uint32_t)foes.size(), f->rootTurn = foes.size() % 2 ? 1.5708f : 0; foes.push_back(f); return f; }
int main(int, char** argv)
{
	setbuf(stdout, 0); dir = argv[1]; static uint64_t mem[12][512]; struct { SmsApi a; const void* more[4]; } api; memset(&api, 0, sizeof api); api.a.size = sizeof api;
	SmsCoreApi* c = (SmsCoreApi*)mem[0]; SmsGameApi* g = (SmsGameApi*)mem[1]; SmsPlayerApi* p = (SmsPlayerApi*)mem[2]; SmsModelApi* m = (SmsModelApi*)mem[3]; SmsConfigApi* cf = (SmsConfigApi*)mem[4]; SmsAudioApi* au = (SmsAudioApi*)mem[5]; SmsActorApi* a = (SmsActorApi*)mem[6]; SmsPartsApi* q = (SmsPartsApi*)mem[7];
	c->size = sizeof *c, g->size = sizeof *g, p->size = sizeof *p, m->size = sizeof *m, cf->size = sizeof *cf, au->size = sizeof *au, a->size = sizeof *a + 32, q->size = offsetof(SmsPartsApi, vertex_count), q->magic = SMS_PARTS_MAGIC;
	c->log = c_log, c->time = c_time, c->subscribe = c_sub, c->event_id = c_event, c->emit = c_emit, c->mod_dir = c_dir; g->ground = g_ground, g->ray = g_ray, g->object_type = g_type, g->object_position = g_pos, g->object_info = g_info, g->wall_at = g_wall, g->object_set_tint = g_tint, g->state = g_state;
	p->get = p_get, p->set_velocity = p_vel, p->hurt = p_hurt, p->set_health = p_health, p->set_hidden_parts = p_hide, p->set_forward_speed = p_f; m->create = m_create, m->destroy = m_destroy, m->draw = m_draw, m->draw_triangles = m_tri, m->texture_create = m_tex, m->texture_update = m_texup, m->draw_textured = m_drawt;
	cf->get_int = cf_int, cf->add_option = (decltype(cf->add_option))cf_add; au->play_sound_at = a_at, au->play_system_sound = a_sys, au->play_clip = a_clip; a->near = a_near, a->flags = a_flags, a->hit_size = a_size, a->class_name = a_class, a->colors = a_colors, a->set_position = a_setpos, a->set_velocity = a_vel; *(decltype(&a_points)*)((char*)a + sizeof(SmsActorApi) + 3 * sizeof(void*)) = a_points;
	q->joint = j_joint, q->joint_count = j_count, q->joint_name = j_name, q->player_part = j_part; api.a.core = c, api.a.game = g, api.a.player = p, api.a.models = m, api.a.config = cf, api.a.audio = au, api.a.actor = a; *(const void**)((char*)&api + offsetof(SmsApi, models) + sizeof(void*)) = q;
	opts["music"] = 0, opts["psycho_face"] = 0, opts["hell_sky"] = 0, opts["enemy_speed"] = 0, opts["more_enemies_each"] = 0, opts["spawn_points"] = 0, opts["respawn"] = 0, opts["enemy_alert"] = 0;
	mod = new BrutalMario(0, &api.a); assert(mod->load() == 0); assert(texs < 24); printf("%d pictures, %d models\n", texs, (int)meshes.size());
	pl.size = sizeof pl, pl.valid = 1, pl.health = pl.max_health = 6, pl.on_ground = 1; pl.position.z = 1500;
	const uint32_t W = SMS_ACTOR_FLAG_WALKS; Fake* f;
	f = add_("THamuKuri", v(-520, 0, 0), 0.0f, 50, 90, W, 0xC87A3C); ball(*f, v(0, 58, 0), v(54, 44, 50), 0xC87A3C), ball(*f, v(0, 22, 0), v(30, 24, 28), 0xE8C89C), ball(*f, v(-20, 6, 8), v(16, 8, 22), 0x5A3420), ball(*f, v(20, 6, 8), v(16, 8, 22), 0x5A3420), eyes(*f, 60, 44, 16, 9);
	f = add_("TPoiHana", v(-260, 0, 0), 0.15f, 60, 140, W, 0x3C66C8); ball(*f, v(0, 80, 0), v(48, 66, 46), 0x3C66C8), ball(*f, v(0, 78, 44), v(40, 14, 40), 0xE8C050), ball(*f, v(0, 10, 0), v(40, 10, 46), 0xE8C050), eyes(*f, 112, 34, 16, 11);
	f = add_("TSamboHead", v(0, 0, 0), -0.1f, 50, 260, 0, 0x4E9A48); for (int i = 0; i < 4; i++) ball(*f, v(0, 36 + i * 64, 0), v(42, 36, 42), i == 3 ? 0x5AAE50 : 0x4E9A48); eyes(*f, 236, 34, 15, 9);
	f = add_("TTelesa", v(260, 120, 0), 0.1f, 60, 110, 0, 0xE8F0F4); ball(*f, v(0, 55, 0), v(56, 52, 54), 0xE8F0F4), ball(*f, v(0, 50, -50), v(20, 18, 34), 0xE8F0F4), eyes(*f, 72, 46, 16, 9);
	f = add_("TGesso", v(520, 0, 0), -0.2f, 60, 130, W, 0xD8D0D8); ball(*f, v(0, 92, 0), v(40, 58, 38), 0xE4DCE4), ball(*f, v(0, 30, 0), v(44, 32, 42), 0xD8C8D0), eyes(*f, 70, 32, 14, 10);
	f = add_("TBossPakkun", v(0, 0, -900), 0.0f, 200, 700, 0, 0x4A9A3A, 1, SMS_ACTOR_BOSS); ball(*f, v(0, 230, 0), v(190, 190, 180), 0x5AA848), ball(*f, v(0, 520, 40), v(170, 150, 170), 0xC83428), ball(*f, v(0, 490, 170), v(100, 40, 60), 0xF0E8D8), eyes(*f, 610, 130, 60, 26);
	fire(SMS_EV_STAGE_LOADED, 0, 0); SmsEvStage st; memset(&st, 0, sizeof st);
	step(1.0f); shoot("about", v(0, 190, 640), v(0, 100, 0)); assert(mod->guns.all.size() == 6);
	const char* const kNames[] = {"smg", "shotgun", "rifle", "bazooka", "saw"};
	for (int w = 0; w < 5; w++) { opts["enemy_gun_which"] = w + 1; opts["enemy_gun_most"] = 9; for (size_t i = 0; i < foes.size(); i++) foes[i]->at.z = i == 5 ? -900 : 0; pl.position.z = w == 4 ? 330 : 1500; mod->guns.clear(); hurts = 0; clips = 0; double t0 = clk; bool got = false; while (clk < t0 + 9) { step(1 / 30.0f + 0.001f); if (!got && clk > t0 + 0.5 && mod->guns.shots.size() + (w == 4) > (w == 1 ? 6u : 1u)) got = true, step(0.034f), shoot(kNames[w], v(-150, 210, 560), v(60, 90, 0)), shoot((std::string(kNames[w]) + "_close").c_str(), v(-640, 120, 260), v(-500, 60, 0)); } printf("%s: %d health taken in 9 s, %d sounds\n", kNames[w], hurts, clips); }
	opts["enemy_gun_which"] = 0; foes[1]->dead = true; mod->hurt((SmsObject)foes[1]); SmsEvActor d; memset(&d, 0, sizeof d); d.object = (SmsObject)foes[1], d.actor_type = SMS_ACTOR_ENEMY, d.position = to3(foes[1]->at); fire(SMS_EV_ACTOR_DEATH, &d, sizeof d); step(1.2f); printf("dropped %d\n", (int)mod->guns.dropped.size()); assert(mod->guns.dropped.size() == 1); { const eguns::V q = mod->guns.dropped[0].at; shoot("dropped", v(q.x - 90, q.y + 110, q.z + 170), v(q.x, q.y, q.z)); }
	opts["enemy_guns"] = 1; step(1); assert(!mod->guns.all.count((uintptr_t)foes[5])); opts["enemy_guns"] = 0; step(0.2f); assert(mod->guns.all.empty() && mod->guns.shots.empty()); hurts = 0; step(4); assert(!hurts); fire(SMS_EV_STAGE_LOADED, 0, 0); puts("ok");
}
