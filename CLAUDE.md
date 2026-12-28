# Notes for Claude working on Brutal Mario

- Allebale's mod (house rules: see the fork's CLAUDE.md in Allebale/sms-pc-port-remastered: commit author,
  settings text, no variables named far or near, ask before releases).
- A release is made by the workflow when `mod/mod.ini`'s version has none yet: raise the version and update
  `RELEASE_NOTES.md`.
- Everything drawn is the mod's own (api->models), in SMS_EV_DRAW_SCENE; moved in SMS_EV_TICK; cleared at
  SMS_EV_STAGE_LOADED. Units: about a centimetre (Mario 160 high).
- FLUDD Weapons' bullets and rockets: this mod emits the custom event "brutal-mario.guns" each tick while the
  "guns" setting is on; FLUDD Weapons (shots.h, Engine::guns) draws its Rifle, SMG and Bazooka shots as
  bullets and rockets while it has heard it in the last half second.
