	// ---------------------------------------------------------- FLUDD Weapons in the enemies' hands (enemy_guns.h)
	// (in struct BrutalMario) Which enemies hold one, where their bodies are, and Mario hit

	eguns::Guns guns;
	static eguns::V ev(V a) { return eguns::v(a.x, a.y, a.z); }
	static V vv(eguns::V a) { return v(a.x, a.y, a.z); }
	static float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
	// a kind's body, measured once on its model as it stands: from its body's joint, the way it faces
	struct Fit {
		std::string cls;
		int hitH;
		std::string joint; // the one nearest its middle ("" none: from its place)
		V mid;             // its middle from there (z the way it faces)
		float halfW, front, height, thick; // thick: how long the joint's axes were (shrunk to nothing: not seen)
	};
	std::vector<Fit> fits;
	struct Armed { // one enemy: which of its first joint's axes is level, and how far that is off the way it faces
		int axis, fit, weapons;
		float off;
		bool asleep;
		uint32_t colour;
		double fitAt;
	};
	std::map<SmsObject, Armed> armed;
	std::vector<SmsObject> bossesNow;
	int gunsPick() const { return config().get_int(handle(), "enemy_guns", 2); }
	const char* classOf(SmsObject o) const
	{
		const char* c = SMS_API_HAS(&api(), actor) && api().actor->size >= offsetof(SmsActorApi, class_name) + sizeof(void*) && api().actor->class_name ? api().actor->class_name(o) : nullptr;
		return c ? c : "";
	}
	static bool oneOf(const char* c, const char* const* list)
	{
		for (; *list; list++)
			if (!strcmp(c, *list))
				return true;
		return false;
	}
	// the bosses that hold one (the others are made of many pieces, or too long for it)
	static bool gunBoss(const char* c)
	{
		static const char* const k[] = {"TBossPakkun", "TBossGesso", "TBossTelesa", "TBossWanwan", "THinokuri2", nullptr};
		return oneOf(c, k);
	}
	// what holds no gun: bullets, rolling balls and eggs, winds, launchers, pieces of others
	static bool noGun(const char* c)
	{
		static const char* const k[] = {"TKiller", "TCoasterKiller", "TCoasterEnemy", "TBathtubKiller", "TRocket", "TGorogoro", "TIgaiga", "TKazekun", "TBubble", "TEffectEnemy", "TPakkunSeed", "TLauncher", "TCommonLauncher",
		                                "THamuKuriLauncher", "TNameKuriLauncher", "TCannon", "TWireTrap", "TElecCarapace", "TSamboFlower", "TEggGenerator", "TTobiPukuLaunchPad", "TMoePukuLaunchPad", "TChuuHana", "TEnemyAttachment",
		                                "TGessoPolluteObj", "THauntLeg", "TRiccoHook", "TSeal", "TFruitsBoat", "TOilBall", "TBEelTears", "TTinKoopa", nullptr};
		return oneOf(c, k);
	}
	bool rootFrame(SmsObject o, float m[3][4]) const { return parts && parts->joint && parts->joint(o, nullptr, m); }
	float facingOf(SmsObject o, const Armed& a, float fallback) const
	{
		float m[3][4];
		return rootFrame(o, m) ? atan2f(m[0][a.axis], m[2][a.axis]) + a.off : fallback;
	}
	void learnTurn(SmsObject o, Armed& a, const SmsVec3& p)
	{
		float m[3][4], best = -1;
		if (!rootFrame(o, m))
			return;
		for (int i = 0; i < 3; i++) { // the most level of its first joint's axes (its z first, when that will do)
			const float all = sqrtf(m[0][i] * m[0][i] + m[1][i] * m[1][i] + m[2][i] * m[2][i]);
			const float l   = sqrtf(m[0][i] * m[0][i] + m[2][i] * m[2][i]) / fmaxf(1e-6f, all) + (i == 2 ? 0.2f : 0);
			if (l > best)
				best = l, a.axis = i;
		}
		a.off = 0;
		if (game().size < offsetof(SmsGameApi, object_info) + sizeof(void*) || !game().object_info)
			return;
		const uint32_t t = game().object_type(o);
		for (int i = 0; i < 160; i++) { // the way the game has it turned (found by its place)
			SmsObjectInfo q = SmsObjectInfo();
			q.size          = sizeof q;
			if (!game().object_info(t, t, "", i, &q))
				break;
			if (fabsf(q.position.x - p.x) + fabsf(q.position.y - p.y) + fabsf(q.position.z - p.z) < 1.0f) {
				a.off = eguns::wrapped(q.rotation.y * kPi / 180.0f - atan2f(m[0][a.axis], m[2][a.axis]));
				return;
			}
		}
	}
	int fitOf(SmsObject o, const Armed& a, const char* cls, const SmsVec3& p)
	{
		float hr, hh;
		sizeOf(o, hr, hh);
		for (size_t i = 0; i < fits.size(); i++)
			if (fits[i].cls == cls && fabsf(fits[i].hitH - hh) <= hh * 0.15f + 1)
				return (int)i;
		Fit f;
		f.cls = cls, f.hitH = (int)hh, f.thick = 0, f.height = fmaxf(40, hh), f.halfW = f.front = clampf(hr * 0.7f, 15, 200), f.mid = v(0, f.height * 0.5f, 0);
		static SmsVec3 at[1500];
		const int n     = meshPoints() ? meshPoints()(o, at, 1500) : 0;
		const float yaw = facingOf(o, a, 0), cy = cosf(yaw), sy = sinf(yaw);
		if (n > 24) {
			std::vector<V> q(n);
			std::vector<float> ys(n);
			for (int i = 0; i < n; i++) {
				const float x = at[i].x - p.x, z = at[i].z - p.z;
				q[i] = v(x * cy - z * sy, at[i].y - p.y, x * sy + z * cy), ys[i] = q[i].y;
			}
			std::sort(ys.begin(), ys.end());
			const float low = ys[n / 50], high = ys[n - 1 - n / 50], h = high - low;
			if (h > 12 && h < 4000) {
				V mid = v(0, low + h * 0.46f, 0);
				std::vector<float> xs, zs;
				for (int i = 0; i < n; i++)
					if (fabsf(q[i].y - mid.y) < h * 0.2f)
						xs.push_back(q[i].x), zs.push_back(q[i].z);
				if (xs.size() > 8) {
					std::sort(xs.begin(), xs.end()), std::sort(zs.begin(), zs.end());
					const size_t m = xs.size(), cut = m / 40;
					const float back = zs[cut], fore = zs[m - 1 - cut];
					mid.x   = (xs[cut] + xs[m - 1 - cut]) * 0.5f;
					f.halfW = clampf((xs[m - 1 - cut] - xs[cut]) * 0.5f, h * 0.12f, h * 0.9f);
					mid.z   = fore - fminf((fore - back) * 0.5f, f.halfW * 1.1f); // (a long one's: towards its front)
					f.front = fmaxf(h * 0.08f, fore - mid.z);
				}
				f.mid = mid, f.height = h;
			}
		}
		// the joint nearest its middle: the gun goes with it as the body hops and bobs
		const V world = v(p.x + f.mid.x * cy + f.mid.z * sy, p.y + f.mid.y, p.z - f.mid.x * sy + f.mid.z * cy);
		float best    = f.height * 0.8f;
		for (int i = 0, k = parts && parts->joint_count && parts->joint_name && parts->joint ? parts->joint_count(o) : 0; i < k; i++) {
			float m[3][4];
			const char* nm = parts->joint_name(o, i);
			if (!nm || !parts->joint(o, nm, m))
				continue;
			const V d = sub(world, v(m[0][3], m[1][3], m[2][3]));
			if (len(d) < best) {
				best = len(d), f.joint = nm;
				f.mid   = v(d.x * cy - d.z * sy, d.y, d.x * sy + d.z * cy);
				f.thick = sqrtf(m[0][0] * m[0][0] + m[1][0] * m[1][0] + m[2][0] * m[2][0]);
			}
		}
		if (fits.size() >= 80)
			fits.erase(fits.begin() + 79);
		fits.push_back(f);
		info("%s holds a gun: %.0f high, %.0f wide, %d places seen, its joint %s", cls, f.height, f.halfW * 2, n, f.joint.empty() ? "none" : f.joint.c_str());
		return (int)fits.size() - 1;
	}
	uint32_t armColour(SmsObject o)
	{
		SmsColor c[4];
		float best   = 0;
		uint32_t rgb = 0;
		const int n = api().actor->size >= offsetof(SmsActorApi, colors) + sizeof(void*) && api().actor->colors ? api().actor->colors(o, c, 4) : 0;
		for (int i = 0; i < n; i++) { // the one there is most of, a colourful and light one before grey and dark
			const float r = ((c[i] >> 24) & 255) / 255.0f, g = ((c[i] >> 16) & 255) / 255.0f, b = ((c[i] >> 8) & 255) / 255.0f;
			const float hi = fmaxf(r, fmaxf(g, b)), lo = fminf(r, fminf(g, b)), score = ((c[i] & 255) / 255.0f) * (0.25f + (hi > 0.01f ? (hi - lo) / hi : 0)) * (0.2f + hi);
			if (score > best)
				best = score, rgb = c[i] >> 8;
		}
		bool none = false;
		if (best <= 0 && (!ownColour(o, rgb, none) || none))
			rgb = 0xA8703C;
		return rgb & 0xFFFFFF;
	}
	// where its body is as its model is posed now; false when it is not seen (shrunk to nothing)
	bool bodyNow(SmsObject o, const Armed& a, const Fit& f, V& mid, float& yaw) const
	{
		yaw = facingOf(o, a, yaw);
		V from;
		float m[3][4];
		if (!f.joint.empty() && parts->joint(o, f.joint.c_str(), m)) {
			if (f.thick > 0 && sqrtf(m[0][0] * m[0][0] + m[1][0] * m[1][0] + m[2][0] * m[2][0]) < f.thick * 0.35f)
				return false;
			from = v(m[0][3], m[1][3], m[2][3]);
		} else {
			SmsVec3 p;
			if (!game().object_position(o, &p))
				return false;
			from = of(p);
		}
		const float cy = cosf(yaw), sy = sinf(yaw);
		mid = add(from, v(f.mid.x * cy + f.mid.z * sy, f.mid.y, -f.mid.x * sy + f.mid.z * cy));
		return true;
	}
	void armOne(SmsObject o, bool boss, double now)
	{
		std::map<SmsObject, Armed>::iterator it = armed.find(o);
		if (it == armed.end()) {
			const char* cls = classOf(o);
			Armed a         = Armed();
			a.axis = 2, a.fit = -1, a.fitAt = now + 0.3 + 0.05 * (double)(armed.size() % 30); // (measured once it stands there, a few at a time)
			const bool walks = (api().actor->flags(o) & SMS_ACTOR_FLAG_WALKS) != 0;
			a.weapons        = noGun(cls) || (boss && !gunBoss(cls)) ? 0 : boss ? (1 << eguns::BAZOOKA) | (1 << eguns::SMG) : 15 | (walks ? 1 << eguns::SAW : 0);
			a.asleep = strstr(cls, "Sleep") || !strcmp(cls, "TDebuTelesa") || !strcmp(cls, "TTamaNoko");
			it = armed.insert(std::make_pair(o, a)).first;
		}
		Armed& a = it->second;
		if (!a.weapons || now < a.fitAt)
			return;
		if (a.fit < 0) {
			SmsVec3 p;
			if (!game().object_position(o, &p))
				return;
			learnTurn(o, a, p);
			a.fit = fitOf(o, a, classOf(o), p), a.colour = armColour(o);
		}
		const Fit& f = fits[a.fit];
		eguns::Pose q;
		V mid;
		q.yaw = 0;
		if (!bodyNow(o, a, f, mid, q.yaw))
			return;
		q.mid = ev(mid), q.halfW = f.halfW, q.front = f.front, q.height = f.height, q.colour = a.colour, q.weapons = a.weapons, q.arms = true, q.boss = boss, q.asleep = a.asleep;
		q.size = clampf(0.27f * fmaxf(f.height, f.halfW * 1.6f), 17, boss ? 240 : 90) * config().get_int(handle(), "enemy_gun_size", 100) / 100.0f;
		guns.gunner((uintptr_t)o, q);
	}
	void armEnemies(float dt, const SmsPlayer& m)
	{
		const int pick = gunsPick();
		if (pick <= 0 || !marioHere || !SMS_API_HAS(&api(), actor) || !api().actor->flags || !game().object_position || !game().object_type) {
			if (!guns.all.empty() || !guns.shots.empty() || !guns.dropped.empty() || !guns.puffs.empty())
				guns.clear();
			return;
		}
		if (!guns.api) {
			guns.load(&api(), handle());
			guns.hurt = [this](eguns::V from, eguns::V at, int points, float push) { shotMario(vv(from), vv(at), points, push); };
		}
		const double now = core().time();
		guns.most   = config().get_int(handle(), "enemy_gun_most", 4);
		guns.often  = config().get_int(handle(), "enemy_gun_often", 100) / 100.0f;
		guns.damage = config().get_int(handle(), "enemy_gun_damage", 1);
		guns.only   = config().get_int(handle(), "enemy_gun_which", 0) - 1;
		guns.volume = config().get_int(handle(), "sound_volume", 40) / 100.0f;
		// (not while he talks, gets a Shine or goes through a pipe: the statuses the game drives him in)
		const bool free = m.health > 0 && !marioHidden && (m.status & 0x1C0) != 0x100 && !m.invincible && now > shotAt + 1.0;
		guns.begin(now, dt, eguns::v(m.position), eguns::v(m.velocity) * 30.0f, free);
		for (size_t i = 0; i < watched.size(); i++) {
			Watched& w = watched[i];
			if (w.burst || corpseOf(w.o) || isTorn(w.o)) {
				guns.died((uintptr_t)w.o, ev(w.vel));
				continue;
			}
			if (!w.seen || len(sub(w.at, marioAt)) > 5000 || (api().actor->flags(w.o) & (SMS_ACTOR_FLAG_DEAD | SMS_ACTOR_FLAG_HIDDEN)))
				continue;
			armOne(w.o, false, now);
		}
		if (pick >= 2)
			for (size_t i = 0; i < bossesNow.size(); i++)
				if (!(api().actor->flags(bossesNow[i]) & (SMS_ACTOR_FLAG_DEAD | SMS_ACTOR_FLAG_HIDDEN)))
					armOne(bossesNow[i], true, now);
		guns.end();
	}
	double shotAt = -100;
	void shotMario(V from, V at, int points, float push)
	{
		shotAt      = core().time();
		SmsPlayer m = SmsPlayer();
		m.size      = sizeof m;
		if (!player().get(&m) || !m.valid || m.health <= 0)
			return;
		guns.target = false; // (one hit at a time)
		roll();
		spurt(at, add(norm(sub(at, from)), v(0, 0.5f, 0)), 0.6f, (int)((10 + 8 * points) * amount()), 900, 7);
		splatMario(at, (int)((3 + 2 * points) * amount()), 9);
		if (!m.on_yoshi && player().set_velocity) {
			const V d = norm(v(m.position.x - from.x, 0, m.position.z - from.z));
			SmsVec3 q = {m.velocity.x * 0.4f + d.x * push, push > 20 ? fmaxf(m.velocity.y, push * 0.7f) : m.velocity.y, m.velocity.z * 0.4f + d.z * push};
			player().set_velocity(&q);
		}
		if (player().size >= offsetof(SmsPlayerApi, hurt) + sizeof(void*) && player().hurt)
			player().hurt(points);
		else if (player().set_health) // (an older game: never the last one)
			player().set_health(m.health - points > 1 ? m.health - points : 1);
	}
	void drawEnemyGuns(const SmsEvDrawScene& e)
	{
		if (gunsPick() <= 0 || !guns.api)
			return;
		for (std::map<uintptr_t, eguns::Gunner>::iterator i = guns.all.begin(); i != guns.all.end(); ++i) { // as their models stand in this picture
			const SmsObject o = (SmsObject)i->first;
			std::map<SmsObject, Armed>::iterator a = armed.find(o);
			V mid;
			float yaw = i->second.p.yaw;
			if (a == armed.end() || a->second.fit < 0 || a->second.fit >= (int)fits.size() || corpseOf(o) || !bodyNow(o, a->second, fits[a->second.fit], mid, yaw))
				continue;
			i->second.p.mid = ev(mid), i->second.p.yaw = yaw;
			guns.place(i->second);
		}
		guns.drawScene(e);
	}

