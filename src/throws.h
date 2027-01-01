// "throw_rest": once an enemy has sent Mario up in the air, none can again till he is down and the setting's seconds after
// (with many enemies about they threw him from one to the next). It still hurts him as it did. The small enemies' only: a
// boss's throws are part of its fight, though one starts the rest too. Springs, water spouts and the ground's fire as ever.
//
// How the game does it: an enemy sends Mario "thrown" (7: Plungelos' kind and the Poihanas) and then sets his speed and
// facing itself, so those are put back as the enemy's own move ends; or burns him (a Bullet Bill), which is a status.
#pragma once
#include "sms_mod.hpp"

struct Throws {
	enum { kThrown = 7, kFireDown = 0x208B7, kThrownDown = 0x208B8 };
	const SmsApi* api = nullptr;
	float rest        = 0; // seconds (0 off)

	bool up       = false; // sent up, not down yet
	double since  = -100, until = -100;
	SmsObject by  = 0;     // the enemy whose hit is going on
	bool small    = false;
	bool putBack  = false; // its throw left out: his speed and facing as they were
	SmsPlayer was = SmsPlayer();
	int stopped   = 0;

	double now() const { return api->core->time(); }
	bool resting() const { return rest > 0 && (up || now() < until); }
	void clear() { up = putBack = false, until = -100, by = 0; }
	void sent() { up = true, since = now(); }

	// SMS_EV_PLAYER_HIT: true, the hit is left out
	bool hit(const SmsEvHit& e)
	{
		by = 0;
		if (rest <= 0 || !e.sender || !api->game->object_type)
			return false;
		const uint32_t t = api->game->object_type(e.sender);
		if (!(t & (SMS_ACTOR_ENEMY | SMS_ACTOR_BOSS)))
			return false;
		by = e.sender, small = !(t & SMS_ACTOR_BOSS);
		if (e.message != kThrown || !small || !resting())
			return false; // (a throw let through: its status tells)
		was      = SmsPlayer();
		was.size = sizeof was;
		putBack  = api->player->get(&was) && was.valid;
		stopped++;
		return true;
	}
	// SMS_EV_PLAYER_STATUS, as that hit asks for it: true, he is not sent up
	bool status(const SmsEvPlayerStatus& e)
	{
		if (!by || rest <= 0 || (e.to != kFireDown && e.to != kThrownDown))
			return false;
		if (small && resting()) {
			stopped++;
			return true;
		}
		sent();
		return false;
	}
	// SMS_EV_OBJECT_MOVE, after
	void moved(SmsObject o)
	{
		if (o == by)
			over();
	}
	void over()
	{
		by = 0;
		if (!putBack)
			return;
		putBack = false;
		api->player->set_velocity(&was.velocity);
		api->player->set_forward_speed(was.forward_speed);
		if (SMS_API_HAS(api->player, set_yaw))
			api->player->set_yaw(was.yaw);
	}
	void tick()
	{
		over();
		if (!up)
			return;
		SmsPlayer m = SmsPlayer();
		m.size      = sizeof m;
		const double t = now() - since;
		if (t < 0 || t > 15 || !api->player->get(&m) || !m.valid || (t > 0.3 && (m.on_ground || m.in_water)))
			up = false, until = now() + rest;
	}
};

// "bounce_rest": once Mario has bounced off an enemy he stomped, he does not bounce off another till he is down and the
// setting's seconds after: it is stomped as ever and he falls on. One that a stomp does not finish off still bounces him
// (touched again at once), or he would stand in it.
//
// How the game does it: the enemy takes the stomp (SMS_EV_OBJECT_HIT 0), his status is asked for, and then his speed is set
// whatever came of that; the stomp's sound comes last of all, before he moves on, so his fall is given back there.
struct Bounces {
	enum { kStomp = 0, kTrample = 0x2000890, kBackJump = 0x883 }; // (the back jump: off a long jump)
	const SmsApi* api = nullptr;
	float rest        = 0; // seconds (0 off)

	bool up      = false; // bounced, not down yet
	double since = -100, until = -100;
	bool stomp   = false; // one is going on, this tick
	SmsObject last = 0;   // the one he fell on through, and when
	SmsObject on   = 0;
	double lastAt  = -100;
	bool putBack   = false;
	SmsPlayer was  = SmsPlayer();
	int stopped    = 0;

	double now() const { return api->core->time(); }
	bool resting() const { return rest > 0 && (up || now() < until); }
	void clear() { up = stomp = putBack = false, until = -100, last = 0; }

	// SMS_EV_OBJECT_HIT
	void hit(const SmsEvHit& e)
	{
		stomp = false;
		if (rest <= 0 || e.message != kStomp || !e.object || !e.sender || !api->game->object_type)
			return;
		const uint32_t t = api->game->object_type(e.object);
		SmsPlayer m      = SmsPlayer();
		m.size           = sizeof m;
		if (!(t & SMS_ACTOR_ENEMY) || (t & SMS_ACTOR_BOSS) || !api->player->get(&m) || !m.valid || e.sender != m.object)
			return;
		stomp = true, on = e.object;
		if (!putBack)
			was = m;
	}
	// SMS_EV_PLAYER_STATUS: true, he does not bounce
	bool status(const SmsEvPlayerStatus& e)
	{
		if (!stomp || (e.to != kTrample && e.to != kBackJump))
			return false;
		stomp = false;
		if (resting() && !(on == last && now() >= lastAt && now() - lastAt < 0.5)) {
			last = on, lastAt = now(), putBack = true;
			stopped++;
			return true;
		}
		up = true, since = now(), putBack = false;
		return false;
	}
	// SMS_EV_SOUND
	void back()
	{
		if (putBack)
			api->player->set_velocity(&was.velocity), api->player->set_forward_speed(was.forward_speed);
	}
	void tick()
	{
		// (moved on with the bounce's speed where no sound came: his fall given back late; else it goes on as it is)
		SmsPlayer m = SmsPlayer();
		m.size      = sizeof m;
		if (!api->player->get(&m) || !m.valid) {
			putBack = stomp = false;
			return;
		}
		if (m.velocity.y > 0 && !m.on_ground)
			back();
		putBack = stomp = false;
		const double t = now() - since;
		if (up && (t < 0 || t > 15 || (t > 0.2 && (m.on_ground || m.in_water))))
			up = false, until = now() + rest;
	}
};
