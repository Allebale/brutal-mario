Mod API: 1.8

## Brutal Mario 1.4.0

- **No more being thrown from enemy to enemy** (a setting, on, 5 seconds at first): once an enemy has sent Mario up in the air, none can again till he has landed and the seconds have passed. Choose 1 to 10 seconds, or Off. Enemies still hurt him, and a boss's throws are as before.
- **No more bouncing from enemy to enemy** (a setting, on, 5 seconds at first): once Mario has bounced on an enemy, he stomps the next ones without bouncing, till he has landed and the seconds have passed. Choose 1 to 10 seconds, or Off. Bosses, and enemies one stomp does not defeat, still bounce him.

## Brutal Mario 1.3.1

- Its MP3s keep still while a level's mod plays music of its own (Hell's Reckoning 0.3.0), and go on after.
- Fixed a crash on two early test games from November.

## Brutal Mario 1.3.0

- **Enemies use FLUDD Weapons** (a setting, on; it can be turned off, or kept to the small enemies): they hold a Submachine gun, Shotgun, Rifle, Bazooka or Chainsaw in two arms of their own colour, aim at Mario and shoot. Bullets and rockets can be dodged, the Rifle shows a red dot before it fires, and the weapon falls when its enemy dies. Works without FLUDD Weapons too.
- Settings for which weapons, how much health they take, how often they shoot, how many shoot at once and their size.
- Five bosses hold one too: Petey Piranha, Gooper Blooper, King Boo, the Chain Chomp and the giant Strollin' Stu. Bullet Bills, rolling enemies and the other bosses do not.

## Brutal Mario 1.2.0

- **Blood and gibs for other mods' enemies:** a mod with enemies of its own can ask for them to bleed and burst. Hell's Reckoning uses it.

## Brutal Mario 1.1.0

- **Holes torn in enemies:** the Rifle, Shotgun and Submachine gun tear ragged holes in them, and what is left rolls away as a body and then bursts.
- **Bodies fall all the way to the ground.** One killed in the middle of a hop used to hang in the air.
- **Faster in big fights:** far less work for blood and gibs, with two new settings (skip hidden stains, and blood at 60 steps a second at 120 fps).
- **Mario walking speed and jumping range:** two new settings, 90 to 130 percent.
- The Bazooka's mist is the colour of its enemy's blood, or red (a new setting).
- Blood for FLUDD Weapons 1.5.0's Shotgun and Chainsaw, and for Mario's punches and kicks.

The torn holes, bodies, extra enemies and ghosts need Allebale's game (his launcher's). On other games the rest works.

## Brutal Mario 1.0.0

- Enemies bleed when hit, and burst into gibs and blood when defeated. Blood stains the ground and walls, gibs bounce and roll, leaving trails and pools of blood.
- Enemies are torn apart limb by limb as they burst, into many kinds of gibs.
- A draw distance for the blood and gore.
- Your own MP3s (put in the mod's music folder) play one after another in every level.
- Mario bursts into gibs when he loses a life, and bleeds when hurt.
- Gore sounds for the bursts; FLUDD's water washes blood and gibs away.
- Submachine gun kills become corpses that roll, tumble and can be pushed before dissolving (needs a game with actor->set_still); bullet holes in enemies.
- Characters shot with FLUDD Weapons die and come back as see-through ghosts you can still talk to.
- With FLUDD Weapons: the Rifle and Bazooka defeat in one hit, gun and rocket sounds, enemies thrown against walls burst.
- Blood gets on Mario (water washes it off) and on the walls, and enemies get bloodier with each hit.
- Settings: how much blood, how long it stays, bleeding from water, Mario's gore.
- FLUDD Weapons fire bullets and rockets, not water (needs FLUDD Weapons with this option's support).
- Extreme difficulty: Mario's health held at 1, 2 or 3 (the low health beep only at 1).
- Faster enemies (their jumps too), and up to 10 more enemies round each one.
- A rolling corpse bursts by itself after 0 to 5 seconds (a setting), or when shot for a second.
- Enemies spot Mario further away and sooner.
- Enemies can respawn, and more spawn points can spread enemies evenly over a stage.
- More enemies works for those coming out of goo and Sprouts too.
- Realistic fall damage.
- Mario can have a psychotic face: staring bloodshot eyes and a wide grin (needs a game with api->parts, such as Allebale's builds).

Unzip into the game's `mods` folder. Works with Super Mario Sunshine and Super Mario Eclipse.
- Faster: gibs are models made once, blood drops and corpses check the ground and walls less often, faster enemies are moved every other tick, and what is behind the camera is not drawn.
- A setting for how much blood splashes on walls round each kill, and no corpses at all when their time is 0.
- Gibs stick to walls and ceilings, take the enemy's own colours, and the gore depends on the weapon (the Rifle and Shotgun blow tops off, Bazooka mist, Submachine gun shreds).
