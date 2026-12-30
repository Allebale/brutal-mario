# Brutal Mario

A mod for Super Mario Sunshine and Super Mario Eclipse (the PC port): over-the-top gore.

- Enemies bleed when hit. Blood spurts away from the hit, falls, and stains the ground and walls.
- Defeated enemies are torn apart (their pose held, their limbs gone one after another) and burst into gibs (flesh, bones, guts, ribs, spine, a jaw, skull, organs, an eye) and a spray of blood. The gibs bounce and roll, leave a trail, and a pool of blood spreads where each comes to rest.
- Mario bursts too when he loses a life.
- A burst plays one of three gore sounds. FLUDD's water washes blood and gibs away.
- With FLUDD Weapons and Allebale's game (actor->set_still, set_model_turn): an enemy killed by the Submachine gun becomes a corpse that is thrown, rolls and tumbles, can be pushed by shots, Mario and bursts, and dissolves into a pool after a few seconds. It bursts by itself after 0 to 5 seconds (a setting, 2), or sooner when shot on for a second. Shots leave bullet holes in enemies that move with them.
- Characters shot with FLUDD Weapons (one Rifle or Bazooka shot, two from the Submachine gun) burst into gore and come back as ghosts: see-through and pale, wisps of glow round them, still there to talk to (Allebale's game: actor->set_model_alpha). Setting On.
- With FLUDD Weapons, every shot of its Rifle, Submachine gun and Bazooka defeats an enemy at once (it bursts on the spot) and the guns have their own sounds; enemies it throws against a wall and the game defeats burst too.
- Blood gets on Mario (near a burst, under the spray, when he is hurt; water washes it off), splashes the walls round a hit or a burst, and enemies get bloodier with each hit.

## Settings (Mods menu)

- How much blood and gore: Some, Lots, Brutal, Random (each hit and burst picks one) (Brutal)
- Blood and gore draw distance: 30, 60, 100 or 200 metres, or Unlimited (100 metres)
- Most blood and gibs at once: 25 to 300 percent of 900 drops, 420 stains and 220 gibs (100; the oldest make room; more is slower)
- Blood stains, pools and gibs stay for: 30 seconds, 1 minute, 3 minutes, Until leaving the stage (1 minute)
- Enemies bleed when sprayed with water (On)
- Mario bursts into gibs when he loses a life (On)
- FLUDD Weapons fire bullets and rockets, not water (Off): with FLUDD Weapons installed, its Rifle and Submachine gun fire bullets (tracers) and its Bazooka a rocket that explodes in fire and smoke
- Extreme difficulty, the most health Mario can have: Off, 1, 2 or 3 (Off). The low health beep then sounds only at 1
- Enemies move faster: Off, 25, 50, 100, 150, 200 or 300 percent (Off), their animations too (actor->set_anim_speed), their jumps too
- Enemies spot Mario further away and sooner: Normal, 2, 3 or 5 times (3; Allebale's game: actor->set_alertness)
- More enemies: 0, 0.25, 0.5, 0.75 (the chance of one more) or 1 to 10 copies placed round each small enemy as a stage starts (0; Allebale's game: actor->copy, at most 128 a stage); enemies coming out during play (goo, Sprouts) get as many more of their kind beside them (actor->appear)
- Enemies respawn where they started: Off, after 10 s, 30 s, 1 or 2 minutes (Off; not within 9 metres of Mario)
- More spawn points: Off, A few, Some, Many (Off): enemies put on a grid over the stage (40, 26 or 17 metres apart) where none are near, copies of the nearest at its height
- Realistic fall damage (Off): a fall of about 6 metres hurts, more the further, 13 metres or more kills
- Brutal Mario sound volume (100, 0 to 200): the gore sounds and, with FLUDD Weapons, its guns' sounds
- Play the MP3s in its music folder (On): MP3s put in the mod's music folder play one after another in every level, in place of the game's music, in their names' order; the next game starts with the one after the last. The mod brings none: the folder is the player's own
- Music volume (100, 0 to 200): the MP3s' volume, over the game's own music volume
- Hellish red sky (Off): a crimson sky, the horizon on fire
- Mario has a psychotic face (Off): staring, bloodshot eyes with pinprick pupils that never blink, and a wide grin of teeth under his moustache. Needs a game with api->parts (Allebale's builds)

## Building

```
cmake -S . -B build -DSMS_MODS_OUT=/path/to/the/game/mods
cmake --build build --config Release
```

A release is made by the workflow when `mod/mod.ini`'s version has none yet.
- Blood splashed on walls round each kill: Off, Few (3), Some (6), Many (10), All (up to 20) (All)
- Rolling corpses: 0 seconds means no corpses (the Submachine gun bursts them as the other guns do)
- Enemies bursting together share the blood and gib limit: On (each leaves some, not only the last few); Off, each throws all of its own and the newest push out the oldest
- Gibs stick to walls and ceilings (a moment, then slide down leaving a smear, or drop): On
- Gibs in the enemy's own colours (its model's main colours, actor->colors; bones and eyes white): On
- Gore by weapon: the Rifle tears a ragged hole out of an enemy where it hits, torn flesh in it, and a hit on its head takes the top off (needs a game with actor->set_bite; the rest rolls away, spurting, and bursts after the corpses' seconds), the Bazooka leaves a red mist and many small bits with a few chunks, the Submachine gun tears a piece off each hit: On
- Squelches when gibs land, bounce and stick (mod/sounds/squelch1-9.raw, 16-bit mono at 32000: from the two vidIQ library squelches Allebale chose, a mud squelch at three pitches and six squelches cut from a slime one): On
- Blood in the enemy's own colour (its model's most colourful main colour, a little darker; Off red): On
- Each kind of enemy's own Move faster setting (Strollin' Stus, Flying Stus, Swoopin' Stus, Pokeys, Bloopers, Spiders, Cataquacks, Electrokoopas, Klambers, Pondskaters, Boos, Bob-ombs, Piranha Plants, Other enemies; by actor->class_name): As all enemies, or its own. Only enemies on the ground are pushed; in the air or on walls only their animations go faster
- Gibs the same colour as the enemy's blood: Off (On: one colour, its blood's, for its gibs too)
